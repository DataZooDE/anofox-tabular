#include "anofox_email.hpp"
#include "anofox_email_dns.hpp"
#include "anofox_email_smtp.hpp"
#include "anofox_email_logging.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_statement_settings.hpp"
#include "anofox_text_fold.hpp"
#include "telemetry.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/common/types/value.hpp"
#include "duckdb/common/types/vector.hpp"
#include "duckdb/function/scalar_function.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/config.hpp"
#include "anofox_duckdb_vectors.hpp"
#include "duckdb_compat.hpp"

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "anofox_tabular_banner.hpp"

#include "re2/re2.h"

namespace duckdb {
namespace anofox {

namespace {

constexpr const char *EMAIL_STAGE_REGEX = "regex";
constexpr const char *EMAIL_STAGE_DNS = "dns";
constexpr const char *EMAIL_STAGE_SMTP = "smtp";
constexpr const char *EMAIL_REASON_EMPTY = "empty";
constexpr const char *EMAIL_REASON_REGEX_FAIL = "invalid_format";
constexpr const char *EMAIL_REASON_TOO_LONG = "invalid_length";
constexpr const char *EMAIL_REASON_DNS_FAIL = "dns_resolution_failed";
constexpr const char *EMAIL_REASON_SMTP_FAIL = "smtp_verification_failed";
constexpr const char *EMAIL_REASON_SMTP_INVALID_COMMAND = "smtp_invalid_command";
constexpr const char *DEFAULT_VALIDATION = "regex";
//! Default pattern: an RFC 5322 dot-atom local part (no leading, trailing or
//! consecutive dots; quoted local parts are not accepted) and a domain of
//! LDH labels of 1-63 characters that neither start nor end with '-'. Length
//! limits are checked before the regex (see EMAIL_MAX_LENGTH /
//! EMAIL_MAX_LOCAL_LENGTH). The default pattern also requires a last domain label
//! that is not all digits (an IP address is no domain); RE2 has no lookahead, so
//! that rule is checked in code (see LastLabelIsNumeric) whenever this pattern is
//! the active one.
constexpr const char *DEFAULT_REGEX_PATTERN =
    R"(^[A-Za-z0-9!#$%&'*+/=?^_`{|}~-]+(?:\.[A-Za-z0-9!#$%&'*+/=?^_`{|}~-]+)*@)"
    R"((?:[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?\.)*[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?$)";
//! RFC 5321 limits: 254 characters for a usable address (the 256-octet path
//! minus the angle brackets), 64 for the local part. Applied to every pattern,
//! including a custom anofox_tab_email_regex_pattern, before the regex runs.
constexpr size_t EMAIL_MAX_LENGTH = 254;
constexpr size_t EMAIL_MAX_LOCAL_LENGTH = 64;

} // namespace

namespace email {

EmailFailureKind ClassifyEmailFailure(const std::string &reason) {
	// Answers about the address itself; everything else (timeouts, unreachable
	// servers, temporary SMTP replies, local resolver/socket errors) is unknown.
	static const std::unordered_set<std::string> DEFINITE_REASONS = {
	    // regex stage
	    EMAIL_REASON_EMPTY, EMAIL_REASON_REGEX_FAIL, EMAIL_REASON_TOO_LONG,
	    // dns stage: authoritative negative answers and names never looked up
	    EMAIL_REASON_DNS_FAIL, "dns_empty_domain", "dns_reserved_domain", "dns_domain_not_found", "dns_no_records",
	    "dns_null_mx", "mx_record_absent",
	    // smtp stage: the mail host does not exist or the server refused the mailbox (5xx)
	    "smtp_no_hosts", "smtp_dns_reserved_domain", "smtp_dns_domain_not_found", "smtp_dns_no_records",
	    "smtp_dns_no_addresses", "smtp_recipient_rejected"};
	return DEFINITE_REASONS.count(reason) ? EmailFailureKind::DEFINITE : EmailFailureKind::UNKNOWN;
}

} // namespace email

namespace {

struct EmailValidationResult {
	bool valid = false;
	std::string stage;
	std::string reason;
	std::vector<std::string> mx_hosts;
	std::vector<std::string> smtp_transcript;
};

//! A failed check that could not reach an answer (see email::ClassifyEmailFailure):
//! reported as valid = NULL.
bool IsUnknownOutcome(const EmailValidationResult &result) {
	return !result.valid && email::ClassifyEmailFailure(result.reason) == email::EmailFailureKind::UNKNOWN;
}

bool IsSupportedValidationMode(const std::string &mode) {
	return mode == EMAIL_STAGE_REGEX || mode == EMAIL_STAGE_DNS || mode == EMAIL_STAGE_SMTP;
}

//! Trims and lower-cases a validation mode ('full' is an alias of 'smtp').
//! An unknown mode is an error rather than a per-row valid = false: a typo
//! such as 'mx' would otherwise mark every address invalid without a hint.
std::string NormalizeValidationMode(const std::string &value) {
	auto cleaned = value;
	StringUtil::Trim(cleaned);
	auto normalized = StringUtil::Lower(cleaned);
	if (normalized == "full") {
		return EMAIL_STAGE_SMTP;
	}
	if (!IsSupportedValidationMode(normalized)) {
		// Not the value itself: with swapped arguments it is an email address
		EmailTrace(AnofoxLogLevel::Warn,
		           "Rejecting unknown email validation mode, length=" + std::to_string(value.size()));
		throw InvalidInputException("Unknown email validation mode: %s (expected regex, dns, smtp)", cleaned);
	}
	return normalized;
}

std::string_view ExtractDomain(std::string_view email) {
	auto at_pos = email.rfind('@');
	if (at_pos == std::string_view::npos) {
		return {};
	}
	auto domain_offset = at_pos + 1;
	if (domain_offset >= email.size()) {
		return {};
	}
	return email.substr(domain_offset);
}

//! The active regex-stage pattern, compiled once per SET and shared read-only by
//! all threads (RE2's matching methods are const and thread-safe).
struct CompiledEmailPattern {
	explicit CompiledEmailPattern(const std::string &pattern, const duckdb_re2::RE2::Options &options)
	    : regex(pattern, options), is_default(pattern == DEFAULT_REGEX_PATTERN) {
	}
	duckdb_re2::RE2 regex;
	//! Whether this is the built-in pattern, which also rejects an all-digit last label
	bool is_default;
};

std::shared_ptr<const CompiledEmailPattern> CompileEmailPattern(const std::string &pattern) {
	duckdb_re2::RE2::Options options;
	options.set_log_errors(false);
	auto compiled = std::make_shared<const CompiledEmailPattern>(pattern, options);
	if (!compiled->regex.ok()) {
		EmailTrace(AnofoxLogLevel::Warn, "Rejecting email regex pattern '" + pattern + "': " + compiled->regex.error());
		throw InvalidInputException("Invalid email regex pattern: %s (RE2 syntax; backreferences and "
		                            "lookahead/lookbehind are not supported)",
		                            compiled->regex.error());
	}
	return compiled;
}

//! Whether the label after the last '.' (or after the '@' for a single-label
//! domain) consists of digits only, as in max@10.0.0.1.
bool LastLabelIsNumeric(std::string_view email) {
	auto start = email.find_last_of(".@");
	auto label = start == std::string_view::npos ? email : email.substr(start + 1);
	return !label.empty() && std::all_of(label.begin(), label.end(), [](char c) { return c >= '0' && c <= '9'; });
}

//! Trims `value` and rejects it unless it can stand inside an SMTP command: a
//! line break would let the setting smuggle further commands into the session.
std::string CleanSmtpSetting(const std::string &setting, const std::string &value, size_t max_length) {
	auto cleaned = value;
	StringUtil::Trim(cleaned);
	if (cleaned.empty()) {
		throw InvalidInputException(setting + " cannot be empty");
	}
	if (cleaned.size() > max_length) {
		throw InvalidInputException(setting + " must not be longer than " + std::to_string(max_length) + " characters");
	}
	// Checked on the untrimmed value too: a trailing line break is refused, not dropped
	const bool has_control_char =
	    std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 0x20 || c == 0x7f; });
	if (has_control_char || !email::IsSafeSmtpValue(cleaned, max_length)) {
		EmailTrace(AnofoxLogLevel::Warn, "Rejecting " + setting + ": forbidden characters");
		throw InvalidInputException(setting + " must not contain control characters, whitespace, '<' or '>'");
	}
	return cleaned;
}

//! The email settings one statement validates with: default mode, compiled
//! pattern, DNS and SMTP options taken together (see StatementSettings)
struct EmailSettingsSnapshot {
	std::string default_validation;
	std::shared_ptr<const CompiledEmailPattern> regex;
	email::DnsOptions dns_options;
	email::SmtpOptions smtp_options;
};

class EmailConfig {
public:
	static EmailConfig &Get() {
		static EmailConfig config;
		return config;
	}

	void SetDefaultValidation(const std::string &value) {
		auto normalized = NormalizeValidationMode(value);
		std::lock_guard<std::mutex> lock(config_mutex);
		default_validation = normalized;
	}

	//! Compiles `pattern` with RE2, whose matching time is linear in the input: a
	//! pattern such as '^(a+)+$' cannot stall the process the way a backtracking
	//! engine does. A pattern RE2 cannot compile (syntax error, backreference,
	//! lookahead/lookbehind) is rejected here, at SET time, and the previous
	//! pattern stays active.
	void SetRegexPattern(const std::string &pattern) {
		auto compiled = CompileEmailPattern(pattern);
		std::lock_guard<std::mutex> lock(config_mutex);
		regex_pattern = pattern;
		regex_compiled = std::move(compiled);
	}

	std::string GetDefaultValidation() {
		std::lock_guard<std::mutex> lock(config_mutex);
		return default_validation;
	}

	std::shared_ptr<const CompiledEmailPattern> GetCompiledRegex() {
		std::lock_guard<std::mutex> lock(config_mutex);
		return regex_compiled;
	}

	std::string GetRegexPattern() {
		std::lock_guard<std::mutex> lock(config_mutex);
		return regex_pattern;
	}

	void SetDnsTimeout(uint32_t timeout_ms) {
		if (timeout_ms < email::DnsOptions::MIN_TIMEOUT_MS || timeout_ms > email::DnsOptions::MAX_TIMEOUT_MS) {
			throw InvalidInputException(
			    "anofox_tab_email_dns_timeout_ms must be between " +
			    std::to_string(email::DnsOptions::MIN_TIMEOUT_MS) + " and " +
			    std::to_string(email::DnsOptions::MAX_TIMEOUT_MS));
		}
		std::lock_guard<std::mutex> lock(config_mutex);
		dns_options.timeout_ms = std::min(std::max(timeout_ms, email::DnsOptions::MIN_TIMEOUT_MS),
		                                 email::DnsOptions::MAX_TIMEOUT_MS);
	}

	void SetDnsTries(uint32_t tries) {
		if (tries < email::DnsOptions::MIN_TRIES || tries > email::DnsOptions::MAX_TRIES) {
			throw InvalidInputException("anofox_tab_email_dns_tries must be between " +
			                            std::to_string(email::DnsOptions::MIN_TRIES) + " and " +
			                            std::to_string(email::DnsOptions::MAX_TRIES));
		}
		std::lock_guard<std::mutex> lock(config_mutex);
		dns_options.tries = tries;
	}

	email::DnsOptions GetDnsOptions() {
		std::lock_guard<std::mutex> lock(config_mutex);
		return dns_options;
	}

	void SetSmtpPort(uint16_t port) {
		if (port == 0) {
			throw InvalidInputException("anofox_tab_email_smtp_port must be between 1 and 65535");
		}
		std::lock_guard<std::mutex> lock(config_mutex);
		smtp_options.port = port;
	}

	void SetSmtpConnectTimeout(uint32_t timeout_ms) {
		if (timeout_ms < email::SmtpOptions::MIN_TIMEOUT_MS ||
		    timeout_ms > email::SmtpOptions::MAX_CONNECT_TIMEOUT_MS) {
			throw InvalidInputException(
			    "anofox_tab_email_smtp_connect_timeout_ms must be between " +
			    std::to_string(email::SmtpOptions::MIN_TIMEOUT_MS) + " and " +
			    std::to_string(email::SmtpOptions::MAX_CONNECT_TIMEOUT_MS));
		}
		std::lock_guard<std::mutex> lock(config_mutex);
		smtp_options.connect_timeout_ms =
		    std::min(std::max(timeout_ms, email::SmtpOptions::MIN_TIMEOUT_MS),
		             email::SmtpOptions::MAX_CONNECT_TIMEOUT_MS);
	}

	void SetSmtpReadTimeout(uint32_t timeout_ms) {
		if (timeout_ms < email::SmtpOptions::MIN_TIMEOUT_MS ||
		    timeout_ms > email::SmtpOptions::MAX_READ_TIMEOUT_MS) {
			throw InvalidInputException(
			    "anofox_tab_email_smtp_read_timeout_ms must be between " +
			    std::to_string(email::SmtpOptions::MIN_TIMEOUT_MS) + " and " +
			    std::to_string(email::SmtpOptions::MAX_READ_TIMEOUT_MS));
		}
		std::lock_guard<std::mutex> lock(config_mutex);
		smtp_options.read_timeout_ms =
		    std::min(std::max(timeout_ms, email::SmtpOptions::MIN_TIMEOUT_MS),
		             email::SmtpOptions::MAX_READ_TIMEOUT_MS);
	}

	void SetSmtpHeloDomain(const std::string &value) {
		auto cleaned = CleanSmtpSetting("anofox_tab_email_smtp_helo_domain", value, email::SMTP_MAX_DOMAIN_LENGTH);
		std::lock_guard<std::mutex> lock(config_mutex);
		smtp_options.helo_domain = cleaned;
	}

	void SetSmtpMailFrom(const std::string &value) {
		auto cleaned = CleanSmtpSetting("anofox_tab_email_smtp_mail_from", value, email::SMTP_MAX_ADDRESS_LENGTH);
		std::lock_guard<std::mutex> lock(config_mutex);
		smtp_options.mail_from = cleaned;
	}

	//! One switch for both stages: the DNS stage does not report non-public
	//! addresses as mail hosts and the SMTP stage does not dial them
	void SetAllowPrivateIps(bool allow) {
		std::lock_guard<std::mutex> lock(config_mutex);
		dns_options.allow_private_ips = allow;
		smtp_options.allow_private_ips = allow;
	}

	email::SmtpOptions GetSmtpOptions() {
		std::lock_guard<std::mutex> lock(config_mutex);
		return smtp_options;
	}

	EmailSettingsSnapshot Snapshot() {
		std::lock_guard<std::mutex> lock(config_mutex);
		return EmailSettingsSnapshot {default_validation, regex_compiled, dns_options, smtp_options};
	}

	std::vector<std::pair<std::string, std::string>> List() {
		std::lock_guard<std::mutex> lock(config_mutex);
		std::vector<std::pair<std::string, std::string>> entries;
		entries.emplace_back("default_validation", default_validation);
		entries.emplace_back("regex_pattern", regex_pattern);
		entries.emplace_back("dns_timeout_ms", std::to_string(dns_options.timeout_ms));
		entries.emplace_back("dns_tries", std::to_string(dns_options.tries));
		entries.emplace_back("dns_cache_ttl_s", std::to_string(email::DNS_CACHE_TTL_SECONDS));
		entries.emplace_back("dns_cache_max_entries", std::to_string(email::DNS_CACHE_MAX_ENTRIES));
		entries.emplace_back("smtp_port", std::to_string(smtp_options.port));
		entries.emplace_back("smtp_connect_timeout_ms", std::to_string(smtp_options.connect_timeout_ms));
		entries.emplace_back("smtp_read_timeout_ms", std::to_string(smtp_options.read_timeout_ms));
		entries.emplace_back("smtp_helo_domain", smtp_options.helo_domain);
		entries.emplace_back("smtp_mail_from", smtp_options.mail_from);
		entries.emplace_back("allow_private_ips", smtp_options.allow_private_ips ? "true" : "false");
		auto &trace = AnofoxTraceConfig::Get();
		entries.emplace_back("trace_enabled", trace.GetEnabled() ? "true" : "false");
		entries.emplace_back("trace_level", trace.GetLevelString());
		return entries;
	}

private:
	EmailConfig() {
		SetDefaultValidation(DEFAULT_VALIDATION);
		SetRegexPattern(DEFAULT_REGEX_PATTERN);
	}

	std::mutex config_mutex;
	std::string default_validation = DEFAULT_VALIDATION;
	std::string regex_pattern = DEFAULT_REGEX_PATTERN;
	std::shared_ptr<const CompiledEmailPattern> regex_compiled;
	email::DnsOptions dns_options;
	email::SmtpOptions smtp_options;
};

EmailValidationResult ValidateRegex(std::string_view email, const CompiledEmailPattern &pattern) {
	EmailValidationResult result;
	result.stage = EMAIL_STAGE_REGEX;
	if (email.empty()) {
		// A blank field (empty or whitespace only, already trimmed) is a missing
		// value rather than a malformed address; it is never looked up
		result.valid = false;
		result.reason = EMAIL_REASON_EMPTY;
		return result;
	}
	auto at_pos = email.rfind('@');
	auto local_length = at_pos == std::string_view::npos ? email.size() : at_pos;
	if (email.size() > EMAIL_MAX_LENGTH || local_length > EMAIL_MAX_LOCAL_LENGTH) {
		result.valid = false;
		result.reason = EMAIL_REASON_TOO_LONG;
		return result;
	}
	bool matches = duckdb_re2::RE2::FullMatch(duckdb_re2::StringPiece(email.data(), email.size()), pattern.regex);
	if (matches && pattern.is_default && LastLabelIsNumeric(email)) {
		matches = false;
	}
	if (matches) {
		result.valid = true;
	} else {
		result.valid = false;
		result.reason = EMAIL_REASON_REGEX_FAIL;
	}
	return result;
}

//! Removes the whitespace (spaces, tabs, line breaks and the no-break spaces
//! U+00A0, U+2007, U+202F of Excel/Word exports) that pasted or exported addresses
//! often carry around them; whitespace inside the address is kept, so it still
//! fails the syntax check.
std::string_view TrimEmailWhitespace(std::string_view email) {
	return TrimUnicodeSpaces(email);
}

//! Fails closed: anything but a readable enable_external_access = true refuses the
//! network stages, also when there is no client context to ask.
void RequireEmailExternalAccess(optional_ptr<ClientContext> context, const std::string &operation) {
	Value enabled;
	if (!context || !duckdb_compat::TryGetContextSetting(*context, "enable_external_access", enabled) ||
	    enabled.IsNull() || !BooleanValue::Get(enabled)) {
		EmailTrace(AnofoxLogLevel::Warn, operation + " refused: enable_external_access is false");
		throw PermissionException(operation +
		                          ": enable_external_access is false (use mode 'regex' for offline validation)");
	}
}

//! What the rows of one chunk share besides the settings
class EmailChunkState {
public:
	EmailChunkState(optional_ptr<ClientContext> context_p, std::string function_name_p)
	    : context(context_p), function_name(std::move(function_name_p)) {
		if (context) {
			ClientContext &client = *context;
			is_interrupted = [&client]() { return client.IsInterrupted(); };
		}
	}

	//! Refuses a network mode under enable_external_access = false; the setting is
	//! read once per chunk. The regex mode never needs it.
	void RequireAccessForMode(const std::string &mode) {
		if (external_access_checked || mode == EMAIL_STAGE_REGEX) {
			return;
		}
		RequireEmailExternalAccess(context, function_name + " mode '" + mode + "'");
		external_access_checked = true;
	}

	void ThrowIfInterrupted() const {
		if (is_interrupted && is_interrupted()) {
			throw InterruptException();
		}
	}

	//! The client context of the query; null when there is none
	ClientContext *Client() {
		return context ? context.get() : nullptr;
	}

	//! Polled by the DNS and SMTP waits; empty without a client context
	std::function<bool()> is_interrupted;

private:
	optional_ptr<ClientContext> context;
	std::string function_name;
	bool external_access_checked = false;
};

//! The regex stage of one address. `email` is already trimmed: every stage sees the
//! address without surrounding whitespace.
//!
//! Addresses are personal data: the traces of this module carry the domain, the
//! length and the outcome, never the address or its local part.
EmailValidationResult RunRegexStage(std::string_view email, const std::string &mode,
                                    const CompiledEmailPattern &pattern) {
	auto result = ValidateRegex(email, pattern);
	EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
		return "Regex stage domain=" + std::string(ExtractDomain(email)) + " length=" + std::to_string(email.size()) +
		       " mode=" + mode + " valid=" + (result.valid ? "true" : "false") +
		       " reason=" + (result.reason.empty() ? std::string("<none>") : result.reason);
	});
	return result;
}

//! The DNS stage of an address from the lookup of its domain
EmailValidationResult DnsStageResult(const email::DnsResult &lookup) {
	EmailValidationResult dns_stage;
	dns_stage.stage = EMAIL_STAGE_DNS;
	dns_stage.valid = lookup.success;
	dns_stage.mx_hosts = lookup.mx_hosts;
	if (!lookup.success) {
		// DNS resolution failed: the address cannot be deliverable, so both DNS
		// and SMTP modes fail here. No fallback SMTP probing of the raw domain or
		// loopback addresses (issue #47).
		dns_stage.reason = lookup.reason.empty() ? EMAIL_REASON_DNS_FAIL : lookup.reason;
	}
	return dns_stage;
}

//! The SMTP stage of an address from the answer of its mail hosts
EmailValidationResult SmtpStageResult(const email::SmtpResult &verification, std::vector<std::string> mx_hosts) {
	EmailValidationResult smtp_stage;
	smtp_stage.stage = EMAIL_STAGE_SMTP;
	smtp_stage.valid = verification.success;
	smtp_stage.mx_hosts = std::move(mx_hosts);
	if (!verification.success) {
		smtp_stage.reason = verification.reason.empty() ? EMAIL_REASON_SMTP_FAIL : verification.reason;
	}
	smtp_stage.smtp_transcript.reserve(verification.transcript.size());
	for (const auto &entry : verification.transcript) {
		smtp_stage.smtp_transcript.push_back(entry.message);
	}
	return smtp_stage;
}

//! An address of the chunk that passed the regex stage and goes to the network
struct EmailNetworkRow {
	idx_t row;
	std::string email;
	//! Position of its domain in the list of distinct domains
	size_t domain_index;
	bool needs_smtp;
};

//! Position of `value` in `values`, which it is added to on its first occurrence
size_t IndexOfDistinct(const std::string &value, std::vector<std::string> &values,
                       std::unordered_map<std::string, size_t> &positions) {
	const auto entry = positions.emplace(value, values.size());
	if (entry.second) {
		values.push_back(value);
	}
	return entry.first->second;
}

//! Runs the DNS stage, and the SMTP stage where asked for, for all `rows` at once:
//! each distinct domain is looked up once and each distinct address is asked about
//! once. Writes the outcomes to the positions of the rows in `outcomes`.
void RunNetworkStages(const std::vector<EmailNetworkRow> &rows, const std::vector<std::string> &domains,
                      const EmailSettingsSnapshot &settings, EmailChunkState &chunk,
                      std::vector<EmailValidationResult> &outcomes) {
	if (rows.empty()) {
		return;
	}
	EmailTraceLazy(AnofoxLogLevel::Debug, [&] {
		return "DNS stage addresses=" + std::to_string(rows.size()) + " domains=" + std::to_string(domains.size());
	});
	email::DnsResolver resolver(settings.dns_options);
	const auto lookups = resolver.ResolveBatch(domains, chunk.Client());

	std::vector<email::SmtpBatchRequest> smtp_requests;
	std::unordered_map<std::string, size_t> request_of_email;
	//! The row and its request
	std::vector<std::pair<idx_t, size_t>> smtp_rows;
	for (const auto &row : rows) {
		const auto &lookup = lookups[row.domain_index];
		if (!row.needs_smtp || !lookup.success || lookup.mx_hosts.empty()) {
			outcomes[row.row] = DnsStageResult(lookup);
			continue;
		}
		const auto entry = request_of_email.emplace(row.email, smtp_requests.size());
		if (entry.second) {
			smtp_requests.push_back({row.email, lookup.mx_hosts});
		}
		smtp_rows.emplace_back(row.row, entry.first->second);
	}
	if (smtp_requests.empty()) {
		return;
	}

	EmailTraceLazy(AnofoxLogLevel::Debug,
	               [&] { return "SMTP stage addresses=" + std::to_string(smtp_requests.size()); });
	email::SmtpClient smtp_client(settings.smtp_options);
	const auto verifications = smtp_client.VerifyBatch(smtp_requests, chunk.is_interrupted);
	for (const auto &smtp_row : smtp_rows) {
		outcomes[smtp_row.first] =
		    SmtpStageResult(verifications[smtp_row.second], smtp_requests[smtp_row.second].mx_hosts);
	}
}

//! The email settings of the statement running in `context`
EmailSettingsSnapshot StatementEmailSettings(optional_ptr<ClientContext> context) {
	return StatementSettings<EmailSettingsSnapshot>(context, "anofox_tab_email_statement_settings",
	                                                [] { return EmailConfig::Get().Snapshot(); });
}

//! Per-chunk view of the optional validation-mode argument. The mode is usually
//! a constant vector (literal or absent), in which case it is normalized exactly
//! once; only genuinely varying mode columns pay per-row normalization.
struct ValidationModeArgument {
	bool per_row = false;
	std::string constant_mode;
	std::string default_mode;
	UnifiedVectorFormat data;

	static ValidationModeArgument Prepare(DataChunk &args, idx_t mode_column, const std::string &default_mode) {
		ValidationModeArgument arg;
		arg.default_mode = default_mode;
		if (args.ColumnCount() <= mode_column) {
			arg.constant_mode = arg.default_mode;
			return arg;
		}
		auto &vector = args.data[mode_column];
		if (vector.GetVectorType() == VectorType::CONSTANT_VECTOR) {
			if (ConstantVector::IsNull(vector)) {
				arg.constant_mode = arg.default_mode;
			} else {
				arg.constant_mode = NormalizeValidationMode(ConstantVector::GetData<string_t>(vector)[0].GetString());
			}
			return arg;
		}
		arg.per_row = true;
		vector.ToUnifiedFormat(args.size(), arg.data);
		return arg;
	}

	std::string Get(idx_t row) const {
		if (!per_row) {
			return constant_mode;
		}
		auto idx = data.sel->get_index(row);
		if (!data.validity.RowIsValid(idx)) {
			return default_mode;
		}
		return NormalizeValidationMode(UnifiedVectorFormat::GetData<string_t>(data)[idx].GetString());
	}
};

//! Validates the addresses of a chunk for email_validate and email_is_valid.
//! `emit(row, outcome)` is called once per row in row order; `outcome` is null for
//! a NULL address.
template <class EMIT>
void ValidateEmailChunk(DataChunk &args, ExpressionState &state, const char *function_name, EMIT &&emit) {
	// Normalize the inputs and hoist all configuration exactly once per chunk.
	UnifiedVectorFormat email_data;
	args.data[0].ToUnifiedFormat(args.size(), email_data);
	auto email_values = UnifiedVectorFormat::GetData<string_t>(email_data);
	// One configuration for the whole statement: a SET from another connection
	// takes effect with the next statement, never between two chunks
	auto context = StatementContext(state);
	const auto settings = StatementEmailSettings(context);
	const auto mode_arg = ValidationModeArgument::Prepare(args, 1, settings.default_validation);
	if (!settings.regex) {
		throw InternalException("Email regex pattern is not initialized");
	}
	EmailChunkState chunk(context, function_name);
	auto trimmed_email = [&](idx_t email_idx) {
		const auto &value = email_values[email_idx];
		return TrimEmailWhitespace(std::string_view(value.GetData(), value.GetSize()));
	};

	if (!mode_arg.per_row && mode_arg.constant_mode == EMAIL_STAGE_REGEX) {
		// The common case needs no network and therefore none of the bookkeeping below
		for (idx_t row = 0; row < args.size(); row++) {
			chunk.ThrowIfInterrupted();
			const auto email_idx = email_data.sel->get_index(row);
			if (!email_data.validity.RowIsValid(email_idx)) {
				emit(row, nullptr);
				continue;
			}
			const auto outcome = RunRegexStage(trimmed_email(email_idx), mode_arg.constant_mode, *settings.regex);
			emit(row, &outcome);
		}
		return;
	}
	if (!mode_arg.per_row) {
		chunk.RequireAccessForMode(mode_arg.constant_mode);
	}

	// Everything that can be decided offline, and the list of what cannot
	std::vector<EmailValidationResult> outcomes(args.size());
	std::vector<bool> is_null(args.size(), false);
	std::vector<EmailNetworkRow> network_rows;
	std::vector<std::string> domains;
	std::unordered_map<std::string, size_t> domain_positions;
	for (idx_t row = 0; row < args.size(); row++) {
		chunk.ThrowIfInterrupted();
		const auto email_idx = email_data.sel->get_index(row);
		if (!email_data.validity.RowIsValid(email_idx)) {
			is_null[row] = true;
			continue;
		}
		const auto mode = mode_arg.Get(row);
		chunk.RequireAccessForMode(mode);
		const auto email = trimmed_email(email_idx);
		auto &outcome = outcomes[row];
		outcome = RunRegexStage(email, mode, *settings.regex);
		if (!outcome.valid || mode == EMAIL_STAGE_REGEX) {
			continue;
		}
		const auto domain = StringUtil::Lower(std::string(ExtractDomain(email)));
		if (domain.empty()) {
			// Possible with a custom regex pattern only
			outcome.valid = false;
			outcome.stage = EMAIL_STAGE_DNS;
			outcome.reason = EMAIL_REASON_DNS_FAIL;
			continue;
		}
		const bool needs_smtp = mode == EMAIL_STAGE_SMTP;
		if (needs_smtp && !email::IsSafeSmtpValue(std::string(email), email::SMTP_MAX_ADDRESS_LENGTH)) {
			// Possible with a custom regex pattern only. Such an address could carry
			// further SMTP commands, so it goes no further, not even to the DNS lookup.
			EmailTraceLazy(AnofoxLogLevel::Debug,
			               [] { return "SMTP refused: the address has characters an SMTP command cannot carry"; });
			outcome.valid = false;
			outcome.stage = EMAIL_STAGE_SMTP;
			outcome.reason = EMAIL_REASON_SMTP_INVALID_COMMAND;
			continue;
		}
		network_rows.push_back(
		    {row, std::string(email), IndexOfDistinct(domain, domains, domain_positions), needs_smtp});
	}

	RunNetworkStages(network_rows, domains, settings, chunk, outcomes);

	for (idx_t row = 0; row < args.size(); row++) {
		emit(row, is_null[row] ? nullptr : &outcomes[row]);
	}
}

LogicalType GetEmailValidateReturnType() {
	child_list_t<LogicalType> smtp_children;
	smtp_children.emplace_back("transcript", LogicalType::LIST(LogicalTypeId::VARCHAR));

	child_list_t<LogicalType> result_children;
	result_children.emplace_back("valid", LogicalTypeId::BOOLEAN);
	result_children.emplace_back("stage", LogicalTypeId::VARCHAR);
	result_children.emplace_back("reason", LogicalTypeId::VARCHAR);
	result_children.emplace_back("mx_hosts", LogicalType::LIST(LogicalTypeId::VARCHAR));
	result_children.emplace_back("smtp_debug", LogicalType::STRUCT(smtp_children));

	return LogicalType::STRUCT(result_children);
}

//! Appends strings to a list vector without per-element Value construction.
void AppendToListVector(Vector &list_vec, const std::vector<std::string> &values) {
	auto offset = ListVector::GetListSize(list_vec);
	ListVector::Reserve(list_vec, offset + values.size());
	auto &child = ListVector::GetEntry(list_vec);
	auto child_data = duckdb_compat::FlatData<string_t>(child);
	for (idx_t i = 0; i < values.size(); i++) {
		child_data[offset + i] = StringVector::AddString(child, values[i]);
	}
	ListVector::SetListSize(list_vec, offset + values.size());
}

void EmailValidateFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	result.SetVectorType(VectorType::FLAT_VECTOR);
	auto &children = StructVector::GetEntries(result);
	auto &valid_vec = anofox::VectorRef(children[0]);
	auto &stage_vec = anofox::VectorRef(children[1]);
	auto &reason_vec = anofox::VectorRef(children[2]);
	auto &mx_vec = anofox::VectorRef(children[3]);
	auto &smtp_vec = anofox::VectorRef(children[4]);
	auto &smtp_children = StructVector::GetEntries(smtp_vec);
	auto &smtp_transcript_vec = anofox::VectorRef(smtp_children[0]);

	auto valid_data = duckdb_compat::FlatData<bool>(valid_vec);
	auto stage_data = duckdb_compat::FlatData<string_t>(stage_vec);
	auto reason_data = duckdb_compat::FlatData<string_t>(reason_vec);
	auto mx_entries = duckdb_compat::FlatData<list_entry_t>(mx_vec);
	auto transcript_entries = duckdb_compat::FlatData<list_entry_t>(smtp_transcript_vec);

	ListVector::SetListSize(mx_vec, 0);
	ListVector::SetListSize(smtp_transcript_vec, 0);

	ValidateEmailChunk(args, state, "email_validate", [&](idx_t row, const EmailValidationResult *outcome) {
		if (!outcome) {
			FlatVector::SetNull(result, row, true);
			return;
		}
		FlatVector::SetNull(result, row, false);
		const auto &validation = *outcome;

		// valid is NULL when the check could not reach an answer; reason says why
		FlatVector::SetNull(valid_vec, row, IsUnknownOutcome(validation));
		valid_data[row] = validation.valid;

		FlatVector::SetNull(stage_vec, row, false);
		stage_data[row] = StringVector::AddString(stage_vec, validation.stage);

		if (validation.reason.empty()) {
			FlatVector::SetNull(reason_vec, row, true);
		} else {
			FlatVector::SetNull(reason_vec, row, false);
			reason_data[row] = StringVector::AddString(reason_vec, validation.reason);
		}

		mx_entries[row].offset = ListVector::GetListSize(mx_vec);
		mx_entries[row].length = validation.mx_hosts.size();
		AppendToListVector(mx_vec, validation.mx_hosts);

		transcript_entries[row].offset = ListVector::GetListSize(smtp_transcript_vec);
		transcript_entries[row].length = validation.smtp_transcript.size();
		AppendToListVector(smtp_transcript_vec, validation.smtp_transcript);
	});
}

void EmailIsValidFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	result.SetVectorType(VectorType::FLAT_VECTOR);
	auto bool_data = duckdb_compat::FlatData<bool>(result);

	ValidateEmailChunk(args, state, "email_is_valid", [&](idx_t row, const EmailValidationResult *outcome) {
		// NULL also when the check could not reach an answer (timeout, unreachable server)
		const bool is_unknown = !outcome || IsUnknownOutcome(*outcome);
		FlatVector::SetNull(result, row, is_unknown);
		bool_data[row] = !is_unknown && outcome->valid;
	});
}

struct EmailConfigBindData : public TableFunctionData {
    vector<pair<string, string>> entries;
};

struct EmailConfigState : public GlobalTableFunctionState {
    idx_t offset = 0;
};

unique_ptr<FunctionData> EmailConfigBind(ClientContext &, TableFunctionBindInput &, vector<LogicalType> &return_types,
                                         duckdb_compat::BindNames &names) {
    PostHogTelemetry::Instance().RecordFunctionCall("email_config");
    auto bind_data = make_uniq<EmailConfigBindData>();
    bind_data->entries = EmailConfig::Get().List();
    return_types = {LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR};
    names.emplace_back("key");
    names.emplace_back("value");
    return std::move(bind_data);
}

unique_ptr<GlobalTableFunctionState> EmailConfigInit(ClientContext &, TableFunctionInitInput &) {
    return make_uniq<EmailConfigState>();
}

void EmailConfigFunction(ClientContext &, TableFunctionInput &input, DataChunk &output) {
    auto &entries = input.bind_data->Cast<EmailConfigBindData>().entries;
    auto &state = input.global_state->Cast<EmailConfigState>();
    if (state.offset >= entries.size()) {
        duckdb_compat::SetChildCardinality(output, 0);
        return;
    }

    idx_t remaining = entries.size() - state.offset;
    idx_t to_write = remaining;
    duckdb_compat::SetChildCardinality(output, to_write);

    auto key_data = duckdb_compat::FlatData<string_t>(output.data[0]);
    auto value_data = duckdb_compat::FlatData<string_t>(output.data[1]);

    for (idx_t i = 0; i < to_write; i++) {
        auto &entry = entries[state.offset + i];
        key_data[i] = StringVector::AddString(output.data[0], entry.first);
        value_data[i] = StringVector::AddString(output.data[1], entry.second);
    }
    state.offset += to_write;
}

void SetDefaultValidationOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_default_validation cannot be NULL");
	}
	EmailConfig::Get().SetDefaultValidation(parameter.ToString());
	parameter = Value(EmailConfig::Get().GetDefaultValidation());
}

void SetRegexPatternOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_regex_pattern cannot be NULL");
	}
	EmailConfig::Get().SetRegexPattern(parameter.ToString());
	parameter = Value(EmailConfig::Get().GetRegexPattern());
}

void SetDnsTimeoutOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_dns_timeout_ms cannot be NULL");
	}
	auto value = parameter.GetValue<int64_t>();
	if (value < email::DnsOptions::MIN_TIMEOUT_MS || value > email::DnsOptions::MAX_TIMEOUT_MS) {
		throw InvalidInputException("anofox_tab_email_dns_timeout_ms must be between " +
		                            std::to_string(email::DnsOptions::MIN_TIMEOUT_MS) + " and " +
		                            std::to_string(email::DnsOptions::MAX_TIMEOUT_MS));
	}
	EmailConfig::Get().SetDnsTimeout(static_cast<uint32_t>(value));
	parameter = Value::BIGINT(static_cast<int64_t>(EmailConfig::Get().GetDnsOptions().timeout_ms));
}

void SetDnsTriesOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_dns_tries cannot be NULL");
	}
	auto value = parameter.GetValue<int64_t>();
	if (value < static_cast<int64_t>(email::DnsOptions::MIN_TRIES) ||
	    value > static_cast<int64_t>(email::DnsOptions::MAX_TRIES)) {
		throw InvalidInputException("anofox_tab_email_dns_tries must be between " +
		                            std::to_string(email::DnsOptions::MIN_TRIES) + " and " +
		                            std::to_string(email::DnsOptions::MAX_TRIES));
	}
	EmailConfig::Get().SetDnsTries(static_cast<uint32_t>(value));
	parameter = Value::INTEGER(static_cast<int32_t>(EmailConfig::Get().GetDnsOptions().tries));
}

void SetSmtpPortOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_smtp_port cannot be NULL");
	}
	auto value = parameter.GetValue<int64_t>();
	if (value <= 0 || value > std::numeric_limits<uint16_t>::max()) {
		throw InvalidInputException("anofox_tab_email_smtp_port must be between 1 and 65535");
	}
	EmailConfig::Get().SetSmtpPort(static_cast<uint16_t>(value));
	parameter = Value::INTEGER(static_cast<int32_t>(EmailConfig::Get().GetSmtpOptions().port));
}

void SetSmtpConnectTimeoutOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_smtp_connect_timeout_ms cannot be NULL");
	}
	auto value = parameter.GetValue<int64_t>();
	if (value < email::SmtpOptions::MIN_TIMEOUT_MS || value > email::SmtpOptions::MAX_CONNECT_TIMEOUT_MS) {
		throw InvalidInputException("anofox_tab_email_smtp_connect_timeout_ms must be between " +
		                            std::to_string(email::SmtpOptions::MIN_TIMEOUT_MS) + " and " +
		                            std::to_string(email::SmtpOptions::MAX_CONNECT_TIMEOUT_MS));
	}
	EmailConfig::Get().SetSmtpConnectTimeout(static_cast<uint32_t>(value));
	parameter = Value::BIGINT(static_cast<int64_t>(EmailConfig::Get().GetSmtpOptions().connect_timeout_ms));
}

void SetSmtpReadTimeoutOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_smtp_read_timeout_ms cannot be NULL");
	}
	auto value = parameter.GetValue<int64_t>();
	if (value < email::SmtpOptions::MIN_TIMEOUT_MS || value > email::SmtpOptions::MAX_READ_TIMEOUT_MS) {
		throw InvalidInputException("anofox_tab_email_smtp_read_timeout_ms must be between " +
		                            std::to_string(email::SmtpOptions::MIN_TIMEOUT_MS) + " and " +
		                            std::to_string(email::SmtpOptions::MAX_READ_TIMEOUT_MS));
	}
	EmailConfig::Get().SetSmtpReadTimeout(static_cast<uint32_t>(value));
	parameter = Value::BIGINT(static_cast<int64_t>(EmailConfig::Get().GetSmtpOptions().read_timeout_ms));
}

void SetSmtpHeloDomainOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_smtp_helo_domain cannot be NULL");
	}
	EmailConfig::Get().SetSmtpHeloDomain(parameter.ToString());
	parameter = Value(EmailConfig::Get().GetSmtpOptions().helo_domain);
}

void SetSmtpMailFromOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_smtp_mail_from cannot be NULL");
	}
	EmailConfig::Get().SetSmtpMailFrom(parameter.ToString());
	parameter = Value(EmailConfig::Get().GetSmtpOptions().mail_from);
}

void SetAllowPrivateIpsOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_email_allow_private_ips cannot be NULL");
	}
	EmailConfig::Get().SetAllowPrivateIps(BooleanValue::Get(parameter));
}

void SetTraceEnabledOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_trace_enabled cannot be NULL");
	}
	bool enabled = parameter.GetValue<bool>();
	AnofoxTraceConfig::Get().SetEnabled(enabled);
	parameter = Value::BOOLEAN(AnofoxTraceConfig::Get().GetEnabled());
}

void SetTraceLevelOption(ClientContext &, SetScope, Value &parameter) {
	if (parameter.IsNull()) {
		throw InvalidInputException("anofox_tab_trace_level cannot be NULL");
	}
	auto value = StringUtil::Lower(parameter.ToString());
	AnofoxLogLevel parsed;
	if (value == "trace") {
		parsed = AnofoxLogLevel::Trace;
	} else if (value == "debug") {
		parsed = AnofoxLogLevel::Debug;
	} else if (value == "info") {
		parsed = AnofoxLogLevel::Info;
	} else if (value == "warn" || value == "warning") {
		parsed = AnofoxLogLevel::Warn;
	} else if (value == "error") {
		parsed = AnofoxLogLevel::Error;
	} else if (value == "critical") {
		parsed = AnofoxLogLevel::Critical;
	} else if (value == "off" || value == "none") {
		parsed = AnofoxLogLevel::Off;
	} else {
		throw InvalidInputException("Unsupported anofox_tab_trace_level value '%s' (expected trace, debug, info, "
		                            "warn, error, critical or off)",
		                            value);
	}
	AnofoxTraceConfig::Get().SetLevel(parsed);
	parameter = Value(AnofoxTraceConfig::Get().GetLevelString());
}

} // namespace

void EmailTrace(AnofoxLogLevel level, const std::string &message) {
	AnofoxTrace(level, std::string("email: ") + message);
}

bool ValidateDefaultEmail(const std::string &input) {
 static const CompiledEmailPattern pattern(DEFAULT_REGEX_PATTERN, duckdb_re2::RE2::Options());
 return ValidateRegex(TrimEmailWhitespace(input), pattern).valid;
}

void RegisterEmailOptions(ExtensionLoader &loader) {
	auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());
	config.AddExtensionOption("anofox_tab_email_default_validation",
	                          "Default validation mode for anofox_tab_email_is_valid (regex, dns, smtp)",
	                          LogicalTypeId::VARCHAR, Value(DEFAULT_VALIDATION), SetDefaultValidationOption);
	config.AddExtensionOption("anofox_tab_email_regex_pattern",
	                          "Regular expression used during email regex validation",
	                          LogicalTypeId::VARCHAR, Value(DEFAULT_REGEX_PATTERN), SetRegexPatternOption);
	auto dns_options = EmailConfig::Get().GetDnsOptions();
	auto smtp_options = EmailConfig::Get().GetSmtpOptions();
	config.AddExtensionOption("anofox_tab_email_dns_timeout_ms",
	                          "DNS resolver timeout in milliseconds",
	                          LogicalTypeId::BIGINT,
	                          Value::BIGINT(static_cast<int64_t>(dns_options.timeout_ms)), SetDnsTimeoutOption);
	config.AddExtensionOption("anofox_tab_email_dns_tries",
	                          "Number of DNS queries to attempt before failing (1-10)",
	                          LogicalTypeId::INTEGER,
	                          Value::INTEGER(static_cast<int32_t>(dns_options.tries)), SetDnsTriesOption);
	config.AddExtensionOption("anofox_tab_email_smtp_port",
	                          "SMTP port used when connecting to MX hosts",
	                          LogicalTypeId::INTEGER,
	                          Value::INTEGER(static_cast<int32_t>(smtp_options.port)), SetSmtpPortOption);
	config.AddExtensionOption("anofox_tab_email_smtp_connect_timeout_ms",
	                          "SMTP connect timeout in milliseconds",
	                          LogicalTypeId::BIGINT,
	                          Value::BIGINT(static_cast<int64_t>(smtp_options.connect_timeout_ms)),
	                          SetSmtpConnectTimeoutOption);
	config.AddExtensionOption("anofox_tab_email_smtp_read_timeout_ms",
	                          "SMTP read/write timeout in milliseconds",
	                          LogicalTypeId::BIGINT,
	                          Value::BIGINT(static_cast<int64_t>(smtp_options.read_timeout_ms)),
	                          SetSmtpReadTimeoutOption);
	config.AddExtensionOption("anofox_tab_email_smtp_helo_domain",
	                          "Domain value used during SMTP EHLO negotiation",
	                          LogicalTypeId::VARCHAR, Value(smtp_options.helo_domain), SetSmtpHeloDomainOption);
	config.AddExtensionOption("anofox_tab_email_smtp_mail_from",
	                          "MAIL FROM address presented during SMTP verification",
	                          LogicalTypeId::VARCHAR, Value(smtp_options.mail_from), SetSmtpMailFromOption);
	config.AddExtensionOption("anofox_tab_email_allow_private_ips",
	                          "Let the dns and smtp modes use mail hosts at loopback, private and other non-public "
	                          "addresses",
	                          LogicalTypeId::BOOLEAN, Value::BOOLEAN(false), SetAllowPrivateIpsOption);
	config.AddExtensionOption("anofox_tab_trace_enabled",
	                          "Enable anofox tracing output",
	                          LogicalTypeId::BOOLEAN, Value::BOOLEAN(AnofoxTraceConfig::Get().GetEnabled()),
	                          SetTraceEnabledOption);
	config.AddExtensionOption("anofox_tab_trace_level",
	                          "Minimum tracing level (trace/debug/info/warn/error/critical/off)",
	                          LogicalTypeId::VARCHAR, Value(AnofoxTraceConfig::Get().GetLevelString()),
	                          SetTraceLevelOption);
}

// Telemetry bind functions for scalar functions
unique_ptr<FunctionData> EmailValidateBind(ClientContext &) {
	PostHogTelemetry::Instance().RecordFunctionCall("email_validate");
	return nullptr;
}

unique_ptr<FunctionData> EmailIsValidBind(ClientContext &) {
	PostHogTelemetry::Instance().RecordFunctionCall("email_is_valid");
	return nullptr;
}

// The email functions are CONSISTENT_WITHIN_QUERY: their result depends on
// settings (default mode, pattern, enable_external_access) and on the network, so
// a call is never folded across a SET or evaluated without a client context.
void RegisterEmailFunctions(ExtensionLoader &loader) {
	// Register email_validate with two overloads
	ScalarFunctionSet validate_set("anofox_tab_email_validate");
	ScalarFunction validate_fun("anofox_tab_email_validate", {LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR}, GetEmailValidateReturnType(), EmailValidateFunction);
	duckdb_compat::SetNullHandling(validate_fun, FunctionNullHandling::SPECIAL_HANDLING);
	duckdb_compat::SetStability(validate_fun, FunctionStability::CONSISTENT_WITHIN_QUERY);
	validate_fun.SetBindCallback(&ScalarContextBind<EmailValidateBind>::Bind);
	validate_set.AddFunction(validate_fun);

	ScalarFunction validate_single("anofox_tab_email_validate", {LogicalTypeId::VARCHAR}, GetEmailValidateReturnType(), EmailValidateFunction);
	duckdb_compat::SetNullHandling(validate_single, FunctionNullHandling::SPECIAL_HANDLING);
	duckdb_compat::SetStability(validate_single, FunctionStability::CONSISTENT_WITHIN_QUERY);
	validate_single.SetBindCallback(&ScalarContextBind<EmailValidateBind>::Bind);
	validate_set.AddFunction(validate_single);

	{
		FunctionDescription desc;
		desc.description = "Validates an email address using the specified validation mode ('regex', 'dns', or 'smtp'). Returns a struct with validation details; valid is NULL when a DNS or SMTP check could not finish (timeout, unreachable server). Defaults to the configured mode.";
		desc.parameter_names = {"email", "mode"};
		desc.examples = {"SELECT email_validate('user@example.com');", "SELECT email_validate('user@example.com', 'dns');"};
		desc.categories = {"email", "validation"};
		RegisterScalarFunctionSetWithAlias(loader, validate_set, "email_validate", {std::move(desc)});
	}

	// Register email_is_valid with two overloads
	ScalarFunctionSet is_valid_set("anofox_tab_email_is_valid");
	ScalarFunction is_valid_fun("anofox_tab_email_is_valid", {LogicalTypeId::VARCHAR, LogicalTypeId::VARCHAR}, LogicalTypeId::BOOLEAN, EmailIsValidFunction);
	duckdb_compat::SetNullHandling(is_valid_fun, FunctionNullHandling::SPECIAL_HANDLING);
	duckdb_compat::SetStability(is_valid_fun, FunctionStability::CONSISTENT_WITHIN_QUERY);
	is_valid_fun.SetBindCallback(&ScalarContextBind<EmailIsValidBind>::Bind);
	is_valid_set.AddFunction(is_valid_fun);

	ScalarFunction is_valid_single("anofox_tab_email_is_valid", {LogicalTypeId::VARCHAR}, LogicalTypeId::BOOLEAN, EmailIsValidFunction);
	duckdb_compat::SetNullHandling(is_valid_single, FunctionNullHandling::SPECIAL_HANDLING);
	duckdb_compat::SetStability(is_valid_single, FunctionStability::CONSISTENT_WITHIN_QUERY);
	is_valid_single.SetBindCallback(&ScalarContextBind<EmailIsValidBind>::Bind);
	is_valid_set.AddFunction(is_valid_single);

	{
		FunctionDescription desc;
		desc.description = "Returns TRUE if the email address passes validation using the specified mode ('regex', 'dns', or 'smtp'). Defaults to the configured mode.";
		desc.parameter_names = {"email", "mode"};
		desc.examples = {"SELECT email_is_valid('user@example.com');", "SELECT email_is_valid('user@example.com', 'smtp');"};
		desc.categories = {"email", "validation"};
		RegisterScalarFunctionSetWithAlias(loader, is_valid_set, "email_is_valid", {std::move(desc)});
	}

	// Register email_config table function
	{
		FunctionDescription desc;
		desc.description = "Returns the current configuration settings for the email validation module.";
		desc.examples = {"SELECT * FROM email_config();"};
		desc.categories = {"email", "config"};
		TableFunction config_fun("anofox_tab_email_config", {}, DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, EmailConfigFunction), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, EmailConfigBind));
		config_fun.init_global = EmailConfigInit;
		RegisterTableFunctionWithAlias(loader, config_fun, "email_config", {std::move(desc)});
	}
}

} // namespace anofox
} // namespace duckdb
