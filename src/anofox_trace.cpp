#include "anofox_trace.hpp"

#include <cctype>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>

namespace duckdb {
namespace anofox {

namespace {

// Quiet by default: the info lines of a statement would otherwise mix with its result
constexpr AnofoxLogLevel DEFAULT_LEVEL = AnofoxLogLevel::Warn;

std::string LevelToString(AnofoxLogLevel level) {
	switch (level) {
	case AnofoxLogLevel::Trace:
		return "trace";
	case AnofoxLogLevel::Debug:
		return "debug";
	case AnofoxLogLevel::Info:
		return "info";
	case AnofoxLogLevel::Warn:
		return "warn";
	case AnofoxLogLevel::Error:
		return "error";
	case AnofoxLogLevel::Critical:
		return "critical";
	case AnofoxLogLevel::Off:
		return "off";
	default:
		return "warn";
	}
}

// The level before any SET anofox_tab_trace_level: the environment variable ANOFOX_TRACE_LEVEL
// (the same names as the setting), which also covers the lines printed during LOAD. An unset,
// blank or unknown value keeps the default.
AnofoxLogLevel InitialLevel() {
	const char *env = std::getenv("ANOFOX_TRACE_LEVEL");
	if (!env) {
		return DEFAULT_LEVEL;
	}
	std::string value(env);
	static constexpr const char *WHITESPACE = " \t\n\r\f\v";
	const auto begin = value.find_first_not_of(WHITESPACE);
	if (begin == std::string::npos) {
		return DEFAULT_LEVEL;
	}
	value = value.substr(begin, value.find_last_not_of(WHITESPACE) - begin + 1);
	for (char &c : value) {
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	}
	if (value == "warning") {
		return AnofoxLogLevel::Warn;
	}
	if (value == "none") {
		return AnofoxLogLevel::Off;
	}
	for (auto level : {AnofoxLogLevel::Trace, AnofoxLogLevel::Debug, AnofoxLogLevel::Info, AnofoxLogLevel::Warn,
	                   AnofoxLogLevel::Error, AnofoxLogLevel::Critical, AnofoxLogLevel::Off}) {
		if (value == LevelToString(level)) {
			return level;
		}
	}
	return DEFAULT_LEVEL;
}

} // namespace

AnofoxTraceConfig::AnofoxTraceConfig() : enabled(true), level(static_cast<int>(InitialLevel())) {
}

AnofoxTraceConfig &AnofoxTraceConfig::Get() {
	static AnofoxTraceConfig instance;
	return instance;
}

void AnofoxTraceConfig::SetEnabled(bool value) {
	enabled.store(value, std::memory_order_relaxed);
}

bool AnofoxTraceConfig::GetEnabled() const {
	return enabled.load(std::memory_order_relaxed);
}

void AnofoxTraceConfig::SetLevel(AnofoxLogLevel value) {
	level.store(static_cast<int>(value), std::memory_order_relaxed);
}

AnofoxLogLevel AnofoxTraceConfig::GetLevel() const {
	return static_cast<AnofoxLogLevel>(level.load(std::memory_order_relaxed));
}

bool AnofoxTraceConfig::ShouldLog(AnofoxLogLevel target) const {
	if (!GetEnabled()) {
		return false;
	}
	auto current = GetLevel();
	if (current == AnofoxLogLevel::Off) {
		return false;
	}
	return static_cast<int>(target) >= static_cast<int>(current);
}

std::string AnofoxTraceConfig::GetLevelString() const {
    return LevelToString(GetLevel());
}

void AnofoxTrace(AnofoxLogLevel level, const std::string &message) {
	auto &config = AnofoxTraceConfig::Get();
	if (level == AnofoxLogLevel::Off || !config.ShouldLog(level)) {
		return;
	}
	// Compose the full line first (including the level of the message, not the
	// configured threshold) and emit it as a single write guarded by a mutex so
	// lines from parallel tasks cannot interleave (#51).
	const std::string line = "[anofox] [" + LevelToString(level) + "] " + message + "\n";
	static std::mutex output_mutex;
	std::lock_guard<std::mutex> guard(output_mutex);
	std::cerr << line << std::flush;
}

} // namespace anofox
} // namespace duckdb
