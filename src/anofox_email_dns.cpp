#include "anofox_email_dns.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/main/client_context.hpp"

#include <algorithm>
#include <ares.h>
#include <chrono>
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <list>
#include <memory>
#include <string>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>
#include "anofox_email_logging.hpp"
#include "anofox_raii.hpp"
#include "duckdb/common/string_util.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
// Undefine Windows min/max macros that conflict with std::min/max and std::numeric_limits
#undef min
#undef max
#else
#include <arpa/inet.h>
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

using Clock = std::chrono::steady_clock;

constexpr uint32_t DEFAULT_TIMEOUT_MS = 1000;
constexpr uint32_t DEFAULT_TRIES = 1;
//! Longest single wait, so an interrupted query stops promptly
constexpr uint32_t INTERRUPT_POLL_MS = 50;

//! What the queries that run at the same time share
struct WindowProgress {
	//! Queries whose callback has not run yet
	size_t pending = 0;
	//! Set before outstanding queries are cancelled: a callback that runs later
	//! reports the cancellation, not an answer, and is ignored
	bool closed = false;
};

struct MxQueryState {
	WindowProgress *progress = nullptr;
	//! The query finished, with an answer or with an error
	bool settled = false;
	ares_status_t status = ARES_EDESTRUCTION;
	std::string error;
	std::vector<MxRecord> records;
};

struct AddrInfoState {
	WindowProgress *progress = nullptr;
	bool settled = false;
	int status = ARES_EDESTRUCTION;
	std::string error;
	std::vector<std::string> addresses;
};

//! Marks a query as finished exactly once. False when it does not count any more:
//! already finished, or cancelled by the window deadline.
template <class STATE>
bool SettleQuery(STATE &state) {
	if (state.settled || state.progress->closed) {
		return false;
	}
	state.settled = true;
	state.progress->pending--;
	return true;
}

struct SocketState {
	bool readable = false;
	bool writable = false;
};

struct SocketTracker {
	std::unordered_map<ares_socket_t, SocketState> sockets;
};

std::string MapAresStatus(int status) {
	switch (status) {
	case ARES_ENOTFOUND:
		return "dns_domain_not_found";
	case ARES_ENODATA:
		return "dns_no_records";
	case ARES_ETIMEOUT:
		return "dns_timeout";
	case ARES_ECONNREFUSED:
		return "dns_server_unreachable";
	case ARES_ENOMEM:
		return "dns_out_of_memory";
	default:
		return "dns_error_" + std::to_string(status);
	}
}

//! poll()/WSAPoll() wrapper: unlike select(), it has no FD_SETSIZE limit, so
//! arbitrary descriptor values are safe (issue #47).
int PollSockets(struct pollfd *fds, size_t count, int timeout_ms) {
#ifdef _WIN32
	return WSAPoll(fds, static_cast<ULONG>(count), timeout_ms);
#else
	return poll(fds, static_cast<nfds_t>(count), timeout_ms);
#endif
}

void OnSocketState(void *arg, ares_socket_t socket_fd, int readable, int writable) {
	if (!arg) {
		return;
	}
	auto &tracker = *reinterpret_cast<SocketTracker *>(arg);
	if (socket_fd == ARES_SOCKET_BAD) {
		return;
	}
	if (!readable && !writable) {
		tracker.sockets.erase(socket_fd);
		return;
	}
	auto &state = tracker.sockets[socket_fd];
	state.readable = readable != 0;
	state.writable = writable != 0;
}

void OnMxQuery(void *arg, ares_status_t status, size_t timeouts, const ares_dns_record_t *dnsrec) {
	(void)timeouts;
	auto &state = *reinterpret_cast<MxQueryState *>(arg);
	if (!SettleQuery(state)) {
		return;
	}
	state.status = status;
	if (status == ARES_SUCCESS) {
		if (!dnsrec) {
			state.status = ARES_ENODATA;
			state.error = "mx_record_absent";
		} else {
			size_t answer_count = ares_dns_record_rr_cnt(dnsrec, ARES_SECTION_ANSWER);
			for (size_t i = 0; i < answer_count; i++) {
				auto rr = ares_dns_record_rr_get_const(dnsrec, ARES_SECTION_ANSWER, i);
				if (!rr) {
					continue;
				}
				if (ares_dns_rr_get_type(rr) != ARES_REC_TYPE_MX) {
					continue;
				}
				auto preference = ares_dns_rr_get_u16(rr, ARES_RR_MX_PREFERENCE);
				auto exchange = ares_dns_rr_get_str(rr, ARES_RR_MX_EXCHANGE);
				if (exchange) {
					state.records.push_back(MxRecord {preference, exchange});
				}
			}
		}
	} else {
		state.error = ares_strerror(static_cast<int>(status));
	}
}

void OnAddrInfo(void *arg, int status, int timeouts, struct ares_addrinfo *result) {
	(void)timeouts;
	auto &state = *reinterpret_cast<AddrInfoState *>(arg);
	if (!SettleQuery(state)) {
		if (result) {
			ares_freeaddrinfo(result);
		}
		return;
	}
	state.status = status;
	if (status == ARES_SUCCESS && result) {
		for (auto node = result->nodes; node; node = node->ai_next) {
			char buffer[INET6_ADDRSTRLEN] = {0};
			if (node->ai_family == AF_INET) {
				auto *addr_in = reinterpret_cast<struct sockaddr_in *>(node->ai_addr);
				if (addr_in && inet_ntop(AF_INET, &addr_in->sin_addr, buffer, sizeof(buffer))) {
					state.addresses.emplace_back(buffer);
				}
			} else if (node->ai_family == AF_INET6) {
				auto *addr_in6 = reinterpret_cast<struct sockaddr_in6 *>(node->ai_addr);
				if (addr_in6 && inet_ntop(AF_INET6, &addr_in6->sin6_addr, buffer, sizeof(buffer))) {
					state.addresses.emplace_back(buffer);
				}
			}
		}
	} else if (status != ARES_SUCCESS) {
		state.error = ares_strerror(status);
	}
	if (result) {
		ares_freeaddrinfo(result);
	}
}

bool RunEventLoop(ares_channel_t *channel, SocketTracker &tracker, const size_t &pending, std::string &error_reason,
                  uint32_t timeout_ms, const std::function<bool()> &is_interrupted) {
	if (timeout_ms == 0) {
		timeout_ms = DnsOptions::MIN_TIMEOUT_MS;
	}
	auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
	while (pending > 0) {
		if (is_interrupted && is_interrupted()) {
			throw InterruptException();
		}
		auto now = Clock::now();
		if (now >= deadline) {
			error_reason = "dns_timeout";
			return false;
		}
		auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
		if (remaining.count() <= 0) {
			remaining = std::chrono::milliseconds(DnsOptions::MIN_TIMEOUT_MS);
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
			wait_ms = DnsOptions::MIN_TIMEOUT_MS;
		}
		if (wait_ms > INTERRUPT_POLL_MS) {
			wait_ms = INTERRUPT_POLL_MS;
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
			error_reason = "dns_poll_failed_" + std::to_string(wsa_error);
#else
			if (errno == EINTR) {
				continue;
			}
			error_reason = "dns_poll_failed_" + std::to_string(errno);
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
			error_reason = MapAresStatus(process_status);
			return false;
		}
	}
	return true;
}

bool EnsureLibraryInitializedInternal(std::string &error_reason) {
	static std::once_flag init_flag;
	static int init_status = std::numeric_limits<int>::min();
	static std::string init_error;

	std::call_once(init_flag, [&]() {
#ifdef _WIN32
		WSADATA data;
		int wsa = WSAStartup(MAKEWORD(2, 2), &data);
		if (wsa != 0) {
			init_status = -wsa;
			init_error = "winsock_startup_failed_" + std::to_string(wsa);
			return;
		}
#endif
		int rc = ares_library_init(ARES_LIB_INIT_ALL);
		if (rc != ARES_SUCCESS) {
			init_status = rc;
			init_error = ares_strerror(rc);
			return;
		}
		init_status = ARES_SUCCESS;
	});

	if (init_status != ARES_SUCCESS) {
		if (!init_error.empty()) {
			error_reason = init_error;
		} else {
			error_reason = "dns_init_failed";
		}
		return false;
	}
	return true;
}

//! Thread-safe, process-wide cache of DNS results keyed by lower-cased domain.
//! Definitive entries expire after DNS_CACHE_TTL_SECONDS, transient failures after
//! DNS_TRANSIENT_CACHE_TTL_SECONDS; the map is bounded to DNS_CACHE_MAX_ENTRIES
//! (expired entries are purged first, then the oldest live entry is evicted in
//! FIFO order so a freshly cached transient timeout is not evicted on the next
//! insert when the cache is full of definitive entries).
//!
//! Each kind has a fixed lifetime, so the order in which its entries were stored
//! is both expiry order and insertion order: one queue per kind makes every
//! operation O(1) (the purge amortized), however full the cache is.
class DnsResultCache {
public:
	static DnsResultCache &Get() {
		static DnsResultCache cache;
		return cache;
	}

	//! `current_timeout_ms` is the time budget of the lookup that runs on a miss: a
	//! transient failure cached with a smaller budget is a miss, so raising the
	//! timeout takes effect at once.
	bool Lookup(const std::string &key, DnsResult &result, uint32_t current_timeout_ms) {
		std::lock_guard<std::mutex> guard(mutex);
		auto it = entries.find(key);
		if (it == entries.end()) {
			return false;
		}
		if (Clock::now() >= it->second.expires_at) {
			EraseLocked(it);
			return false;
		}
		if (it->second.is_transient && it->second.cached_timeout_ms < current_timeout_ms) {
			return false;
		}
		result = it->second.result;
		return true;
	}

	void Store(const std::string &key, const DnsResult &result, uint32_t ttl_seconds, bool is_transient,
	           uint32_t timeout_ms) {
		std::lock_guard<std::mutex> guard(mutex);
		auto now = Clock::now();
		auto existing = entries.find(key);
		if (existing == entries.end()) {
			if (entries.size() >= DNS_CACHE_MAX_ENTRIES) {
				EvictLocked(now);
			}
		} else if (is_transient && !existing->second.is_transient && now < existing->second.expires_at) {
			// Another thread got a definitive answer meanwhile; a timeout does not replace it
			return;
		} else {
			EraseLocked(existing);
		}
		Entry entry;
		entry.result = result;
		entry.expires_at = now + std::chrono::seconds(ttl_seconds);
		entry.is_transient = is_transient;
		entry.cached_timeout_ms = timeout_ms;
		entry.insert_seq = ++next_insert_seq;
		auto &order = OrderFor(is_transient);
		entry.position = order.insert(order.end(), key);
		entries.emplace(key, std::move(entry));
	}

private:
	//! Keys in the order they were stored, i.e. the next one to expire first
	using ExpiryOrder = std::list<std::string>;

	struct Entry {
		DnsResult result;
		Clock::time_point expires_at;
		bool is_transient = false;
		//! Time budget the lookup had when it failed (transient entries)
		uint32_t cached_timeout_ms = 0;
		//! Monotonic insertion sequence for cross-tier FIFO eviction
		uint64_t insert_seq = 0;
		//! This entry's place in the queue of its kind
		ExpiryOrder::iterator position;
	};
	using EntryMap = std::unordered_map<std::string, Entry>;

	ExpiryOrder &OrderFor(bool is_transient) {
		return is_transient ? transient_order : definitive_order;
	}

	void EraseLocked(EntryMap::iterator it) {
		OrderFor(it->second.is_transient).erase(it->second.position);
		entries.erase(it);
	}

	//! The entry at the front of a queue; end() when the queue is empty. A key
	//! without its entry (storing it ran out of memory) is dropped on the way.
	EntryMap::iterator FrontLocked(ExpiryOrder &order) {
		while (!order.empty()) {
			auto it = entries.find(order.front());
			if (it != entries.end() && &OrderFor(it->second.is_transient) == &order &&
			    it->second.position == order.begin()) {
				return it;
			}
			order.pop_front();
		}
		return entries.end();
	}

	void EvictLocked(Clock::time_point now) {
		for (auto *order : {&transient_order, &definitive_order}) {
			for (auto it = FrontLocked(*order); it != entries.end() && now >= it->second.expires_at;
			     it = FrontLocked(*order)) {
				EraseLocked(it);
			}
		}
		if (entries.size() < DNS_CACHE_MAX_ENTRIES) {
			return;
		}
		auto transient = FrontLocked(transient_order);
		auto definitive = FrontLocked(definitive_order);
		if (transient == entries.end() && definitive == entries.end()) {
			return;
		}
		const bool evict_transient =
		    definitive == entries.end() ||
		    (transient != entries.end() && transient->second.insert_seq < definitive->second.insert_seq);
		EraseLocked(evict_transient ? transient : definitive);
	}

	std::mutex mutex;
	EntryMap entries;
	ExpiryOrder transient_order;
	ExpiryOrder definitive_order;
	uint64_t next_insert_seq = 0;
};

//! Process-wide register of the lookups that are running, so threads that need the
//! same domain at the same time send one query instead of one each.
class DnsSingleFlight {
public:
	//! One running lookup, shared by the thread that runs it and those that wait.
	//! Guarded by the mutex of the register, except for the constant budget.
	struct Flight {
		explicit Flight(uint32_t budget_ms_p) : budget_ms(budget_ms_p) {
		}
		const uint32_t budget_ms;
		bool done = false;
		bool has_result = false;
		DnsResult result;
	};

	//! The duty to look up a domain. It always ends, at the latest when the claim is
	//! destroyed (also by an exception), so a waiting thread is never left behind;
	//! a claim that ends without a result makes the waiting threads look it up.
	class Claim {
	public:
		Claim(std::string key_p, std::shared_ptr<Flight> flight_p)
		    : key(std::move(key_p)), flight(std::move(flight_p)) {
		}
		Claim(Claim &&other) noexcept : key(std::move(other.key)), flight(std::move(other.flight)) {
		}
		Claim(const Claim &) = delete;
		Claim &operator=(const Claim &) = delete;
		Claim &operator=(Claim &&) = delete;
		~Claim() {
			if (flight) {
				DnsSingleFlight::Get().Finish(key, flight, nullptr);
			}
		}

		//! Ends the lookup and hands `result` to the waiting threads
		void Publish(DnsResult result) {
			DnsSingleFlight::Get().Finish(key, flight, &result);
			flight.reset();
		}

	private:
		friend class DnsSingleFlight;
		std::string key;
		std::shared_ptr<Flight> flight;
	};

	static DnsSingleFlight &Get() {
		static DnsSingleFlight single_flight;
		return single_flight;
	}

	//! Claims the lookup of `key`. When another thread already runs it with at least
	//! our time budget, `joined` is set to that lookup and the claim is empty.
	Claim ClaimOrJoin(const std::string &key, uint32_t budget_ms, std::shared_ptr<Flight> &joined) {
		// Built before the lock is taken: its destructor takes the lock again
		Claim claim(key, std::make_shared<Flight>(budget_ms));
		std::lock_guard<std::mutex> guard(mutex);
		auto &slot = in_flight[key];
		if (slot && slot->budget_ms >= budget_ms) {
			joined = slot;
			claim.flight.reset();
		} else {
			// A lookup with a smaller budget keeps its waiters; new ones wait for ours
			slot = claim.flight;
		}
		return claim;
	}

	//! Waits for a joined lookup. False when it ended without a result.
	bool Wait(Flight &flight, DnsResult &result, const std::function<bool()> &is_interrupted) {
		while (true) {
			if (is_interrupted && is_interrupted()) {
				throw InterruptException();
			}
			std::unique_lock<std::mutex> lock(mutex);
			if (finished.wait_for(lock, std::chrono::milliseconds(INTERRUPT_POLL_MS), [&] { return flight.done; })) {
				if (flight.has_result) {
					result = flight.result;
				}
				return flight.has_result;
			}
		}
	}

private:
	void Finish(const std::string &key, const std::shared_ptr<Flight> &flight, DnsResult *result) noexcept {
		{
			std::lock_guard<std::mutex> guard(mutex);
			if (result) {
				flight->result = std::move(*result);
				flight->has_result = true;
			}
			flight->done = true;
			auto it = in_flight.find(key);
			if (it != in_flight.end() && it->second == flight) {
				in_flight.erase(it);
			}
		}
		finished.notify_all();
	}

	std::mutex mutex;
	std::condition_variable finished;
	std::unordered_map<std::string, std::shared_ptr<Flight>> in_flight;
};

//! Reads the answer for one domain from its two finished queries
DnsResult BuildDnsResult(const std::string &domain, MxQueryState &mx_state, const AddrInfoState &addrinfo_state) {
	DnsResult result;
	if (mx_state.status == ARES_SUCCESS && !mx_state.records.empty()) {
		auto selection = SelectMxHosts(std::move(mx_state.records));
		if (!selection.hosts.empty()) {
			result.success = true;
			result.mx_hosts = std::move(selection.hosts);
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
				return "DNS MX success domain=" + domain + " records=" + std::to_string(result.mx_hosts.size());
			});
			return result;
		}
		if (selection.null_mx) {
			// RFC 7505 Null MX: the domain explicitly refuses mail; do not fall
			// back to direct host resolution.
			result.reason = "dns_null_mx";
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "DNS Null MX (RFC 7505) for domain=" + domain; });
			return result;
		}
	}

	// Without MX records the domain's own addresses receive its mail (RFC 5321,
	// section 5.1). That takes the answer "no MX records": when the MX lookup failed
	// (timeout, SERVFAIL, ...) records may exist, and the failure is reported below.
	const bool no_mx_records =
	    mx_state.status == ARES_ENODATA || (mx_state.status == ARES_SUCCESS && mx_state.records.empty());
	const bool addrinfo_success = addrinfo_state.status == ARES_SUCCESS && !addrinfo_state.addresses.empty();

	if (no_mx_records && addrinfo_success) {
		result.success = true;
		result.mx_hosts = addrinfo_state.addresses;
		EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
			return "DNS addrinfo fallback success domain=" + domain +
			       " count=" + std::to_string(result.mx_hosts.size());
		});
		return result;
	}

	// Capture the most relevant failure reason. A definite "no MX records"
	// answer with an address lookup that did not finish (e.g. timed out) is not
	// a definite failure: report the address lookup's reason instead.
	const bool addrinfo_unfinished =
	    addrinfo_state.status != ARES_SUCCESS && addrinfo_state.status != ARES_EDESTRUCTION &&
	    addrinfo_state.status != ARES_ENOTFOUND && addrinfo_state.status != ARES_ENODATA;
	if (mx_state.status == ARES_ENODATA && addrinfo_unfinished) {
		result.reason = MapAresStatus(addrinfo_state.status);
	} else if (mx_state.status != ARES_SUCCESS) {
		result.reason = MapAresStatus(mx_state.status);
	} else if (addrinfo_state.status != ARES_SUCCESS && addrinfo_state.status != ARES_EDESTRUCTION) {
		result.reason = MapAresStatus(addrinfo_state.status);
	} else if (!mx_state.error.empty()) {
		result.reason = mx_state.error;
	} else if (!addrinfo_state.error.empty()) {
		result.reason = addrinfo_state.error;
	} else {
		result.reason = "dns_no_records";
	}
	EmailTraceLazy(AnofoxLogLevel::Debug,
	               [&] { return "DNS failure domain=" + domain + " reason=" + result.reason; });
	return result;
}

//! One resolver channel, opened on first use and reused for every window of a
//! batch. Single-threaded; lives on the stack of the lookup.
class DnsChannel {
public:
	explicit DnsChannel(const DnsOptions &options_p) : options(options_p) {
	}
	DnsChannel(const DnsChannel &) = delete;
	DnsChannel &operator=(const DnsChannel &) = delete;

	//! Looks up at most DNS_BATCH_MAX_INFLIGHT domains at the same time, bypassing
	//! the cache. Element i of the result belongs to element i of `domains`.
	std::vector<DnsResult> ResolveUncached(const std::vector<std::string> &domains,
	                                       const std::function<bool()> &is_interrupted) {
		std::vector<DnsResult> results(domains.size());
		std::string open_error;
		if (!EnsureOpen(open_error)) {
			for (auto &result : results) {
				result.reason = open_error;
			}
			return results;
		}

		// The callbacks keep pointers into the window: it is complete before the
		// first query is sent and stays alive as long as the channel does
		windows.push_back(std::make_unique<Window>(domains.size()));
		auto &window = *windows.back();
		for (size_t i = 0; i < domains.size(); i++) {
			StartQueries(domains[i], window.queries[i], window.progress);
		}

		std::string loop_error;
		if (!RunEventLoop(channel.Get(), tracker, window.progress.pending, loop_error, WindowTimeoutMs(),
		                  is_interrupted)) {
			// The deadline passed (or polling failed): stop what is still running
			// before the states are read. Finished domains keep their answer.
			window.progress.closed = true;
			ares_cancel(channel.Get());
			EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
				return "DNS window ended early reason=" + loop_error +
				       " unfinished queries=" + std::to_string(window.progress.pending);
			});
		}

		for (size_t i = 0; i < domains.size(); i++) {
			auto &query = window.queries[i];
			if (query.mx.settled && query.addrinfo.settled) {
				results[i] = BuildDnsResult(domains[i], query.mx, query.addrinfo);
			} else {
				results[i].reason = loop_error.empty() ? "dns_loop_failure" : loop_error;
				EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
					return "DNS failure domain=" + domains[i] + " reason=" + results[i].reason;
				});
			}
		}
		return results;
	}

private:
	//! The MX and the address (A/AAAA) query of one domain
	struct DomainQueryState {
		MxQueryState mx;
		AddrInfoState addrinfo;
	};
	struct Window {
		explicit Window(size_t domain_count) : queries(domain_count) {
		}
		WindowProgress progress;
		std::vector<DomainQueryState> queries;
	};
	struct AresChannelDestroyer {
		void operator()(ares_channel_t *raw_channel) const {
			ares_destroy(raw_channel);
		}
	};

	bool EnsureOpen(std::string &error_reason) {
		if (channel.IsValid()) {
			return true;
		}
		std::string init_error;
		if (!EnsureAresInitialized(init_error)) {
			error_reason = init_error.empty() ? "dns_init_failed" : init_error;
			EmailTrace(AnofoxLogLevel::Warn, "DNS init failure reason=" + error_reason);
			return false;
		}
		ares_options resolver_options;
		std::memset(&resolver_options, 0, sizeof(resolver_options));
		resolver_options.timeout = static_cast<int>(options.timeout_ms);
		resolver_options.tries = static_cast<int>(options.tries);
		resolver_options.sock_state_cb = OnSocketState;
		resolver_options.sock_state_cb_data = &tracker;

		ares_channel_t *raw_channel = nullptr;
		const int init_rc = ares_init_options(&raw_channel, &resolver_options,
		                                      ARES_OPT_TIMEOUTMS | ARES_OPT_TRIES | ARES_OPT_SOCK_STATE_CB);
		if (init_rc != ARES_SUCCESS) {
			error_reason = MapAresStatus(init_rc);
			EmailTrace(AnofoxLogLevel::Warn, "DNS channel init failure reason=" + error_reason);
			return false;
		}
		channel.Reset(raw_channel);
		return true;
	}

	//! c-ares may run a callback before the call that starts the query returns, so
	//! each query is counted before it is started
	void StartQueries(const std::string &domain, DomainQueryState &query, WindowProgress &progress) {
		EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
			return "DNS Resolve begin domain=" + domain + " timeout_ms=" + std::to_string(options.timeout_ms) +
			       " tries=" + std::to_string(options.tries);
		});
		query.mx.progress = &progress;
		query.addrinfo.progress = &progress;

		progress.pending++;
		const auto mx_rc = ares_query_dnsrec(channel.Get(), domain.c_str(), ARES_CLASS_IN, ARES_REC_TYPE_MX,
		                                     OnMxQuery, &query.mx, nullptr);
		if (mx_rc != ARES_SUCCESS && SettleQuery(query.mx)) {
			// The query could not be started and its callback did not run
			query.mx.status = mx_rc;
			query.mx.error = ares_strerror(static_cast<int>(mx_rc));
		}

		ares_addrinfo_hints hints;
		std::memset(&hints, 0, sizeof(hints));
		hints.ai_family = AF_UNSPEC;
		hints.ai_socktype = SOCK_STREAM;
		progress.pending++;
		ares_getaddrinfo(channel.Get(), domain.c_str(), nullptr, &hints, OnAddrInfo, &query.addrinfo);
	}

	//! The queries of a window run side by side, so it gets the time of one lookup
	uint32_t WindowTimeoutMs() const {
		return std::min(options.timeout_ms * options.tries, DnsOptions::MAX_TIMEOUT_MS);
	}

	const DnsOptions options;
	SocketTracker tracker;
	std::vector<std::unique_ptr<Window>> windows;
	//! Declared last, so it is destroyed first (issue #60): that can still run
	//! callbacks, which use the windows and the tracker
	UniqueHandle<ares_channel_t *, AresChannelDestroyer, nullptr> channel;
};

bool IsIpLiteral(const std::string &host) {
	in_addr ipv4;
	in6_addr ipv6;
	return inet_pton(AF_INET, host.c_str(), &ipv4) == 1 || inet_pton(AF_INET6, host.c_str(), &ipv6) == 1;
}

//! An IP address literal outside the public ranges; false for host names
bool IsNonPublicIpLiteral(const std::string &host) {
	in_addr ipv4;
	if (inet_pton(AF_INET, host.c_str(), &ipv4) == 1) {
		return !IsPublicIPv4(ntohl(ipv4.s_addr));
	}
	in6_addr ipv6;
	if (inet_pton(AF_INET6, host.c_str(), &ipv6) == 1) {
		uint8_t bytes[16];
		std::memcpy(bytes, &ipv6, sizeof(bytes));
		return !IsPublicIPv6(bytes);
	}
	return false;
}

//! Applies anofox_tab_email_allow_private_ips = false to a result. Runs after the
//! cache, which keeps the unfiltered answer, so changing the option takes effect
//! without waiting for entries to expire.
void RemoveNonPublicHosts(DnsResult &result) {
	if (!result.success || result.mx_hosts.empty()) {
		return;
	}
	auto &hosts = result.mx_hosts;
	hosts.erase(std::remove_if(hosts.begin(), hosts.end(), IsNonPublicIpLiteral), hosts.end());
	if (hosts.empty()) {
		result.success = false;
		result.reason = "dns_private_address_blocked";
		EmailTraceLazy(AnofoxLogLevel::Debug, [] { return "DNS result blocked: only non-public addresses"; });
	}
}

} // namespace

bool IsPublicIPv4(uint32_t ip_host_order) {
	struct Range {
		uint32_t network;
		uint32_t prefix_length;
	};
	static constexpr Range NON_PUBLIC[] = {
	    {0x00000000u, 8},  // 0.0.0.0/8 this network
	    {0x0A000000u, 8},  // 10.0.0.0/8 private
	    {0x64400000u, 10}, // 100.64.0.0/10 carrier-grade NAT
	    {0x7F000000u, 8},  // 127.0.0.0/8 loopback
	    {0xA9FE0000u, 16}, // 169.254.0.0/16 link-local, cloud metadata
	    {0xAC100000u, 12}, // 172.16.0.0/12 private
	    {0xC0000000u, 24}, // 192.0.0.0/24 IETF protocol assignments
	    {0xC0000200u, 24}, // 192.0.2.0/24 documentation
	    {0xC0A80000u, 16}, // 192.168.0.0/16 private
	    {0xC6120000u, 15}, // 198.18.0.0/15 benchmarking
	    {0xC6336400u, 24}, // 198.51.100.0/24 documentation
	    {0xCB007100u, 24}, // 203.0.113.0/24 documentation
	    {0xE0000000u, 4},  // 224.0.0.0/4 multicast
	    {0xF0000000u, 4},  // 240.0.0.0/4 reserved, broadcast
	};
	for (const auto &range : NON_PUBLIC) {
		const uint32_t mask = 0xFFFFFFFFu << (32 - range.prefix_length);
		if ((ip_host_order & mask) == range.network) {
			return false;
		}
	}
	return true;
}

bool IsPublicIPv6(const uint8_t (&bytes)[16]) {
	auto has_prefix = [&bytes](std::initializer_list<uint8_t> prefix) {
		return std::equal(prefix.begin(), prefix.end(), bytes);
	};
	const uint32_t embedded_ipv4 = (static_cast<uint32_t>(bytes[12]) << 24) | (static_cast<uint32_t>(bytes[13]) << 16) |
	                               (static_cast<uint32_t>(bytes[14]) << 8) | static_cast<uint32_t>(bytes[15]);
	// ::ffff:0:0/96 (IPv4-mapped) and 64:ff9b::/96 (NAT64) reach the embedded address
	if (has_prefix({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF}) ||
	    has_prefix({0x00, 0x64, 0xFF, 0x9B, 0, 0, 0, 0, 0, 0, 0, 0})) {
		return IsPublicIPv4(embedded_ipv4);
	}
	const bool non_public = has_prefix({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}) || // ::/96, with :: and ::1
	                        has_prefix({0x00, 0x64, 0xFF, 0x9B, 0x00, 0x01}) || // 64:ff9b:1::/48 local-use NAT64
	                        has_prefix({0x01, 0, 0, 0, 0, 0, 0, 0}) ||          // 100::/64 discard
	                        has_prefix({0x20, 0x01, 0x0D, 0xB8}) ||             // 2001:db8::/32 documentation
	                        (bytes[0] & 0xFE) == 0xFC ||                        // fc00::/7 unique local
	                        (bytes[0] == 0xFE && (bytes[1] & 0x80) == 0x80) ||  // fe80::/10 and fec0::/10
	                        bytes[0] == 0xFF;                                   // ff00::/8 multicast
	return !non_public;
}

bool IsCacheableDnsResult(const DnsResult &result) {
	if (result.success) {
		return true;
	}
	return result.reason == "dns_domain_not_found" || result.reason == "dns_no_records" ||
	       result.reason == "dns_null_mx";
}

bool IsShortTtlTransientDnsResult(const DnsResult &result) {
	return !result.success && (result.reason == "dns_timeout" || result.reason == "dns_loop_failure" ||
	                           result.reason == "dns_pending_incomplete" ||
	                           result.reason == "dns_server_unreachable");
}

MxSelection SelectMxHosts(std::vector<MxRecord> records) {
	MxSelection selection;
	std::sort(records.begin(), records.end(), [](const MxRecord &lhs, const MxRecord &rhs) {
		if (lhs.preference == rhs.preference) {
			return lhs.exchange < rhs.exchange;
		}
		return lhs.preference < rhs.preference;
	});
	for (auto &record : records) {
		if (record.exchange.empty() || record.exchange == ".") {
			// RFC 7505 Null MX: the domain explicitly does not accept mail.
			selection.null_mx = true;
			continue;
		}
		selection.hosts.emplace_back(std::move(record.exchange));
	}
	return selection;
}

std::string DnsStatusToReason(int status) {
	return MapAresStatus(status);
}

bool EnsureAresInitialized(std::string &error_reason) {
	return EnsureLibraryInitializedInternal(error_reason);
}

DnsResolver::DnsResolver(const DnsOptions &options_p) : options(options_p) {
	if (options.timeout_ms == 0) {
		options.timeout_ms = DEFAULT_TIMEOUT_MS;
	}
	if (options.timeout_ms < DnsOptions::MIN_TIMEOUT_MS) {
		options.timeout_ms = DnsOptions::MIN_TIMEOUT_MS;
	}
	if (options.timeout_ms > DnsOptions::MAX_TIMEOUT_MS) {
		options.timeout_ms = DnsOptions::MAX_TIMEOUT_MS;
	}
	if (options.tries == 0) {
		options.tries = DEFAULT_TRIES;
	}
	options.tries = std::min(std::max(options.tries, DnsOptions::MIN_TRIES), DnsOptions::MAX_TRIES);
	options.timeout_ms = std::min(std::max(options.timeout_ms, DnsOptions::MIN_TIMEOUT_MS), DnsOptions::MAX_TIMEOUT_MS);
}

bool IsReservedMailDomain(const std::string &domain) {
	auto lower = StringUtil::Lower(domain);
	for (const char *name : {"localhost", "example", "invalid", "test", "local"}) {
		if (lower == name || StringUtil::EndsWith(lower, std::string(".") + name)) {
			return true;
		}
	}
	return false;
}

namespace {

//! Answers the domains that are never looked up. False for all others.
bool AnswerWithoutLookup(const std::string &domain, DnsResult &result) {
	if (domain.empty()) {
		result.reason = "dns_empty_domain";
		EmailTraceLazy(AnofoxLogLevel::Debug, [] { return "DNS early exit: empty domain"; });
		return true;
	}
	if (IsReservedMailDomain(domain)) {
		// Same rule as the SMTP stage (smtp_dns_reserved_domain): no lookup,
		// so 'user@localhost' is not reported valid with loopback addresses.
		result.reason = "dns_reserved_domain";
		EmailTraceLazy(AnofoxLogLevel::Debug, [&] { return "DNS early exit: reserved domain=" + domain; });
		return true;
	}
	auto key = StringUtil::Lower(domain);
	if (IsIpLiteral(key)) {
		// An address (possible with a custom regex pattern) is its own mail host:
		// there is no name to look up
		result.success = true;
		result.mx_hosts.push_back(std::move(key));
		return true;
	}
	return false;
}

void StoreInCache(const std::string &key, const DnsResult &result, uint32_t budget_ms) {
	auto &cache = DnsResultCache::Get();
	if (IsCacheableDnsResult(result)) {
		cache.Store(key, result, DNS_CACHE_TTL_SECONDS, false, budget_ms);
	} else if (IsShortTtlTransientDnsResult(result)) {
		cache.Store(key, result, DNS_TRANSIENT_CACHE_TTL_SECONDS, true, budget_ms);
	}
}

} // namespace

DnsResult DnsResolver::Resolve(const std::string &domain, const std::function<bool()> &is_interrupted) {
	return std::move(ResolveBatch(std::vector<std::string> {domain}, is_interrupted).front());
}

std::vector<DnsResult> DnsResolver::ResolveBatch(const std::vector<std::string> &unique_domains,
                                                 const std::function<bool()> &is_interrupted) {
	std::vector<DnsResult> results(unique_domains.size());
	std::vector<std::string> keys(unique_domains.size());
	//! Positions of the domains that still need an answer
	std::vector<size_t> open;
	for (size_t i = 0; i < unique_domains.size(); i++) {
		if (!AnswerWithoutLookup(unique_domains[i], results[i])) {
			keys[i] = StringUtil::Lower(unique_domains[i]);
			open.push_back(i);
		}
	}

	auto &cache = DnsResultCache::Get();
	auto &single_flight = DnsSingleFlight::Get();
	const uint32_t budget_ms = options.timeout_ms * options.tries;
	DnsChannel channel(options);

	struct JoinedLookup {
		size_t index;
		std::shared_ptr<DnsSingleFlight::Flight> flight;
	};
	while (!open.empty()) {
		std::vector<JoinedLookup> joined;
		// Our own lookups run first, one window after the other. Only then do we wait
		// for other threads: nobody waits while others may be waiting for them, so
		// two batches with the same domains cannot block each other.
		for (size_t next = 0; next < open.size();) {
			if (is_interrupted && is_interrupted()) {
				throw InterruptException();
			}
			std::vector<size_t> window;
			std::vector<std::string> window_keys;
			std::vector<DnsSingleFlight::Claim> claims;
			for (; next < open.size() && window.size() < DNS_BATCH_MAX_INFLIGHT; next++) {
				const auto index = open[next];
				const auto &key = keys[index];
				if (cache.Lookup(key, results[index], budget_ms)) {
					EmailTraceLazy(AnofoxLogLevel::Trace, [&] { return "DNS cache hit domain=" + key; });
					continue;
				}
				std::shared_ptr<DnsSingleFlight::Flight> flight;
				auto claim = single_flight.ClaimOrJoin(key, budget_ms, flight);
				if (flight) {
					EmailTraceLazy(AnofoxLogLevel::Trace, [&] { return "DNS lookup joined domain=" + key; });
					joined.push_back({index, std::move(flight)});
					continue;
				}
				// Another thread may have finished between the cache miss and our claim
				if (cache.Lookup(key, results[index], budget_ms)) {
					claim.Publish(results[index]);
					continue;
				}
				window.push_back(index);
				window_keys.push_back(key);
				claims.push_back(std::move(claim));
			}
			if (window.empty()) {
				continue;
			}
			auto window_results = channel.ResolveUncached(window_keys, is_interrupted);
			for (size_t i = 0; i < window.size(); i++) {
				// The cache and the waiting threads get the answer before private
				// addresses are removed: that depends on each caller's options
				StoreInCache(window_keys[i], window_results[i], budget_ms);
				claims[i].Publish(window_results[i]);
				results[window[i]] = std::move(window_results[i]);
			}
		}

		// A joined lookup that was given up (its query was interrupted) is ours now
		open.clear();
		for (auto &lookup : joined) {
			if (!single_flight.Wait(*lookup.flight, results[lookup.index], is_interrupted)) {
				open.push_back(lookup.index);
			}
		}
	}

	if (!options.allow_private_ips) {
		for (auto &result : results) {
			RemoveNonPublicHosts(result);
		}
	}
	return results;
}

std::vector<DnsResult> DnsResolver::ResolveBatch(const std::vector<std::string> &unique_domains, ClientContext *ctx) {
	return ResolveBatch(unique_domains, [ctx]() { return ctx && ctx->IsInterrupted(); });
}

} // namespace email
} // namespace anofox
} // namespace duckdb
