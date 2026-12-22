#pragma once

#include "duckdb/common/vector.hpp"
#include "duckdb/common/types/string_type.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace duckdb {
namespace anofox {
namespace email {

//! Length limits of the EHLO domain and of a mailbox (RFC 5321)
static constexpr size_t SMTP_MAX_DOMAIN_LENGTH = 255;
static constexpr size_t SMTP_MAX_ADDRESS_LENGTH = 254;

//! True when `value` can stand inside an SMTP command: 1 to `max_length` bytes and
//! no control character, blank or angle bracket, which could end the command or
//! the <path> early and smuggle in another one.
bool IsSafeSmtpValue(const std::string &value, size_t max_length);

struct SmtpOptions {
	static constexpr uint32_t MIN_TIMEOUT_MS = 1;
	static constexpr uint32_t MAX_CONNECT_TIMEOUT_MS = 5000;
	static constexpr uint32_t MAX_READ_TIMEOUT_MS = 5000;
	static constexpr uint32_t MAX_TOTAL_TIMEOUT_MS = 10000;
	uint16_t port = 25;
	uint32_t connect_timeout_ms = 5000;
	uint32_t read_timeout_ms = 5000;
	std::string helo_domain = "duckdb.local";
	std::string mail_from = "validator@duckdb.local";
	//! anofox_tab_email_allow_private_ips: whether loopback, private and other
	//! non-public addresses may be dialled
	bool allow_private_ips = false;
};

//! Protocol limits applied to SMTP server responses so a hostile peer cannot
//! grow memory without bound.
struct SmtpLimits {
	static constexpr size_t MAX_LINE_BYTES = 8 * 1024;
	static constexpr size_t MAX_RESPONSE_BYTES = 64 * 1024;
	static constexpr size_t MAX_RESPONSE_LINES = 64;
};

//! Tracks byte/line consumption of a single (possibly multi-line) SMTP
//! response. Exposed so the limit enforcement is unit-testable without sockets.
class SmtpResponseBudget {
public:
	//! Account for one complete received line (including the CRLF terminator).
	//! Returns false once the line length, total response size, or line count
	//! exceeds the protocol limits.
	bool AcceptLine(size_t line_bytes);
	//! Check an unterminated partial line accumulated in the receive buffer.
	//! Returns false when it already exceeds the maximum line length.
	bool AcceptPartialLine(size_t buffered_bytes) const;

private:
	size_t total_bytes = 0;
	size_t line_count = 0;
};

//! Returns the effective wait duration for a single socket operation:
//! min(op_timeout, time remaining until the absolute deadline), never
//! negative. Exposed so the deadline math is unit-testable without sockets.
std::chrono::milliseconds ClampToDeadline(std::chrono::milliseconds op_timeout,
                                          std::chrono::steady_clock::time_point now,
                                          std::chrono::steady_clock::time_point deadline);

struct SmtpDebugEntry {
	std::string message;
};

struct SmtpResult {
	bool success = false;
	std::string reason;
	std::vector<SmtpDebugEntry> transcript;
	//! Hosts no connection could be opened to, with the reason; a caller that
	//! verifies many addresses uses it to not dial a dead host again.
	std::vector<std::pair<std::string, std::string>> unreachable_hosts;
};

//! Bounds of the process-wide cache of dead mail hosts, i.e. hosts no connection
//! could be opened to. A dead host is not dialled again before its entry expires,
//! so a column of addresses at one dead host waits for its timeout once. A failure
//! answers only checks whose connect timeout is no larger.
static constexpr size_t SMTP_DEAD_HOST_CACHE_MAX_ENTRIES = 4096;
static constexpr uint32_t SMTP_DEAD_HOST_TTL_SECONDS = 30;
//! Addresses asked about over one connection before it is closed and reopened
static constexpr size_t SMTP_MAX_RECIPIENTS_PER_SESSION = 50;

//! One address and the mail hosts of its domain, in the order they are asked
struct SmtpBatchRequest {
	std::string email;
	std::vector<std::string> mx_hosts;
};

class SmtpClient {
public:
	explicit SmtpClient(const SmtpOptions &options);
	//! Asks the hosts in order whether they accept mail for `email`.
	//! `is_interrupted` is polled while waiting; once it returns true the check is
	//! cancelled with an InterruptException.
	SmtpResult Verify(const std::string &email, const std::vector<std::string> &mx_hosts,
	                  const std::function<bool()> &is_interrupted = {});

	//! Verifies many addresses; element i of the result belongs to request i.
	//! Requests with the same first mail host share its connection (one MAIL FROM /
	//! RCPT TO transaction each). When a shared connection fails, the address is
	//! asked again over a new one, so sharing never changes an outcome.
	std::vector<SmtpResult> VerifyBatch(const std::vector<SmtpBatchRequest> &requests,
	                                    const std::function<bool()> &is_interrupted = {});

private:
	//! Verifies the requests at the positions `group`, which share their first host
	void VerifyGroup(const std::vector<SmtpBatchRequest> &requests, const std::vector<size_t> &group,
	                 const std::function<bool()> &is_interrupted, std::vector<SmtpResult> &results);

	SmtpOptions options;
};

} // namespace email
} // namespace anofox
} // namespace duckdb
