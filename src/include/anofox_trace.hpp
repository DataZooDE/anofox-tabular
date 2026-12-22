#pragma once

#include <atomic>
#include <string>

namespace duckdb {
namespace anofox {

enum class AnofoxLogLevel { Trace, Debug, Info, Warn, Error, Critical, Off };

class AnofoxTraceConfig {
public:
	static AnofoxTraceConfig &Get();

	void SetEnabled(bool enabled);
	bool GetEnabled() const;

	void SetLevel(AnofoxLogLevel level);
	AnofoxLogLevel GetLevel() const;

	bool ShouldLog(AnofoxLogLevel level) const;

	std::string GetLevelString() const;

private:
	AnofoxTraceConfig();

	std::atomic<bool> enabled;
	std::atomic<int> level;
};

void AnofoxTrace(AnofoxLogLevel level, const std::string &message);

//! Whether a message of this level is printed
inline bool AnofoxTraceEnabled(AnofoxLogLevel level) {
	return level != AnofoxLogLevel::Off && AnofoxTraceConfig::Get().ShouldLog(level);
}

//! AnofoxTrace for messages that are expensive to build or sit in a hot loop: `make_message` (a
//! callable returning the text) runs only when the message is printed
template <class Fn>
inline void AnofoxTraceLazy(AnofoxLogLevel level, Fn &&make_message) {
	if (AnofoxTraceEnabled(level)) {
		AnofoxTrace(level, make_message());
	}
}

} // namespace anofox
} // namespace duckdb
