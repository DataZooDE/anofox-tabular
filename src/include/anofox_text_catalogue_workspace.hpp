#pragma once
#include "anofox_text_runtime.hpp"
#include <atomic>

namespace duckdb {
namespace anofox {
namespace catalogue {
struct WorkspaceUsage {
	std::atomic<size_t> active_holders {0}, peak_holders {0};
};
// Counter lifetime is strictly inside lock ownership, including exceptional exits.
class WorkspaceGuard {
	std::unique_lock<std::mutex> lock;
	WorkspaceUsage &usage;

public:
	WorkspaceGuard(std::mutex &mutex, WorkspaceUsage &usage) : lock(LockInterruptibly(mutex)), usage(usage) {
		const auto active = usage.active_holders.fetch_add(1) + 1;
		auto peak = usage.peak_holders.load();
		while (peak < active && !usage.peak_holders.compare_exchange_weak(peak, active)) {
		}
	}
	~WorkspaceGuard() {
		--usage.active_holders;
	}
};
} // namespace catalogue
} // namespace anofox
} // namespace duckdb
