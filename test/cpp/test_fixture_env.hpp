#pragma once

//===----------------------------------------------------------------------===//
// Fixture lookup shared by the model and golden tests.
//
// Those tests need staged model files. Without them they warn and return, which
// Catch counts as passed. A job that stages the fixtures sets
// ANOFOX_REQUIRE_FIXTURES=1, and a missing fixture then fails the test.
//===----------------------------------------------------------------------===//

#include "catch.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <string>

namespace anofox_test {

//! True if ANOFOX_REQUIRE_FIXTURES is 1, true, yes or on (any case, blanks around it ignored).
inline bool FixturesRequired() {
	const char *env = std::getenv("ANOFOX_REQUIRE_FIXTURES");
	if (!env) {
		return false;
	}
	const std::string raw(env);
	const char *blanks = " \t\r\n";
	const auto first = raw.find_first_not_of(blanks);
	if (first == std::string::npos) {
		return false;
	}
	auto value = raw.substr(first, raw.find_last_not_of(blanks) - first + 1);
	std::transform(value.begin(), value.end(), value.begin(),
	               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return value == "1" || value == "true" || value == "yes" || value == "on";
}

//! The value of `env_var`, or nullopt if it is unset or empty: the caller then returns.
//! Fails the test instead when fixtures are required.
inline std::optional<std::string> RequireFixtureEnv(const char *env_var, const char *label) {
	const char *value = std::getenv(env_var);
	if (value && *value) {
		return std::string(value);
	}
	if (FixturesRequired()) {
		FAIL("Missing required fixture env " << env_var << " for " << label << " (ANOFOX_REQUIRE_FIXTURES is set)");
		return std::nullopt;
	}
	WARN("SKIP " << label << ": set " << env_var << " (set ANOFOX_REQUIRE_FIXTURES=1 to fail instead of skipping)");
	return std::nullopt;
}

//! `available`, for fixtures that are looked up as files; `hint` says how to create them.
//! Fails the test instead of returning false when fixtures are required.
inline bool RequireFixtureAvailable(bool available, const char *env_var, const char *label,
                                    const char *hint = nullptr) {
	if (available) {
		return true;
	}
	if (FixturesRequired()) {
		FAIL("Missing required fixture for " << label << " (env " << env_var << "; ANOFOX_REQUIRE_FIXTURES is set)"
		                                     << (hint ? std::string(": ") + hint : std::string()));
		return false;
	}
	WARN("SKIP " << label << ": missing assets (set " << env_var << (hint ? std::string(" or ") + hint : std::string())
	             << "; set ANOFOX_REQUIRE_FIXTURES=1 to fail instead of skipping)");
	return false;
}

} // namespace anofox_test
