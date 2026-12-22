#pragma once

#include "duckdb/common/vector.hpp"
#include "duckdb/common/types/string_type.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace duckdb {

class ClientContext;

namespace anofox {
namespace email {

struct DnsOptions {
	static constexpr uint32_t MIN_TIMEOUT_MS = 1;
	static constexpr uint32_t MAX_TIMEOUT_MS = 5000;
	static constexpr uint32_t MIN_TRIES = 1;
	static constexpr uint32_t MAX_TRIES = 10;
	uint32_t timeout_ms = 1000;
	uint32_t tries = 1;
	//! anofox_tab_email_allow_private_ips: whether loopback, private and other
	//! non-public addresses may be reported as mail hosts
	bool allow_private_ips = false;
};

struct DnsResult {
	bool success = false;
	std::string reason;
	std::vector<std::string> mx_hosts;
};

//! A single MX record as returned by the DNS lookup.
struct MxRecord {
	uint16_t preference;
	std::string exchange;
};

//! Result of filtering/ordering MX records. `null_mx` is set when an RFC 7505
//! Null MX record (exchange ".") was present, signalling the domain does not
//! accept mail.
struct MxSelection {
	bool null_mx = false;
	std::vector<std::string> hosts;
};

//! Orders MX records by preference and filters out RFC 7505 Null MX entries.
//! Exposed as a free function so the logic is unit-testable without sockets.
MxSelection SelectMxHosts(std::vector<MxRecord> records);

//! Process-wide DNS result cache bounds. Results are cached per domain
//! (case-insensitive) so a column with many addresses of the same domain does
//! one lookup instead of one per row.
static constexpr uint32_t DNS_CACHE_TTL_SECONDS = 300;
static constexpr size_t DNS_CACHE_MAX_ENTRIES = 10000;
//! Lifetime of a cached timeout or unreachable-server result: long enough that a
//! column of addresses at one dead domain waits once, short enough that a
//! recovered domain is asked again soon.
static constexpr uint32_t DNS_TRANSIENT_CACHE_TTL_SECONDS = 30;
//! Domains a batch lookup asks about at the same time
static constexpr size_t DNS_BATCH_MAX_INFLIGHT = 32;

//! True for results that are definitive answers and may be cached: successful
//! lookups and authoritative negatives (domain not found, no records, Null MX).
//! Timeouts and other transient or environment errors are not; the ones named by
//! IsShortTtlTransientDnsResult are kept for DNS_TRANSIENT_CACHE_TTL_SECONDS only.
bool IsCacheableDnsResult(const DnsResult &result);

//! True for failures that say the lookup did not finish (timeout, unreachable
//! server). A cached one answers only lookups whose time budget is no larger.
bool IsShortTtlTransientDnsResult(const DnsResult &result);

//! Whether an address is globally routable, i.e. a mail host may be dialled there.
//! False for loopback, private, link-local, carrier-grade NAT, documentation,
//! benchmarking, multicast and reserved ranges. IPv4 is taken in host byte order.
bool IsPublicIPv4(uint32_t ip_host_order);
//! The IPv6 counterpart for the 16 address bytes in network order. IPv4-mapped
//! and NAT64 (64:ff9b::/96) addresses are judged by the IPv4 address they embed.
bool IsPublicIPv6(const uint8_t (&bytes)[16]);

class DnsResolver {
public:
	explicit DnsResolver(const DnsOptions &options = DnsOptions());

	//! Resolves the mail hosts of `domain`, answering from the process-wide
	//! cache when a fresh entry exists. `is_interrupted` is polled while waiting;
	//! once it returns true the lookup is cancelled with an InterruptException.
	DnsResult Resolve(const std::string &domain, const std::function<bool()> &is_interrupted = {});

	//! Resolves many domains; element i of the result belongs to element i of
	//! `unique_domains` and equals what Resolve returns for it. Domains missing
	//! from the cache are looked up concurrently on one resolver channel, at most
	//! DNS_BATCH_MAX_INFLIGHT at a time. A domain that another thread is already
	//! looking up is not asked again; its answer is shared.
	std::vector<DnsResult> ResolveBatch(const std::vector<std::string> &unique_domains,
	                                    const std::function<bool()> &is_interrupted = {});
	//! As above; the lookup ends when the query of `ctx` is interrupted. `ctx` may be null.
	std::vector<DnsResult> ResolveBatch(const std::vector<std::string> &unique_domains, ClientContext *ctx);

private:
	DnsOptions options;
};

//! True for names that never belong to a deliverable mail domain: 'localhost'
//! and '*.localhost' (RFC 6761) and the reserved TLDs '.example', '.invalid',
//! '.test' (RFC 2606) and '.local' (RFC 6762, mDNS). Case-insensitive. The DNS
//! stage rejects these with reason 'dns_reserved_domain' instead of resolving
//! them (localhost would otherwise resolve to the loopback addresses).
bool IsReservedMailDomain(const std::string &domain);

std::string DnsStatusToReason(int status);
bool EnsureAresInitialized(std::string &error_reason);

} // namespace email
} // namespace anofox
} // namespace duckdb
