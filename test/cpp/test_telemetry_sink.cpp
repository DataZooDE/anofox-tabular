//===----------------------------------------------------------------------===//
// Telemetry opt-out tests against a local HTTP sink (CI P1-2, CI P2-7).
//
// Telemetry is pointed at a server on 127.0.0.1 and uses its real HTTP
// transport, so "sends nothing" means that no connection arrives there.
//
// The enabled flag and the sticky opt-out are shared by the whole process, and
// every load that finds telemetry off sets the sticky opt-out. Each check
// therefore clears it first (ClearStickyOptOut); otherwise an earlier opt-out
// would hide a broken one.
//===----------------------------------------------------------------------===//

#include "catch.hpp"

#include "telemetry.hpp"

#if !defined(POSTHOG_TELEMETRY_DISABLED)

#include "anofox_raii.hpp"
#include "anofox_tabular_extension.hpp"

#include "duckdb.hpp"
#include "duckdb/main/connection.hpp"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
// Windows macros that conflict with std::min/std::max
#undef min
#undef max
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

using duckdb::AnofoxTabularExtension;
using duckdb::Connection;
using duckdb::DBConfig;
using duckdb::DuckDB;
using duckdb::PostHogTelemetry;
using std::chrono::milliseconds;

constexpr const char *DISABLE_ENV = "DATAZOO_DISABLE_TELEMETRY";

//===--------------------------------------------------------------------===//
// Loopback HTTP sink
//===--------------------------------------------------------------------===//

#ifdef _WIN32
using socket_handle = SOCKET;
constexpr socket_handle INVALID_SOCKET_HANDLE = INVALID_SOCKET;
#else
using socket_handle = int;
constexpr socket_handle INVALID_SOCKET_HANDLE = -1;
#endif

struct SocketCloser {
	void operator()(socket_handle handle) const {
#ifdef _WIN32
		::closesocket(handle);
#else
		::close(handle);
#endif
	}
};
using UniqueSocket = duckdb::anofox::UniqueHandle<socket_handle, SocketCloser, INVALID_SOCKET_HANDLE>;

//! WSAStartup/WSACleanup on Windows, nothing elsewhere
class SocketLibrary {
public:
	SocketLibrary() {
#ifdef _WIN32
		WSADATA data;
		if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
			throw std::runtime_error("telemetry sink: WSAStartup failed");
		}
#endif
	}
	~SocketLibrary() {
#ifdef _WIN32
		WSACleanup();
#endif
	}
	SocketLibrary(const SocketLibrary &) = delete;
	SocketLibrary &operator=(const SocketLibrary &) = delete;
};

bool SetNonBlocking(socket_handle handle) {
#ifdef _WIN32
	u_long enabled = 1;
	return ::ioctlsocket(handle, FIONBIO, &enabled) == 0;
#else
	const int flags = ::fcntl(handle, F_GETFL, 0);
	return flags >= 0 && ::fcntl(handle, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

bool WaitReadable(socket_handle handle, int timeout_ms) {
#ifdef _WIN32
	WSAPOLLFD entry {};
	entry.fd = handle;
	entry.events = POLLRDNORM;
	return ::WSAPoll(&entry, 1, timeout_ms) > 0;
#else
	struct pollfd entry {};
	entry.fd = handle;
	entry.events = POLLIN;
	return ::poll(&entry, 1, timeout_ms) > 0;
#endif
}

//! HTTP server on an ephemeral 127.0.0.1 port. Answers every request with 200 and
//! counts the connections: the telemetry client opens one per POST.
class LoopbackHttpSink {
public:
	LoopbackHttpSink() : listener(::socket(AF_INET, SOCK_STREAM, 0)) {
		if (!listener) {
			throw std::runtime_error("telemetry sink: socket() failed");
		}
		sockaddr_in address {};
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		address.sin_port = 0;
		socklen_t length = sizeof(address);
		if (::bind(listener.Get(), reinterpret_cast<sockaddr *>(&address), length) != 0 ||
		    ::listen(listener.Get(), 16) != 0 ||
		    ::getsockname(listener.Get(), reinterpret_cast<sockaddr *>(&address), &length) != 0 ||
		    !SetNonBlocking(listener.Get())) {
			throw std::runtime_error("telemetry sink: cannot listen on 127.0.0.1");
		}
		port = ntohs(address.sin_port);
		worker = std::thread([this] { Serve(); });
	}

	~LoopbackHttpSink() {
		stop_requested.store(true);
		worker.join();
	}

	LoopbackHttpSink(const LoopbackHttpSink &) = delete;
	LoopbackHttpSink &operator=(const LoopbackHttpSink &) = delete;

	std::string Url() const {
		return "http://127.0.0.1:" + std::to_string(port);
	}

	int RequestCount() const {
		return request_count.load();
	}

	void ResetRequestCount() {
		request_count.store(0);
	}

	//! Waits until a request arrives, at most `timeout`; returns the request count.
	int WaitForRequest(milliseconds timeout) const {
		const auto deadline = std::chrono::steady_clock::now() + timeout;
		while (RequestCount() == 0 && std::chrono::steady_clock::now() < deadline) {
			std::this_thread::sleep_for(milliseconds(5));
		}
		return RequestCount();
	}

private:
	//! Longest single wait, so the destructor returns promptly
	static constexpr int POLL_INTERVAL_MS = 20;

	void Serve() {
		while (!stop_requested.load()) {
			if (!WaitReadable(listener.Get(), POLL_INTERVAL_MS)) {
				continue;
			}
			UniqueSocket client(::accept(listener.Get(), nullptr, nullptr));
			if (!client) {
				continue;
			}
			request_count.fetch_add(1);
			ReadRequest(client.Get());
			SendResponse(client.Get());
		}
	}

	//! Reads the whole request: closing a socket with unread data resets the
	//! connection, and the client could lose the response.
	void ReadRequest(socket_handle client) const {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		std::string request;
		char buffer[4096];
		while (!IsComplete(request) && !stop_requested.load() && std::chrono::steady_clock::now() < deadline) {
			if (!WaitReadable(client, POLL_INTERVAL_MS)) {
				continue;
			}
			const auto received = ::recv(client, buffer, sizeof(buffer), 0);
			if (received <= 0) {
				return;
			}
			request.append(buffer, static_cast<size_t>(received));
		}
	}

	static bool IsComplete(const std::string &request) {
		const auto header_end = request.find("\r\n\r\n");
		if (header_end == std::string::npos) {
			return false;
		}
		auto header = request.substr(0, header_end);
		for (auto &c : header) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		const std::string field = "\r\ncontent-length:";
		const auto position = header.find(field);
		const size_t body_size =
		    position == std::string::npos
		        ? 0
		        : static_cast<size_t>(std::strtoull(header.c_str() + position + field.size(), nullptr, 10));
		return request.size() >= header_end + 4 + body_size;
	}

	static void SendResponse(socket_handle client) {
		static const std::string response = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}";
		int flags = 0;
#ifdef MSG_NOSIGNAL
		flags = MSG_NOSIGNAL;
#endif
#ifdef SO_NOSIGPIPE
		const int enabled = 1;
		::setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
#endif
		// Best effort: the request is already counted
		(void)::send(client, response.data(), static_cast<int>(response.size()), flags);
	}

	SocketLibrary library; // before the listener: sockets need it, and it goes last
	UniqueSocket listener;
	int port = 0;
	std::atomic<bool> stop_requested {false};
	std::atomic<int> request_count {0};
	std::thread worker;
};

//===--------------------------------------------------------------------===//
// Telemetry state
//===--------------------------------------------------------------------===//

//! Sets the environment variable, or removes it for nullopt
void SetDisableEnv(const std::optional<std::string> &value) {
#ifdef _WIN32
	_putenv_s(DISABLE_ENV, value ? value->c_str() : ""); // an empty value removes the variable
#else
	if (value) {
		::setenv(DISABLE_ENV, value->c_str(), 1);
	} else {
		::unsetenv(DISABLE_ENV);
	}
#endif
}

//! A database with the extension loaded. DuckDB v1.5.6 loads linked extensions when the
//! database opens, 2.0 does not; LoadStaticExtension does nothing if it is loaded already.
class TabularDatabase {
public:
	explicit TabularDatabase(DBConfig *config = nullptr) : db(nullptr, config) {
		db.LoadStaticExtension<AnofoxTabularExtension>();
		connection = duckdb::make_uniq<Connection>(db);
	}

	void SetTelemetryEnabled(bool enabled) {
		auto result =
		    connection->Query(std::string("SET anofox_telemetry_enabled = ") + (enabled ? "true" : "false"));
		if (result->HasError()) {
			throw std::runtime_error(result->GetError());
		}
	}

	//! current_setting('anofox_telemetry_enabled')
	bool TelemetrySetting() {
		auto result = connection->Query("SELECT current_setting('anofox_telemetry_enabled')::BOOLEAN");
		if (result->HasError()) {
			throw std::runtime_error(result->GetError());
		}
		return result->Fetch()->GetValue(0, 0).GetValue<bool>();
	}

private:
	DuckDB db;
	duckdb::unique_ptr<Connection> connection;
};

//! Points telemetry at `host` over the real HTTP transport, without the environment
//! opt-out. On exit it restores host and environment and leaves telemetry off with the
//! sticky opt-out set, so no later test of the process sends events.
class TelemetryStateGuard {
public:
	explicit TelemetryStateGuard(const std::string &host) : saved_host(PostHogTelemetry::Instance().GetHost()) {
		if (const char *value = std::getenv(DISABLE_ENV)) {
			saved_env = value;
		}
		SilenceAndUseDefaults();
		// The events go to the loopback sink; opt in: the library is silent in CI otherwise
#ifdef _WIN32
		_putenv_s("DATAZOO_TELEMETRY_IN_CI", "1");
#else
		::setenv("DATAZOO_TELEMETRY_IN_CI", "1", 1);
#endif
		PostHogTelemetry::ResetDetectionCacheForTesting();
		PostHogTelemetry::Instance().SetHost(host);
		SetDisableEnv(std::nullopt);
	}

	~TelemetryStateGuard() {
		SilenceAndUseDefaults();
		try {
			// A load that finds telemetry off by the environment sets the sticky opt-out
			SetDisableEnv("1");
			TabularDatabase opted_out;
		} catch (...) {
			// Must not throw during unwinding; the singleton is already off
		}
		PostHogTelemetry::Instance().SetHost(saved_host);
		SetDisableEnv(saved_env);
	}

	TelemetryStateGuard(const TelemetryStateGuard &) = delete;
	TelemetryStateGuard &operator=(const TelemetryStateGuard &) = delete;

private:
	//! Turns telemetry off, drops buffered events, and resets the two test hooks that have
	//! no getter to their defaults (real transport, automatic flush).
	static void SilenceAndUseDefaults() {
		auto &telemetry = PostHogTelemetry::Instance();
		telemetry.SetEnabled(false);
		telemetry.Flush();
		telemetry.SetTransportForTesting({});
		telemetry.SetAutoFlushEnabledForTesting(true);
	}

	std::string saved_host;
	std::optional<std::string> saved_env;
};

//! Forgets an opt-out made earlier in the process and leaves the singleton off, without
//! sending anything. Only the extension sets the flag, so this goes through SQL.
void ClearStickyOptOut() {
	SetDisableEnv("1"); // no load event from this database
	{
		TabularDatabase database;
		database.SetTelemetryEnabled(true);
		PostHogTelemetry::Instance().SetEnabled(false);
	}
	SetDisableEnv(std::nullopt);
}

//! Tries to send one event; returns how many requests reached the sink
int RequestsAfterCapture(LoopbackHttpSink &sink, milliseconds timeout) {
	auto &telemetry = PostHogTelemetry::Instance();
	telemetry.Capture("test_event");
	telemetry.Flush();
	return sink.WaitForRequest(timeout);
}

//! How long to look for a request that must not come. Loading and Flush() finish first,
//! so this only covers a request the background thread already started.
constexpr milliseconds SILENCE {300};
constexpr milliseconds ARRIVAL {5000};

} // namespace

TEST_CASE("test/cpp/telemetry multi-db sticky opt-out and zero loopback requests",
          "[telemetry][anofox_tabular]") {
	LoopbackHttpSink sink;
	TelemetryStateGuard guard(sink.Url());
	auto &telemetry = PostHogTelemetry::Instance();
	ClearStickyOptOut();
	REQUIRE(sink.RequestCount() == 0);

	// Without an opt-out a load turns telemetry on and sends the load event: whatever
	// keeps the second database silent below is the opt-out of the first
	TabularDatabase first;
	REQUIRE(first.TelemetrySetting());
	REQUIRE(telemetry.IsEnabled());
	telemetry.Flush();
	REQUIRE(sink.WaitForRequest(ARRIVAL) > 0);

	first.SetTelemetryEnabled(false);
	REQUIRE_FALSE(first.TelemetrySetting());
	REQUIRE_FALSE(telemetry.IsEnabled());
	sink.ResetRequestCount();

	TabularDatabase second;
	REQUIRE_FALSE(telemetry.IsEnabled());
	REQUIRE_FALSE(second.TelemetrySetting());
	REQUIRE(RequestsAfterCapture(sink, SILENCE) == 0);
}

TEST_CASE("test/cpp/telemetry env opt-out and external access off send zero loopback requests",
          "[telemetry][anofox_tabular]") {
	LoopbackHttpSink sink;
	TelemetryStateGuard guard(sink.Url());
	auto &telemetry = PostHogTelemetry::Instance();

	// The transport itself only knows lower-case values, so TRUE must be handled at load
	for (const std::string value : {"1", "TRUE"}) {
		CAPTURE(value);
		ClearStickyOptOut();
		SetDisableEnv(value);
		TabularDatabase database;
		REQUIRE_FALSE(database.TelemetrySetting());
		REQUIRE_FALSE(telemetry.IsEnabled());
		REQUIRE(RequestsAfterCapture(sink, SILENCE) == 0);
		if (value == "1") {
			// The transport refuses to send even after SQL turned telemetry on
			database.SetTelemetryEnabled(true);
			REQUIRE(telemetry.IsEnabled());
			REQUIRE(RequestsAfterCapture(sink, SILENCE) == 0);
			database.SetTelemetryEnabled(false);
		}
		SetDisableEnv(std::nullopt);
	}

	ClearStickyOptOut();
	{
		DBConfig config;
		config.SetOptionByName("enable_external_access", duckdb::Value::BOOLEAN(false));
		TabularDatabase database(&config);
		REQUIRE_FALSE(database.TelemetrySetting());
		REQUIRE_FALSE(telemetry.IsEnabled());
		REQUIRE(RequestsAfterCapture(sink, SILENCE) == 0);
	}

	// Positive control: the same capture reaches the sink once SQL turns telemetry on
	TabularDatabase database;
	REQUIRE_FALSE(telemetry.IsEnabled());
	database.SetTelemetryEnabled(true);
	REQUIRE(database.TelemetrySetting());
	REQUIRE(telemetry.IsEnabled());
	REQUIRE(RequestsAfterCapture(sink, ARRIVAL) > 0);
	database.SetTelemetryEnabled(false);
	REQUIRE_FALSE(telemetry.IsEnabled());
}

#endif // !defined(POSTHOG_TELEMETRY_DISABLED)
