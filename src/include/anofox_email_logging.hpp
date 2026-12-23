#pragma once

#include "anofox_trace.hpp"

#include <string>
#include <utility>

namespace duckdb {
namespace anofox {

void EmailTrace(AnofoxLogLevel level, const std::string &message);

//! Per-row and per-packet tracing: `make_message` runs only when `level` is
//! logged, so disabled tracing formats and allocates nothing.
template <class Fn>
inline void EmailTraceLazy(AnofoxLogLevel level, Fn &&make_message) {
	if (AnofoxTraceConfig::Get().ShouldLog(level)) {
		EmailTrace(level, std::forward<Fn>(make_message)());
	}
}

} // namespace anofox
} // namespace duckdb
