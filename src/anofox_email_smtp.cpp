#include "anofox_email_smtp.hpp"

#include "anofox_email.hpp"
#include "anofox_email_dns.hpp"

#include "duckdb/common/exception.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <climits>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <functional>
#include <iterator>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <ares.h>

#include "anofox_email_logging.hpp"
#include "anofox_raii.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
// Undefine Windows min/max macros that conflict with std::min/std::max and
// std::numeric_limits (e.g. ClampToDeadline's std::min call below).
#undef min
#undef max
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace duckdb {
namespace anofox {
namespace email {

namespace {

using std::chrono::milliseconds;
using Clock = std::chrono::steady_clock;
//! Polled between waits; true cancels the check with an InterruptException
using InterruptCheck = std::function<bool()>;

//! Longest single wait, so an interrupted query stops promptly
constexpr int INTERRUPT_POLL_MS = 50;

#ifdef _WIN32
using socket_handle = SOCKET;
constexpr socket_handle INVALID_SOCKET_HANDLE = INVALID_SOCKET;
#else
using socket_handle = int;
constexpr socket_handle INVALID_SOCKET_HANDLE = -1;
#endif

enum class WaitStatus { Success, Timeout, Error };

//! poll()/WSAPoll() wrapper: unlike select(), it has no FD_SETSIZE limit, so
//! arbitrary descriptor values are safe (issue #47).
int PollSockets(struct pollfd *fds, size_t count, int timeout_ms) {
#ifdef _WIN32
	return WSAPoll(fds, static_cast<ULONG>(count), timeout_ms);
#else
	return poll(fds, static_cast<nfds_t>(count), timeout_ms);
#endif
}

template <class Fn>
void DebugTrace(Fn &&make_message) {
	EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return std::string("[SMTP] ") + make_message(); });
}

void ThrowIfInterrupted(const InterruptCheck &is_interrupted) {
	if (is_interrupted && is_interrupted()) {
		throw InterruptException();
	}
}

bool EnsureSocketSubsystem(SmtpResult &result) {
#ifdef _WIN32
	static std::once_flag init_flag;
	static int init_status = 0;
	static std::string init_error;
	std::call_once(init_flag, [&]() {
		WSADATA data;
		init_status = WSAStartup(MAKEWORD(2, 2), &data);
		if (init_status != 0) {
			init_error = std::to_string(init_status);
		}
	});
	if (init_status != 0) {
		result.reason = "smtp_socket_init_failed";
		result.transcript.push_back({"WSAStartup failed: " + init_error});
		return false;
	}
#else
	(void)result;
#endif
	return true;
}

int LastSocketError() {
#ifdef _WIN32
	return WSAGetLastError();
#else
	return errno;
#endif
}

bool IsWouldBlock(int err) {
#ifdef _WIN32
	return err == WSAEWOULDBLOCK;
#else
	return err == EWOULDBLOCK || err == EAGAIN;
#endif
}

std::string SocketErrorMessage(int err) {
#ifdef _WIN32
	return std::to_string(err);
#else
	return std::string(strerror(err));
#endif
}

//! Stateless closers for the RAII guards below (issue #60): socket handles and
//! c-ares channels are owned by UniqueHandle so every exit path cleans up.
struct SocketHandleCloser {
	void operator()(socket_handle sock) const {
#ifdef _WIN32
		closesocket(sock);
#else
		close(sock);
#endif
	}
};
using SocketGuard = UniqueHandle<socket_handle, SocketHandleCloser, INVALID_SOCKET_HANDLE>;

struct AresChannelDestroyer {
	void operator()(ares_channel_t *channel) const {
		ares_destroy(channel);
	}
};
using AresChannelGuard = UniqueHandle<ares_channel_t *, AresChannelDestroyer, nullptr>;

bool SetNonBlocking(socket_handle sock, bool enable) {
#ifdef _WIN32
	u_long mode = enable ? 1UL : 0UL;
	return ioctlsocket(sock, FIONBIO, &mode) == 0;
#else
	int flags = fcntl(sock, F_GETFL, 0);
	if (flags < 0) {
		return false;
	}
	if (enable) {
		flags |= O_NONBLOCK;
	} else {
		flags &= ~O_NONBLOCK;
	}
	return fcntl(sock, F_SETFL, flags) == 0;
#endif
}

//! Writing to a connection the peer closed must fail with an error, not raise a
//! SIGPIPE that ends the host process. macOS sets this per socket; Linux per
//! send() call (MSG_NOSIGNAL, see SendBuffer); Windows has no SIGPIPE.
void DisableSigPipe(socket_handle sock) {
#ifdef SO_NOSIGPIPE
	int enabled = 1;
	if (setsockopt(sock, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) != 0) {
		DebugTrace([] { return "SO_NOSIGPIPE failed: " + SocketErrorMessage(LastSocketError()); });
	}
#else
	(void)sock;
#endif
}

milliseconds ToDuration(uint32_t value_ms, uint32_t max_ms) {
	uint32_t clamped = value_ms;
	if (clamped < SmtpOptions::MIN_TIMEOUT_MS) {
		clamped = SmtpOptions::MIN_TIMEOUT_MS;
	}
	if (clamped > max_ms) {
		clamped = max_ms;
	}
	return milliseconds(clamped);
}

//! Waits for the socket to become ready. The per-operation timeout is capped
//! by the absolute overall deadline so a single host cannot exceed the total
//! SMTP budget (issue #47).
WaitStatus WaitForSocket(socket_handle sock, bool want_read, bool want_write, milliseconds timeout,
                         Clock::time_point overall_deadline, SmtpResult *result, const char *context,
                         const InterruptCheck &is_interrupted) {
	auto start = Clock::now();
	auto wait_deadline = start + ClampToDeadline(timeout, start, overall_deadline);
	if (context) {
		DebugTrace([&] {
			return std::string(context) + " wait start (" + std::to_string(timeout.count()) + "ms)";
		});
		if (result) {
			result->transcript.push_back({std::string("wait:start:") + context});
		}
	}
	while (true) {
		ThrowIfInterrupted(is_interrupted);
		auto now = Clock::now();
		auto remaining = (now < wait_deadline)
		                    ? std::chrono::duration_cast<std::chrono::microseconds>(wait_deadline - now)
		                    : std::chrono::microseconds(0);
		// Round up so a sub-millisecond budget still polls once with a short wait.
		auto remaining_ms = static_cast<int>((remaining.count() + 999) / 1000);

		struct pollfd pfd;
		pfd.fd = sock;
		pfd.events = 0;
		pfd.revents = 0;
		if (want_read) {
			pfd.events |= POLLIN;
		}
		if (want_write) {
			pfd.events |= POLLOUT;
		}

		int ret = PollSockets(&pfd, 1, std::min(remaining_ms, INTERRUPT_POLL_MS));
		if (ret == 0) {
			if (Clock::now() < wait_deadline) {
				continue;
			}
			if (context) {
				DebugTrace([&] { return std::string(context) + " wait timeout"; });
				if (result) {
					result->transcript.push_back({std::string("wait:timeout:") + context});
				}
			}
			return WaitStatus::Timeout;
		}
		if (ret < 0) {
			int err = LastSocketError();
#ifdef _WIN32
			if (err == WSAEINTR) {
				continue;
			}
#else
			if (err == EINTR) {
				continue;
			}
#endif
			if (context) {
				DebugTrace([&] { return std::string(context) + " wait error " + SocketErrorMessage(err); });
				if (result) {
					result->transcript.push_back({std::string("wait:error:") + context + ":" + SocketErrorMessage(err)});
				}
			}
			return WaitStatus::Error;
		}
		if (pfd.revents & (POLLERR | POLLNVAL)) {
			if (context) {
				DebugTrace([&] { return std::string(context) + " wait exception"; });
			}
			return WaitStatus::Error;
		}
		if (context) {
			DebugTrace([&] { return std::string(context) + " wait success"; });
			if (result) {
				result->transcript.push_back({std::string("wait:success:") + context});
			}
		}
		return WaitStatus::Success;
	}
}

std::string EndpointToString(const sockaddr *addr, socklen_t length) {
	char host[NI_MAXHOST];
	char service[NI_MAXSERV];
	if (getnameinfo(addr, length, host, sizeof(host), service, sizeof(service),
	                NI_NUMERICHOST | NI_NUMERICSERV) == 0) {
		return std::string(host) + ":" + service;
	}
	return "unknown";
}

struct ResolvedEndpoint {
	sockaddr_storage address;
	socklen_t length = 0;
	std::string description;
};

//! Whether a socket address is globally routable. The check runs on the exact
//! address that is dialled, so a host name that resolves differently a second
//! time (DNS rebinding) cannot get around it. Unknown families are not public.
bool IsPublicAddress(const sockaddr *addr, socklen_t length) {
	if (!addr) {
		return false;
	}
	const auto available = static_cast<size_t>(length);
	if (addr->sa_family == AF_INET && available >= sizeof(sockaddr_in)) {
		sockaddr_in addr4;
		std::memcpy(&addr4, addr, sizeof(addr4));
		return IsPublicIPv4(ntohl(addr4.sin_addr.s_addr));
	}
	if (addr->sa_family == AF_INET6 && available >= sizeof(sockaddr_in6)) {
		sockaddr_in6 addr6;
		std::memcpy(&addr6, addr, sizeof(addr6));
		uint8_t bytes[16];
		std::memcpy(bytes, &addr6.sin6_addr, sizeof(bytes));
		return IsPublicIPv6(bytes);
	}
	return false;
}

//! Applies anofox_tab_email_allow_private_ips = false: an address chosen by
//! whoever controls the DNS of the mail domain must not reach internal services.
void RemoveNonPublicEndpoints(std::vector<ResolvedEndpoint> &endpoints, SmtpResult &attempt) {
	auto blocked = [&](const ResolvedEndpoint &endpoint) {
		if (IsPublicAddress(reinterpret_cast<const sockaddr *>(&endpoint.address), endpoint.length)) {
			return false;
		}
		attempt.transcript.push_back({"Blocked non-public address: " + endpoint.description});
		DebugTrace([&] { return "blocked non-public address " + endpoint.description; });
		return true;
	};
	std::vector<ResolvedEndpoint> allowed;
	for (auto &endpoint : endpoints) {
		if (!blocked(endpoint)) {
			allowed.push_back(std::move(endpoint));
		}
	}
	endpoints = std::move(allowed);
}

bool EndsWith(const std::string &value, const std::string &suffix) {
	if (value.size() < suffix.size()) {
		return false;
	}
	return std::equal(suffix.rbegin(), suffix.rend(), value.rbegin());
}

std::string ToLowerCopy(const std::string &value) {
	std::string lower = value;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return lower;
}

bool IsLoopbackHost(const std::string &lower) {
	return lower == "localhost" || EndsWith(lower, ".localhost");
}

bool HasReservedSuffix(const std::string &lower) {
	return lower == "example" || lower == "invalid" || lower == "test" || lower == "local" || EndsWith(lower, ".example") ||
	       EndsWith(lower, ".invalid") || EndsWith(lower, ".test") || EndsWith(lower, ".local");
}

bool HasControlChar(const std::string &value) {
	return std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

struct ResolverSocketState {
	bool readable = false;
	bool writable = false;
};

struct ResolverSocketTracker {
	std::unordered_map<ares_socket_t, ResolverSocketState> sockets;
};

void ResolverOnSocketState(void *arg, ares_socket_t socket_fd, int readable, int writable) {
	if (!arg || socket_fd == ARES_SOCKET_BAD) {
		return;
	}
	auto &tracker = *reinterpret_cast<ResolverSocketTracker *>(arg);
	if (!readable && !writable) {
		tracker.sockets.erase(socket_fd);
		return;
	}
	auto &state = tracker.sockets[socket_fd];
	state.readable = readable != 0;
	state.writable = writable != 0;
}

struct AddressResolveState {
	int *pending = nullptr;
	int status = ARES_EDESTRUCTION;
	std::string error;
	std::vector<ResolvedEndpoint> endpoints;
};

void OnAddressResolved(void *arg, int status, int timeouts, struct ares_addrinfo *result) {
	(void)timeouts;
	auto &state = *reinterpret_cast<AddressResolveState *>(arg);
	state.status = status;
	if (status == ARES_SUCCESS && result) {
		for (auto node = result->nodes; node; node = node->ai_next) {
			if (!node->ai_addr || node->ai_addrlen == 0) {
				continue;
			}
			ResolvedEndpoint endpoint;
			std::memset(&endpoint.address, 0, sizeof(endpoint.address));
			auto copy_length = static_cast<size_t>(node->ai_addrlen);
			if (copy_length > sizeof(endpoint.address)) {
				copy_length = sizeof(endpoint.address);
			}
			std::memcpy(&endpoint.address, node->ai_addr, copy_length);
			endpoint.length = static_cast<socklen_t>(copy_length);
			endpoint.description = EndpointToString(node->ai_addr, static_cast<socklen_t>(node->ai_addrlen));
			state.endpoints.push_back(std::move(endpoint));
		}
	} else if (status != ARES_SUCCESS) {
		state.error = DnsStatusToReason(status);
	}
	if (result) {
		ares_freeaddrinfo(result);
	}
	if (state.pending) {
		(*state.pending)--;
	}
}

bool RunResolverLoop(ares_channel_t *channel, ResolverSocketTracker &tracker, int &pending, std::string &error_reason,
                     std::chrono::milliseconds timeout, const InterruptCheck &is_interrupted) {
	auto min_timeout = std::chrono::milliseconds(SmtpOptions::MIN_TIMEOUT_MS);
	if (timeout <= std::chrono::milliseconds::zero()) {
		timeout = min_timeout;
	}
	auto deadline = Clock::now() + timeout;
	while (pending > 0) {
		ThrowIfInterrupted(is_interrupted);
		auto now = Clock::now();
		if (now >= deadline) {
			error_reason = "smtp_dns_timeout";
			return false;
		}
		auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
		if (remaining <= std::chrono::milliseconds::zero()) {
			remaining = min_timeout;
		}

		std::vector<struct pollfd> poll_fds;
		poll_fds.reserve(tracker.sockets.size());
		for (auto &entry : tracker.sockets) {
			const auto &state = entry.second;
			short poll_events = 0;
			if (state.readable) {
				poll_events |= POLLIN;
			}
			if (state.writable) {
				poll_events |= POLLOUT;
			}
			if (poll_events != 0) {
				struct pollfd pfd;
				pfd.fd = entry.first;
				pfd.events = poll_events;
				pfd.revents = 0;
				poll_fds.push_back(pfd);
			}
		}

		struct timeval capped_timeout;
		capped_timeout.tv_sec = static_cast<long>(remaining.count() / 1000);
		capped_timeout.tv_usec = static_cast<long>((remaining.count() % 1000) * 1000);

		struct timeval tv;
		struct timeval *tv_ptr = ares_timeout(channel, &capped_timeout, &tv);
		if (!tv_ptr) {
			tv_ptr = &capped_timeout;
		}
		// Round up so a sub-millisecond budget does not busy-spin.
		auto wait_ms = static_cast<uint32_t>(tv_ptr->tv_sec * 1000 + (tv_ptr->tv_usec + 999) / 1000);
		auto capped_ms = static_cast<uint32_t>(remaining.count());
		if (wait_ms > capped_ms) {
			wait_ms = capped_ms;
		}
		if (wait_ms == 0) {
			wait_ms = static_cast<uint32_t>(min_timeout.count());
		}
		if (wait_ms > static_cast<uint32_t>(INTERRUPT_POLL_MS)) {
			wait_ms = static_cast<uint32_t>(INTERRUPT_POLL_MS);
		}

		int poll_result = 0;
		if (!poll_fds.empty()) {
			poll_result = PollSockets(poll_fds.data(), poll_fds.size(), static_cast<int>(wait_ms));
		} else {
			std::this_thread::sleep_for(std::chrono::milliseconds(wait_ms));
		}
		if (poll_result < 0) {
#ifdef _WIN32
			int wsa_error = WSAGetLastError();
			if (wsa_error == WSAEINTR) {
				continue;
			}
			error_reason = "smtp_dns_poll_failed_" + std::to_string(wsa_error);
#else
			if (errno == EINTR) {
				continue;
			}
			error_reason = "smtp_dns_poll_failed_" + std::to_string(errno);
#endif
			return false;
		}

		std::vector<ares_fd_events_t> events;
		if (poll_result > 0) {
			for (auto &pfd : poll_fds) {
				if (pfd.revents == 0) {
					continue;
				}
				unsigned int event_mask = ARES_FD_EVENT_NONE;
				if (pfd.revents & (POLLIN | POLLERR | POLLHUP | POLLNVAL)) {
					event_mask |= ARES_FD_EVENT_READ;
				}
				if (pfd.revents & POLLOUT) {
					event_mask |= ARES_FD_EVENT_WRITE;
				}
				if (event_mask != ARES_FD_EVENT_NONE) {
					events.push_back({pfd.fd, event_mask});
				}
			}
		}

		auto process_status = ares_process_fds(channel, events.empty() ? nullptr : events.data(), events.size(),
		                                       ARES_PROCESS_FLAG_NONE);
		if (process_status != ARES_SUCCESS && process_status != ARES_EDESTRUCTION) {
			error_reason = "smtp_" + DnsStatusToReason(process_status);
			return false;
		}
	}
	return true;
}

bool TryParseIpLiteral(const std::string &host, uint16_t port, ResolvedEndpoint &endpoint) {
	sockaddr_in addr4;
	std::memset(&addr4, 0, sizeof(addr4));
	addr4.sin_family = AF_INET;
	addr4.sin_port = htons(port);
	if (inet_pton(AF_INET, host.c_str(), &addr4.sin_addr) == 1) {
		std::memset(&endpoint.address, 0, sizeof(endpoint.address));
		std::memcpy(&endpoint.address, &addr4, sizeof(addr4));
		endpoint.length = sizeof(addr4);
		endpoint.description = EndpointToString(reinterpret_cast<const sockaddr *>(&addr4), sizeof(addr4));
		return true;
	}

	sockaddr_in6 addr6;
	std::memset(&addr6, 0, sizeof(addr6));
	addr6.sin6_family = AF_INET6;
	addr6.sin6_port = htons(port);
	if (inet_pton(AF_INET6, host.c_str(), &addr6.sin6_addr) == 1) {
		std::memset(&endpoint.address, 0, sizeof(endpoint.address));
		std::memcpy(&endpoint.address, &addr6, sizeof(addr6));
		endpoint.length = sizeof(addr6);
		endpoint.description = EndpointToString(reinterpret_cast<const sockaddr *>(&addr6), sizeof(addr6));
		return true;
	}
	return false;
}

void AddLoopbackEndpoints(uint16_t port, std::vector<ResolvedEndpoint> &endpoints) {
	ResolvedEndpoint endpoint;
	if (TryParseIpLiteral("127.0.0.1", port, endpoint)) {
		endpoints.push_back(endpoint);
	}
	if (TryParseIpLiteral("::1", port, endpoint)) {
		bool duplicate = false;
		for (auto &existing : endpoints) {
			if (existing.length == endpoint.length &&
			    std::memcmp(&existing.address, &endpoint.address, endpoint.length) == 0) {
				duplicate = true;
				break;
			}
		}
		if (!duplicate) {
			endpoints.push_back(endpoint);
		}
	}
}

bool ResolveHostEndpoints(const std::string &host, uint16_t port, std::chrono::milliseconds timeout,
                          std::vector<ResolvedEndpoint> &endpoints, SmtpResult &result,
                          const InterruptCheck &is_interrupted) {
	EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
		return "ResolveHostEndpoints host=" + host + " port=" + std::to_string(port) +
		       " timeout_ms=" + std::to_string(timeout.count());
	});
	std::string init_error;
	if (!EnsureAresInitialized(init_error)) {
		result.reason = init_error.empty() ? "smtp_dns_init_failed" : init_error;
		EmailTrace(AnofoxLogLevel::Warn, "ResolveHostEndpoints init failed reason=" + result.reason);
		return false;
	}

	ResolverSocketTracker tracker;
	ares_options resolver_options;
	std::memset(&resolver_options, 0, sizeof(resolver_options));
	auto timeout_ms = static_cast<uint32_t>(std::max<long long>(timeout.count(),
	                                                        static_cast<long long>(SmtpOptions::MIN_TIMEOUT_MS)));
	if (timeout_ms > SmtpOptions::MAX_CONNECT_TIMEOUT_MS) {
		timeout_ms = SmtpOptions::MAX_CONNECT_TIMEOUT_MS;
	}
	resolver_options.timeout = static_cast<int>(timeout_ms);
	resolver_options.tries = 1;
	resolver_options.sock_state_cb = ResolverOnSocketState;
	resolver_options.sock_state_cb_data = &tracker;

	// Declared before the channel guard: destroying the channel can still fire
	// callbacks that touch `state` (and the socket tracker above), so the guard
	// must be torn down first on every exit path.
	int pending = 0;
	AddressResolveState state;
	state.pending = &pending;

	ares_channel_t *raw_channel = nullptr;
	int init_rc = ares_init_options(&raw_channel, &resolver_options,
	                                ARES_OPT_TIMEOUTMS | ARES_OPT_TRIES | ARES_OPT_SOCK_STATE_CB);
	if (init_rc != ARES_SUCCESS) {
		result.reason = "smtp_" + DnsStatusToReason(init_rc);
		EmailTrace(AnofoxLogLevel::Warn, "ResolveHostEndpoints init options failed reason=" + result.reason);
		return false;
	}
	AresChannelGuard channel(raw_channel);

	std::string service = std::to_string(port);
	ares_addrinfo_hints hints;
	std::memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;

	pending++;
	ares_getaddrinfo(channel.Get(), host.c_str(), service.c_str(), &hints, OnAddressResolved, &state);

	std::string loop_error;
	bool loop_ok = RunResolverLoop(channel.Get(), tracker, pending, loop_error, timeout, is_interrupted);
	// Cancel outstanding queries before `state`/`tracker` leave scope; the
	// guard would otherwise destroy the channel only at function exit.
	channel.Reset();

	if (!loop_ok) {
		result.reason = loop_error.empty() ? "smtp_dns_timeout" : loop_error;
		EmailTraceLazy(AnofoxLogLevel::Debug,
		               [&] { return "ResolveHostEndpoints loop failed reason=" + result.reason; });
		return false;
	}

	if (pending != 0) {
		result.reason = "smtp_dns_incomplete";
		EmailTraceLazy(AnofoxLogLevel::Debug,
		               [&] { return "ResolveHostEndpoints incomplete pending=" + std::to_string(pending); });
		return false;
	}

	if (state.status != ARES_SUCCESS || state.endpoints.empty()) {
		if (!state.error.empty()) {
			result.reason = "smtp_" + state.error;
		} else {
			result.reason = "smtp_dns_no_addresses";
		}
		EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "ResolveHostEndpoints failure reason=" + result.reason; });
		return false;
	}

	endpoints = std::move(state.endpoints);
	EmailTraceLazy(AnofoxLogLevel::Debug,
	               [&] { return "ResolveHostEndpoints success count=" + std::to_string(endpoints.size()); });
	return true;
}

bool SendBuffer(socket_handle sock, const std::string &data, milliseconds timeout, Clock::time_point deadline,
                SmtpResult &result, const InterruptCheck &is_interrupted) {
#ifdef MSG_NOSIGNAL
	constexpr int SEND_FLAGS = MSG_NOSIGNAL;
#else
	constexpr int SEND_FLAGS = 0;
#endif
	size_t sent = 0;
	while (sent < data.size()) {
		auto status = WaitForSocket(sock, false, true, timeout, deadline, &result, "send", is_interrupted);
		if (status == WaitStatus::Timeout) {
			result.reason = Clock::now() >= deadline ? "smtp_overall_timeout" : "smtp_write_timeout";
			return false;
		}
		if (status == WaitStatus::Error) {
			result.reason = "smtp_write_error";
			return false;
		}
		auto remaining = data.size() - sent;
#ifdef _WIN32
		int chunk = static_cast<int>(remaining > INT_MAX ? INT_MAX : remaining);
		int rc = send(sock, data.data() + sent, chunk, SEND_FLAGS);
#else
		ssize_t rc = send(sock, data.data() + sent, remaining, SEND_FLAGS);
#endif
		if (rc < 0) {
			int err = LastSocketError();
			if (IsWouldBlock(err)) {
				continue;
			}
			result.reason = "smtp_write_error";
			result.transcript.push_back({"Write error: " + SocketErrorMessage(err)});
			return false;
		}
		if (rc == 0) {
			result.reason = "smtp_write_error";
			result.transcript.push_back({"Write error: connection closed"});
			return false;
		}
		sent += static_cast<size_t>(rc);
	}
	return true;
}

//! Sends one command line (`command` without its CRLF). A control character
//! would end the line early and start a second command, so it is refused before
//! anything is recorded or sent.
bool SendCommand(socket_handle sock, const std::string &command, milliseconds timeout, Clock::time_point deadline,
                 SmtpResult &result, const InterruptCheck &is_interrupted) {
	if (HasControlChar(command)) {
		result.reason = "smtp_invalid_command";
		return false;
	}
	result.transcript.push_back({"C: " + command});
	return SendBuffer(sock, command + "\r\n", timeout, deadline, result, is_interrupted);
}

bool ReadLine(socket_handle sock, std::string &buffer, std::string &line, milliseconds timeout,
              Clock::time_point deadline, SmtpResponseBudget &budget, SmtpResult &result,
              const std::string &timeout_reason, const std::string &error_reason,
              const InterruptCheck &is_interrupted) {
	char temp[512];
	while (true) {
		auto pos = buffer.find("\r\n");
		if (pos != std::string::npos) {
			line = buffer.substr(0, pos);
			buffer.erase(0, pos + 2);
			if (!budget.AcceptLine(line.size() + 2)) {
				result.reason = "smtp_response_too_large";
				result.transcript.push_back({"Response exceeds SMTP protocol limits"});
				return false;
			}
			result.transcript.push_back({"S: " + line});
			return true;
		}
		if (!budget.AcceptPartialLine(buffer.size())) {
			result.reason = "smtp_response_too_large";
			result.transcript.push_back({"Response line exceeds maximum length"});
			return false;
		}
		auto status = WaitForSocket(sock, true, false, timeout, deadline, &result, "read", is_interrupted);
		if (status == WaitStatus::Timeout) {
			result.reason = Clock::now() >= deadline ? "smtp_overall_timeout" : timeout_reason;
			return false;
		}
		if (status == WaitStatus::Error) {
			result.reason = error_reason;
			return false;
		}
#ifdef _WIN32
		int rc = recv(sock, temp, static_cast<int>(sizeof(temp)), 0);
#else
		ssize_t rc = recv(sock, temp, sizeof(temp), 0);
#endif
		if (rc < 0) {
			int err = LastSocketError();
			if (IsWouldBlock(err)) {
				continue;
			}
			result.reason = error_reason;
			result.transcript.push_back({"Read error: " + SocketErrorMessage(err)});
			return false;
		}
		if (rc == 0) {
			result.reason = error_reason;
			result.transcript.push_back({"Read error: connection closed"});
			return false;
		}
		buffer.append(temp, static_cast<size_t>(rc));
	}
}

int ParseSmtpCode(const std::string &response) {
	if (response.size() < 3 || !std::isdigit(static_cast<unsigned char>(response[0])) ||
	    !std::isdigit(static_cast<unsigned char>(response[1])) ||
	    !std::isdigit(static_cast<unsigned char>(response[2]))) {
		return -1;
	}
	return (response[0] - '0') * 100 + (response[1] - '0') * 10 + (response[2] - '0');
}

bool ReadResponse(socket_handle sock, std::string &buffer, milliseconds timeout, Clock::time_point deadline,
                  SmtpResult &result, int &code, const std::string &timeout_reason,
                  const std::string &error_reason, const InterruptCheck &is_interrupted) {
	SmtpResponseBudget budget;
	std::string line;
	if (!ReadLine(sock, buffer, line, timeout, deadline, budget, result, timeout_reason, error_reason,
	              is_interrupted)) {
		return false;
	}
	code = ParseSmtpCode(line);
	if (code < 0) {
		result.reason = "smtp_invalid_response";
		return false;
	}
	while (line.size() > 3 && line[3] == '-') {
		if (!ReadLine(sock, buffer, line, timeout, deadline, budget, result, timeout_reason, error_reason,
		              is_interrupted)) {
			return false;
		}
		int line_code = ParseSmtpCode(line);
		if (line_code != code) {
			result.reason = "smtp_invalid_response";
			return false;
		}
	}
	return true;
}

bool ConnectSocket(socket_handle sock, const sockaddr *addr, socklen_t length, milliseconds timeout,
                   Clock::time_point deadline, std::string &endpoint, SmtpResult &result,
                   const InterruptCheck &is_interrupted) {
	int rc = connect(sock, addr, length);
	if (rc == 0) {
		endpoint = EndpointToString(addr, length);
		return true;
	}
	int err = LastSocketError();
	if (!IsWouldBlock(err)
#ifdef _WIN32
	    && err != WSAEINPROGRESS
#else
	    && err != EINPROGRESS
#endif
	) {
		result.reason = "smtp_connect_error";
		result.transcript.push_back({"Connect error: " + SocketErrorMessage(err)});
		return false;
	}
	auto status = WaitForSocket(sock, false, true, timeout, deadline, &result, "connect", is_interrupted);
	if (status == WaitStatus::Timeout) {
		result.reason = Clock::now() >= deadline ? "smtp_overall_timeout" : "smtp_connect_timeout";
		return false;
	}
	if (status == WaitStatus::Error) {
		result.reason = "smtp_connect_error";
		return false;
	}
	int so_error = 0;
#ifdef _WIN32
	int optlen = sizeof(so_error);
#else
	socklen_t optlen = sizeof(so_error);
#endif
	if (getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&so_error), &optlen) != 0) {
		result.reason = "smtp_connect_error";
		return false;
	}
	if (so_error != 0) {
#ifdef _WIN32
		result.reason = so_error == WSAETIMEDOUT ? "smtp_connect_timeout" : "smtp_connect_error";
#else
		result.reason = so_error == ETIMEDOUT ? "smtp_connect_timeout" : "smtp_connect_error";
#endif
		result.transcript.push_back({"Connect error: " + SocketErrorMessage(so_error)});
		return false;
	}
	endpoint = EndpointToString(addr, length);
	return true;
}

//! One connection to a mail host, usable for one recipient after the other
struct SmtpSession {
	SocketGuard socket;
	//! Bytes received but not read as a line yet
	std::string read_buffer;
	//! Recipients asked about over this connection
	size_t recipients = 0;

	bool IsOpen() const {
		return socket.IsValid();
	}
	void Close() {
		socket.Reset();
		read_buffer.clear();
		recipients = 0;
	}
};

milliseconds IoTimeout(const SmtpOptions &options) {
	return ToDuration(options.read_timeout_ms, SmtpOptions::MAX_READ_TIMEOUT_MS);
}

//! The time all hosts together get for one address
Clock::time_point OverallDeadline(const SmtpOptions &options) {
	return Clock::now() +
	       ToDuration(options.connect_timeout_ms + options.read_timeout_ms, SmtpOptions::MAX_TOTAL_TIMEOUT_MS);
}

//! Everything that ends up in a command line is checked before a socket is opened
bool AreCommandArgumentsSafe(const std::string &email, const SmtpOptions &options) {
	return IsSafeSmtpValue(options.helo_domain, SMTP_MAX_DOMAIN_LENGTH) &&
	       IsSafeSmtpValue(options.mail_from, SMTP_MAX_ADDRESS_LENGTH) &&
	       IsSafeSmtpValue(email, SMTP_MAX_ADDRESS_LENGTH);
}

SmtpResult RefusedCommandResult() {
	SmtpResult refused;
	refused.reason = "smtp_invalid_command";
	DebugTrace([] { return "refused: a command argument has forbidden characters or is too long"; });
	return refused;
}

//! Sends a command and reads the reply. Returns the reply code, or -1 with the
//! reason in `result` when the exchange failed.
int ExchangeCommand(SmtpSession &session, const std::string &command, const SmtpOptions &options,
                    Clock::time_point deadline, SmtpResult &result, const InterruptCheck &is_interrupted) {
	const auto io_timeout = IoTimeout(options);
	int code = 0;
	if (!SendCommand(session.socket.Get(), command, io_timeout, deadline, result, is_interrupted) ||
	    !ReadResponse(session.socket.Get(), session.read_buffer, io_timeout, deadline, result, code,
	                  "smtp_read_timeout", "smtp_read_error", is_interrupted)) {
		return -1;
	}
	return code;
}

//! Opens a connection to `host` and gets it to the point where the server has
//! accepted MAIL FROM and the first recipient can be asked. False with the reason
//! in `attempt` when that fails. The caller has checked the command arguments.
bool OpenSession(const std::string &host, const SmtpOptions &options, Clock::time_point deadline, SmtpResult &attempt,
                 SmtpSession &session, const InterruptCheck &is_interrupted) {
	session.Close();
	if (!IsSafeSmtpValue(host, SMTP_MAX_DOMAIN_LENGTH)) {
		// Comes from the DNS answer, so it says nothing about the address
		attempt.reason = "smtp_invalid_host";
		attempt.transcript.push_back({"Skip host with an invalid name"});
		DebugTrace([] { return "refused: invalid mail host name"; });
		return false;
	}
	attempt.transcript.push_back({"Attempt host: " + host});
	EmailTraceLazy(AnofoxLogLevel::Debug,
	               [&] { return "SMTP attempt host=" + host + " port=" + std::to_string(options.port); });
	if (!EnsureSocketSubsystem(attempt)) {
		EmailTrace(AnofoxLogLevel::Error, "SMTP socket subsystem unavailable reason=" + attempt.reason);
		return false;
	}

	auto connect_timeout = ToDuration(options.connect_timeout_ms, SmtpOptions::MAX_CONNECT_TIMEOUT_MS);
	auto io_timeout = IoTimeout(options);

	std::vector<ResolvedEndpoint> endpoints;
	ResolvedEndpoint literal_endpoint;
	if (TryParseIpLiteral(host, options.port, literal_endpoint)) {
		endpoints.push_back(literal_endpoint);
	} else {
		auto lower_host = ToLowerCopy(host);
		if (IsLoopbackHost(lower_host)) {
			if (!options.allow_private_ips) {
				attempt.reason = "smtp_private_address_blocked";
				attempt.transcript.push_back({"Blocked loopback host: " + host});
				EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP blocked loopback host=" + host; });
				return false;
			}
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP host recognized as loopback: " + host; });
			AddLoopbackEndpoints(options.port, endpoints);
		} else if (HasReservedSuffix(lower_host)) {
			attempt.reason = "smtp_dns_reserved_domain";
			attempt.transcript.push_back({"Skip reserved domain: " + host});
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP reserved domain skipped host=" + host; });
			return false;
		} else {
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP resolving host via DNS: " + host; });
			auto resolve_timeout = ClampToDeadline(connect_timeout, Clock::now(), deadline);
			if (resolve_timeout <= milliseconds::zero()) {
				attempt.reason = "smtp_overall_timeout";
				attempt.transcript.push_back({"Overall SMTP timeout reached before resolving host: " + host});
				return false;
			}
			if (!ResolveHostEndpoints(host, options.port, resolve_timeout, endpoints, attempt, is_interrupted)) {
				EmailTraceLazy(AnofoxLogLevel::Debug,
				               [&] { return "SMTP DNS resolution failed reason=" + attempt.reason; });
				return false;
			}
		}
	}

	if (endpoints.empty()) {
		attempt.reason = "smtp_dns_no_addresses";
		EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP no endpoints resolved host=" + host; });
		return false;
	}
	if (!options.allow_private_ips) {
		RemoveNonPublicEndpoints(endpoints, attempt);
		if (endpoints.empty()) {
			attempt.reason = "smtp_private_address_blocked";
			return false;
		}
	}

	EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
		return "SMTP attempting " + std::to_string(endpoints.size()) + " endpoints for host=" + host;
	});
	// Why the most recent endpoint could not be connected; the next one is tried
	std::string last_connect_reason;
	for (auto &endpoint : endpoints) {
		// RAII socket ownership (issue #60): the guard closes the descriptor on
		// every continue/return below, so no manual close calls are needed.
		SocketGuard sock(socket(endpoint.address.ss_family, SOCK_STREAM, 0));
		if (!sock.IsValid()) {
			attempt.transcript.push_back({"Socket creation failed: " + SocketErrorMessage(LastSocketError())});
			EmailTraceLazy(AnofoxLogLevel::Debug,
			               [&] { return "SMTP socket creation failed endpoint=" + endpoint.description; });
			continue;
		}
		DisableSigPipe(sock.Get());
		if (!SetNonBlocking(sock.Get(), true)) {
			attempt.transcript.push_back({"Failed to set non-blocking mode: " + SocketErrorMessage(LastSocketError())});
			EmailTraceLazy(AnofoxLogLevel::Debug,
			               [&] { return "SMTP failed to set non-blocking endpoint=" + endpoint.description; });
			continue;
		}

		if (!endpoint.description.empty()) {
			attempt.transcript.push_back({"Resolved endpoint: " + endpoint.description});
		}

		std::string endpoint_str;
		if (!ConnectSocket(sock.Get(), reinterpret_cast<const sockaddr *>(&endpoint.address), endpoint.length,
		                   connect_timeout, deadline, endpoint_str, attempt, is_interrupted)) {
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
				return "SMTP connect failed endpoint=" + endpoint.description + " reason=" + attempt.reason;
			});
			if (attempt.reason == "smtp_overall_timeout" || Clock::now() >= deadline) {
				return false;
			}
			if (!attempt.reason.empty()) {
				last_connect_reason = attempt.reason;
				attempt.reason.clear();
			}
			continue;
		}

		attempt.transcript.push_back({"Connected to " + endpoint_str});
		EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP connected to " + endpoint_str; });

		// Closes the connection again unless the server accepts MAIL FROM below
		SmtpSession opened;
		opened.socket = std::move(sock);

		int code = 0;
		if (!ReadResponse(opened.socket.Get(), opened.read_buffer, io_timeout, deadline, attempt, code,
		                  "smtp_greeting_timeout", "smtp_greeting_error", is_interrupted)) {
			EmailTraceLazy(AnofoxLogLevel::Debug,
			               [&] { return "SMTP greeting read failed reason=" + attempt.reason; });
			return false;
		}
		if (code / 100 != 2) {
			attempt.reason = "smtp_invalid_greeting";
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP greeting invalid code=" + std::to_string(code); });
			return false;
		}

		code = ExchangeCommand(opened, "EHLO " + options.helo_domain, options, deadline, attempt, is_interrupted);
		if (code < 0) {
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP EHLO failed reason=" + attempt.reason; });
			return false;
		}
		if (code / 100 != 2) {
			attempt.reason = "smtp_helo_rejected";
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP EHLO rejected code=" + std::to_string(code); });
			return false;
		}

		code = ExchangeCommand(opened, "MAIL FROM:<" + options.mail_from + ">", options, deadline, attempt,
		                       is_interrupted);
		if (code < 0) {
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP MAIL FROM failed reason=" + attempt.reason; });
			return false;
		}
		if (code / 100 != 2) {
			attempt.reason = "smtp_mail_from_rejected";
			EmailTraceLazy(AnofoxLogLevel::Debug,
			               [&] { return "SMTP MAIL FROM rejected code=" + std::to_string(code); });
			return false;
		}
		session = std::move(opened);
		return true;
	}

	if (attempt.reason.empty()) {
		attempt.reason = last_connect_reason.empty() ? "smtp_connect_error" : last_connect_reason;
	}
	EmailTraceLazy(AnofoxLogLevel::Debug,
	               [&] { return "SMTP exhausted endpoints host=" + host + " last_reason=" + attempt.reason; });
	return false;
}

//! Asks whether the server takes mail for `email`; MAIL FROM has been accepted.
//! Sets the outcome in `attempt` and returns the reply code, or -1 when the
//! exchange failed.
int AskRecipient(SmtpSession &session, const std::string &email, const SmtpOptions &options,
                 Clock::time_point deadline, SmtpResult &attempt, const InterruptCheck &is_interrupted) {
	session.recipients++;
	const int code =
	    ExchangeCommand(session, "RCPT TO:<" + email + ">", options, deadline, attempt, is_interrupted);
	if (code < 0) {
		EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP RCPT TO failed reason=" + attempt.reason; });
		return code;
	}
	if (code / 100 == 2) {
		attempt.success = true;
		attempt.reason.clear();
	} else if (code / 100 == 4) {
		// 4xx is a temporary refusal (greylisting, rate limit, mailbox busy):
		// it says nothing definite about the mailbox
		attempt.reason = "smtp_recipient_deferred";
	} else {
		attempt.reason = "smtp_recipient_rejected";
	}
	EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
		return "SMTP RCPT TO " + (attempt.success ? std::string("accepted") : "refused reason=" + attempt.reason) +
		       " code=" + std::to_string(code);
	});
	return code;
}

//! Asks about a further recipient over a connection already used for another one.
//! True when the reply is an answer about the mailbox. Everything else (dropped
//! connection, timeout, temporary refusal, a policy or sequence error) may be due
//! to the reuse: the caller then asks again over a new connection.
bool AskNextRecipient(SmtpSession &session, const std::string &email, const SmtpOptions &options,
                      Clock::time_point deadline, SmtpResult &attempt, const InterruptCheck &is_interrupted) {
	attempt.transcript.push_back({"Reuse connection"});
	for (const auto &command : {std::string("RSET"), "MAIL FROM:<" + options.mail_from + ">"}) {
		const int code = ExchangeCommand(session, command, options, deadline, attempt, is_interrupted);
		if (code / 100 != 2) {
			return false;
		}
	}
	const int code = AskRecipient(session, email, options, deadline, attempt, is_interrupted);
	if (attempt.success) {
		return true;
	}
	// 503 bad sequence, 521 no mail accepted, 554 transaction failed: about the session
	return code / 100 == 5 && code != 503 && code != 521 && code != 554;
}

//! Says goodbye and closes the connection. A failure does not matter any more.
void QuitSession(SmtpSession &session, const SmtpOptions &options, const InterruptCheck &is_interrupted) {
	if (!session.IsOpen()) {
		return;
	}
	SmtpResult ignored;
	const auto io_timeout = IoTimeout(options);
	SendCommand(session.socket.Get(), "QUIT", io_timeout, Clock::now() + io_timeout, ignored, is_interrupted);
	session.Close();
}

//! Asks one host about one address over a connection of its own
SmtpResult AttemptHost(const std::string &email, const std::string &host, const SmtpOptions &options,
                       Clock::time_point deadline, const InterruptCheck &is_interrupted) {
	if (!AreCommandArgumentsSafe(email, options)) {
		return RefusedCommandResult();
	}
	SmtpResult attempt;
	SmtpSession session;
	if (!OpenSession(host, options, deadline, attempt, session, is_interrupted)) {
		return attempt;
	}
	AskRecipient(session, email, options, deadline, attempt, is_interrupted);
	if (attempt.success) {
		SendCommand(session.socket.Get(), "QUIT", IoTimeout(options), deadline, attempt, is_interrupted);
		// The answer stands even when saying goodbye fails
		attempt.reason.clear();
		EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "SMTP verification success host=" + host; });
	}
	return attempt;
}

//! No connection to the host could be opened, whatever address is asked about
bool IsHostUnreachable(const std::string &reason) {
	return reason == "smtp_connect_timeout" || reason == "smtp_connect_error" ||
	       reason == "smtp_private_address_blocked";
}

//! Process-wide cache of hosts no connection could be opened to. All entries live
//! equally long, so the order they were stored in is the order they expire in and
//! every operation is O(1).
class DeadSmtpHostCache {
public:
	static DeadSmtpHostCache &Get() {
		static DeadSmtpHostCache cache;
		return cache;
	}

	//! True, with the reason, when `host` failed recently with a connect timeout of
	//! at least ours; raising the timeout setting therefore takes effect at once
	bool Lookup(const std::string &host, const SmtpOptions &options, std::string &reason) {
		const auto key = KeyFor(host, options);
		std::lock_guard<std::mutex> guard(mutex);
		auto it = entries.find(key);
		if (it == entries.end()) {
			return false;
		}
		if (Clock::now() >= it->second.expires_at) {
			EraseLocked(it);
			return false;
		}
		if (options.connect_timeout_ms > it->second.cached_connect_timeout_ms) {
			return false;
		}
		reason = it->second.reason;
		return true;
	}

	void Store(const std::string &host, const SmtpOptions &options, const std::string &reason) {
		const auto key = KeyFor(host, options);
		std::lock_guard<std::mutex> guard(mutex);
		const auto now = Clock::now();
		auto existing = entries.find(key);
		if (existing != entries.end()) {
			if (now < existing->second.expires_at &&
			    existing->second.cached_connect_timeout_ms > options.connect_timeout_ms) {
				// The entry answers more checks than the new one would
				return;
			}
			EraseLocked(existing);
		}
		// The front expires first, so it is the expired entry if there is one
		while (!order.empty() && entries.size() >= SMTP_DEAD_HOST_CACHE_MAX_ENTRIES) {
			auto oldest = entries.find(order.front());
			if (oldest != entries.end() && oldest->second.position == order.begin()) {
				EraseLocked(oldest);
			} else {
				order.pop_front();
			}
		}
		Entry entry;
		entry.reason = reason;
		entry.cached_connect_timeout_ms = options.connect_timeout_ms;
		entry.expires_at = now + std::chrono::seconds(SMTP_DEAD_HOST_TTL_SECONDS);
		entry.position = order.insert(order.end(), key);
		entries.emplace(key, std::move(entry));
	}

private:
	struct Entry {
		std::string reason;
		uint32_t cached_connect_timeout_ms = 0;
		Clock::time_point expires_at;
		std::list<std::string>::iterator position;
	};
	using EntryMap = std::unordered_map<std::string, Entry>;

	static std::string KeyFor(const std::string &host, const SmtpOptions &options) {
		return ToLowerCopy(host) + '\n' + std::to_string(options.port) + (options.allow_private_ips ? "\nprivate" : "");
	}

	void EraseLocked(EntryMap::iterator it) {
		order.erase(it->second.position);
		entries.erase(it);
	}

	std::mutex mutex;
	EntryMap entries;
	std::list<std::string> order;
};

//! Whether a check that starts now can use its whole connect timeout. A failure by
//! timeout under a shorter one says little about the host and is not cached.
bool HasFullConnectTimeout(const SmtpOptions &options, Clock::time_point deadline) {
	return deadline - Clock::now() >= ToDuration(options.connect_timeout_ms, SmtpOptions::MAX_CONNECT_TIMEOUT_MS);
}

//! Remembers `host` when `reason` says that no connection to it can be opened
void RememberIfDead(const std::string &host, const SmtpOptions &options, const std::string &reason,
                    bool had_full_timeout) {
	const bool timed_out = reason == "smtp_connect_timeout" || reason == "smtp_dns_timeout";
	const bool is_dead =
	    IsHostUnreachable(reason) || reason == "smtp_dns_timeout" || reason == "smtp_dns_server_unreachable";
	if (is_dead && (had_full_timeout || !timed_out)) {
		DeadSmtpHostCache::Get().Store(host, options, reason);
		EmailTraceLazy(AnofoxLogLevel::Debug,
		               [&] { return "SMTP host remembered as unreachable host=" + host + " reason=" + reason; });
	}
}

//! Whether `host` is known to be dead; `attempt` then says so
bool SkipIfDead(const std::string &host, const SmtpOptions &options, SmtpResult &attempt) {
	std::string reason;
	if (!DeadSmtpHostCache::Get().Lookup(host, options, reason)) {
		return false;
	}
	attempt.transcript.push_back({"Skip unreachable host: " + host + " (" + reason + ")"});
	attempt.reason = reason;
	EmailTraceLazy(AnofoxLogLevel::Debug,
	               [&] { return "SMTP skipped unreachable host=" + host + " reason=" + reason; });
	return true;
}

//! Combines the answers of the mail hosts of one address
class HostOutcomes {
public:
	//! Adds the attempt at `host`; true when it settles the question, so that no
	//! further host is asked
	bool Add(const std::string &host, SmtpResult attempt) {
		combined.transcript.insert(combined.transcript.end(), std::make_move_iterator(attempt.transcript.begin()),
		                           std::make_move_iterator(attempt.transcript.end()));
		if (attempt.success) {
			combined.success = true;
			return true;
		}
		if (attempt.reason == "smtp_recipient_rejected") {
			// A permanent (5xx) refusal of the mailbox by a mail host is the
			// answer; other hosts of the domain are not asked again
			combined.reason = attempt.reason;
			return true;
		}
		if (IsHostUnreachable(attempt.reason)) {
			combined.unreachable_hosts.emplace_back(host, attempt.reason);
		}
		if (!attempt.reason.empty()) {
			last_reason = attempt.reason;
			if (first_transient_reason.empty() &&
			    ClassifyEmailFailure(attempt.reason) == EmailFailureKind::UNKNOWN) {
				first_transient_reason = attempt.reason;
			}
		}
		return false;
	}

	//! The result when the time was up before `host` could be asked
	SmtpResult TimeOut(const std::string &host) {
		combined.reason = "smtp_overall_timeout";
		combined.transcript.push_back({"Overall SMTP timeout reached before trying host: " + host});
		return std::move(combined);
	}

	SmtpResult Finish() {
		if (!combined.success && combined.reason.empty()) {
			combined.reason = first_transient_reason.empty() ? last_reason : first_transient_reason;
		}
		return std::move(combined);
	}

private:
	SmtpResult combined;
	std::string last_reason = "smtp_verification_failed";
	//! The first failure that leaves the outcome open. It wins over a definite
	//! failure of another host: a stale backup MX whose name no longer exists must
	//! not turn the timeout of the primary into "invalid address".
	std::string first_transient_reason;
};

//! Asks the hosts from position `first` on, until one settles the question
SmtpResult AskHosts(const std::string &email, const std::vector<std::string> &hosts, size_t first,
                    const SmtpOptions &options, Clock::time_point deadline, HostOutcomes outcomes,
                    const InterruptCheck &is_interrupted) {
	for (size_t i = first; i < hosts.size(); i++) {
		const auto &host = hosts[i];
		if (Clock::now() >= deadline) {
			return outcomes.TimeOut(host);
		}
		SmtpResult attempt;
		// An address that cannot stand in a command is refused by AttemptHost,
		// also when the host is known to be dead
		if (!AreCommandArgumentsSafe(email, options) || !SkipIfDead(host, options, attempt)) {
			const bool had_full_timeout = HasFullConnectTimeout(options, deadline);
			attempt = AttemptHost(email, host, options, deadline, is_interrupted);
			RememberIfDead(host, options, attempt.reason, had_full_timeout);
		}
		if (outcomes.Add(host, std::move(attempt))) {
			break;
		}
	}
	return outcomes.Finish();
}

//! The connection to one mail host that the addresses of a group share
class PooledConnection {
public:
	PooledConnection(const std::string &host_p, const SmtpOptions &options_p, const InterruptCheck &is_interrupted_p)
	    : host(host_p), options(options_p), is_interrupted(is_interrupted_p) {
	}

	//! Asks about `email`. `deadline` is the overall deadline of this address; it
	//! starts anew when a reused connection failed, so that the retry has the time
	//! it would have had without sharing.
	SmtpResult Ask(const std::string &email, Clock::time_point &deadline) {
		if (!AreCommandArgumentsSafe(email, options)) {
			return RefusedCommandResult();
		}
		if (session.recipients >= SMTP_MAX_RECIPIENTS_PER_SESSION) {
			Quit();
		}
		SmtpResult attempt;
		if (session.IsOpen()) {
			const auto answered = session.recipients;
			if (AskNextRecipient(session, email, options, deadline, attempt, is_interrupted)) {
				return attempt;
			}
			session.Close();
			if (answered <= 1) {
				// The server refuses even a second recipient (one message per
				// connection, greylisting): sharing gains nothing here, stop trying
				reuse = false;
			}
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
				return "SMTP reused connection failed host=" + host + " reason=" + attempt.reason +
				       ", retrying on a new connection";
			});
			auto transcript = std::move(attempt.transcript);
			transcript.push_back({"Reused connection failed, retrying on a new connection"});
			attempt = SmtpResult();
			attempt.transcript = std::move(transcript);
			deadline = OverallDeadline(options);
		}
		if (SkipIfDead(host, options, attempt)) {
			return attempt;
		}
		const bool had_full_timeout = HasFullConnectTimeout(options, deadline);
		if (!OpenSession(host, options, deadline, attempt, session, is_interrupted)) {
			RememberIfDead(host, options, attempt.reason, had_full_timeout);
			return attempt;
		}
		const int code = AskRecipient(session, email, options, deadline, attempt, is_interrupted);
		if (code < 0 || code == 421 || code == 521) {
			// The exchange failed, or the server said that it closes the connection
			session.Close();
		} else if (!reuse) {
			Quit();
		}
		return attempt;
	}

	void Quit() {
		QuitSession(session, options, is_interrupted);
	}

private:
	const std::string &host;
	const SmtpOptions &options;
	const InterruptCheck &is_interrupted;
	SmtpSession session;
	//! Keep the connection open for the next address
	bool reuse = true;
};

} // namespace

bool IsSafeSmtpValue(const std::string &value, size_t max_length) {
	if (value.empty() || value.size() > max_length) {
		return false;
	}
	return std::none_of(value.begin(), value.end(),
	                    [](unsigned char c) { return c <= 0x20 || c == 0x7f || c == '<' || c == '>'; });
}

bool SmtpResponseBudget::AcceptLine(size_t line_bytes) {
	if (line_bytes > SmtpLimits::MAX_LINE_BYTES) {
		return false;
	}
	line_count++;
	if (line_count > SmtpLimits::MAX_RESPONSE_LINES) {
		return false;
	}
	total_bytes += line_bytes;
	return total_bytes <= SmtpLimits::MAX_RESPONSE_BYTES;
}

bool SmtpResponseBudget::AcceptPartialLine(size_t buffered_bytes) const {
	return buffered_bytes <= SmtpLimits::MAX_LINE_BYTES;
}

std::chrono::milliseconds ClampToDeadline(std::chrono::milliseconds op_timeout,
                                          std::chrono::steady_clock::time_point now,
                                          std::chrono::steady_clock::time_point deadline) {
	if (op_timeout < std::chrono::milliseconds::zero()) {
		op_timeout = std::chrono::milliseconds::zero();
	}
	if (now >= deadline) {
		return std::chrono::milliseconds::zero();
	}
	auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
	return std::min(op_timeout, remaining);
}

SmtpClient::SmtpClient(const SmtpOptions &options_p) : options(options_p) {
	if (options.port == 0) {
		options.port = 25;
	}
	if (options.connect_timeout_ms < SmtpOptions::MIN_TIMEOUT_MS) {
		options.connect_timeout_ms = SmtpOptions::MIN_TIMEOUT_MS;
	}
	if (options.read_timeout_ms < SmtpOptions::MIN_TIMEOUT_MS) {
		options.read_timeout_ms = SmtpOptions::MIN_TIMEOUT_MS;
	}
	if (options.connect_timeout_ms > SmtpOptions::MAX_CONNECT_TIMEOUT_MS) {
		options.connect_timeout_ms = SmtpOptions::MAX_CONNECT_TIMEOUT_MS;
	}
	if (options.read_timeout_ms > SmtpOptions::MAX_READ_TIMEOUT_MS) {
		options.read_timeout_ms = SmtpOptions::MAX_READ_TIMEOUT_MS;
	}
	if (options.helo_domain.empty()) {
		options.helo_domain = "duckdb.local";
	}
	if (options.mail_from.empty()) {
		options.mail_from = "validator@duckdb.local";
	}
}

SmtpResult SmtpClient::Verify(const std::string &email, const std::vector<std::string> &mx_hosts,
                              const std::function<bool()> &is_interrupted) {
	if (mx_hosts.empty()) {
		SmtpResult no_hosts;
		no_hosts.reason = "smtp_no_hosts";
		no_hosts.transcript.push_back({"No MX hosts provided for SMTP verification"});
		return no_hosts;
	}
	return AskHosts(email, mx_hosts, 0, options, OverallDeadline(options), HostOutcomes(), is_interrupted);
}

std::vector<SmtpResult> SmtpClient::VerifyBatch(const std::vector<SmtpBatchRequest> &requests,
                                                const std::function<bool()> &is_interrupted) {
	std::vector<SmtpResult> results(requests.size());
	//! Positions of the requests with the same first mail host, in request order
	std::vector<std::vector<size_t>> groups;
	std::unordered_map<std::string, size_t> group_of_host;
	for (size_t i = 0; i < requests.size(); i++) {
		if (requests[i].mx_hosts.empty()) {
			groups.push_back({i});
			continue;
		}
		const auto entry = group_of_host.emplace(ToLowerCopy(requests[i].mx_hosts[0]), groups.size());
		if (entry.second) {
			groups.emplace_back();
		}
		groups[entry.first->second].push_back(i);
	}

	for (const auto &group : groups) {
		ThrowIfInterrupted(is_interrupted);
		if (group.size() == 1) {
			const auto &request = requests[group[0]];
			results[group[0]] = Verify(request.email, request.mx_hosts, is_interrupted);
		} else {
			VerifyGroup(requests, group, is_interrupted, results);
		}
	}
	return results;
}

void SmtpClient::VerifyGroup(const std::vector<SmtpBatchRequest> &requests, const std::vector<size_t> &group,
                             const std::function<bool()> &is_interrupted, std::vector<SmtpResult> &results) {
	EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
		return "SMTP batch host=" + requests[group[0]].mx_hosts[0] + " recipients=" + std::to_string(group.size());
	});
	PooledConnection primary(requests[group[0]].mx_hosts[0], options, is_interrupted);
	for (const auto index : group) {
		ThrowIfInterrupted(is_interrupted);
		const auto &request = requests[index];
		auto deadline = OverallDeadline(options);
		HostOutcomes outcomes;
		if (outcomes.Add(request.mx_hosts[0], primary.Ask(request.email, deadline))) {
			results[index] = outcomes.Finish();
		} else {
			// The backup hosts of this address, as without a shared connection
			results[index] = AskHosts(request.email, request.mx_hosts, 1, options, deadline, std::move(outcomes),
			                          is_interrupted);
		}
	}
	primary.Quit();
}

} // namespace email
} // namespace anofox
} // namespace duckdb
