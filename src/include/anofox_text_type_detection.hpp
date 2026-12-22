#pragma once
#include "anofox_text_match_legal.hpp"
#include "anofox_text_match_address.hpp"
#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <algorithm>

namespace duckdb {
namespace anofox {
namespace text_types {
// Whole-value shape scanners. std::regex recurses once per character in the common
// standard libraries, so an unbounded pattern overflows the stack on long cells:
// every shape below is a linear, allocation-free scan with the same language.
inline bool IsAsciiDigit(char c) {
	return c >= '0' && c <= '9';
}
inline bool IsAsciiAlpha(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
inline bool IsAsciiHex(char c) {
	return IsAsciiDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
//! [+-]?[0-9]+(\.[0-9]+)?
inline bool IsDecimalGrammar(std::string_view value) {
	size_t pos = !value.empty() && (value[0] == '+' || value[0] == '-') ? 1 : 0;
	auto digits = [&]() {
		const auto begin = pos;
		while (pos < value.size() && IsAsciiDigit(value[pos]))
			++pos;
		return pos > begin;
	};
	if (!digits())
		return false;
	if (pos == value.size())
		return true;
	if (value[pos] != '.')
		return false;
	++pos;
	return digits() && pos == value.size();
}
//! [A-Za-z]{2}[0-9]{2}[A-Za-z0-9]{10,}
inline bool IsIbanShape(std::string_view value) {
	return value.size() >= 14 && IsAsciiAlpha(value[0]) && IsAsciiAlpha(value[1]) && IsAsciiDigit(value[2]) &&
	       IsAsciiDigit(value[3]) &&
	       std::all_of(value.begin() + 4, value.end(), [](char c) { return IsAsciiAlpha(c) || IsAsciiDigit(c); });
}
//! Fixed-length shape: 'd' is a decimal digit, 'x' a hex digit, anything else a literal.
inline bool MatchesShape(std::string_view value, std::string_view shape) {
	if (value.size() != shape.size())
		return false;
	for (size_t i = 0; i < shape.size(); ++i) {
		if (shape[i] == 'd' ? !IsAsciiDigit(value[i]) : shape[i] == 'x' ? !IsAsciiHex(value[i]) : value[i] != shape[i])
			return false;
	}
	return true;
}
inline bool IsIsoDateShape(std::string_view value) {
	return MatchesShape(value, "dddd-dd-dd");
}
inline bool IsUuidShape(std::string_view value) {
	return MatchesShape(value, "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx");
}
//! (\+|00|[Tt]el[.: ]|[Pp]hone[ :]).* where '.' excludes line breaks, as in ECMAScript.
inline bool IsPhoneAttempt(std::string_view value) {
	const auto labelled = [&](char upper, char lower, std::string_view rest, std::string_view separators) {
		return value.size() > rest.size() + 1 && (value[0] == upper || value[0] == lower) &&
		       value.substr(1, rest.size()) == rest &&
		       separators.find(value[rest.size() + 1]) != std::string_view::npos;
	};
	const bool prefixed = (!value.empty() && value[0] == '+') || value.substr(0, 2) == "00" ||
	                      labelled('T', 't', "el", ".: ") || labelled('P', 'p', "hone", " :");
	return prefixed && value.find_first_of("\r\n") == std::string_view::npos;
}
//! 0[0-9 /()-]* with 7 to 15 digits: a national number written without its country code.
inline bool IsNationalPhoneShape(std::string_view value) {
	if (value.empty() || value[0] != '0')
		return false;
	size_t digits = 0;
	for (const char c : value) {
		if (IsAsciiDigit(c))
			++digits;
		else if (c != ' ' && c != '/' && c != '(' && c != ')' && c != '-')
			return false;
	}
	return digits >= 7 && digits <= 15;
}
// Whole-value evidence used by scalar matching. Validation is supplied by the
// caller so shared classification never replaces the existing validators.
struct ScalarEvidence {
	std::string kind;
	bool valid = false;
	bool structured = false;
};
template <class VALIDATE, class VAT_COUNTRY, class CURRENCY>
ScalarEvidence DetectScalar(const std::string &value, VALIDATE validate, VAT_COUNTRY vatCountry, CURRENCY currency) {
	auto candidate = [&](const std::string &kind) {
		return ScalarEvidence {kind, validate(kind), true};
	};
	std::string compact;
	for (auto c : value)
		if (c != ' ')
			compact += c;
	const bool ibanShape = IsIbanShape(compact);
	if (ibanShape && !vatCountry(compact.substr(0, 2)))
		return candidate("iban");
	// Registered-country VAT and IBAN can share prefixes: valid IBAN wins,
	// then a full-length IBAN-shaped attempt, then VAT syntax/attempt.
	if (validate("iban"))
		return {"iban", true, true};
	if (ibanShape)
		return candidate("iban");
	if (compact.size() > 2 && vatCountry(compact.substr(0, 2)) && compact[2] >= '0' && compact[2] <= '9')
		return candidate("vat");
	if (value.find('@') != std::string::npos)
		return candidate("email");
	if (IsIsoDateShape(value))
		return candidate("date");
	if (value.size() > 4 && currency(value.substr(0, 3)) && value[3] == ' ')
		return candidate("money");
    // Unsigned numeric text is authoritative before permissive phone parsing.
    if (!value.empty() && value[0] >= '0' && value[0] <= '9' && IsDecimalGrammar(value)) {
        if (value.size() > 1 && value[0] == '0' && value[1] != '.')
            return {"identifier", true, false};
        return candidate("number");
    }
	if (validate("phone"))
		return {"phone", true, true};
	if (IsPhoneAttempt(value))
		return candidate("phone");
	if (IsDecimalGrammar(value)) {
		auto start = value[0] == '+' || value[0] == '-' ? 1U : 0U;
		if (value.size() > start + 1 && value[start] == '0' && value[start + 1] != '.')
			return {"identifier", true, false};
		return candidate("number");
	}
	if (IsUuidShape(value))
		return {"identifier", true, false};
	return {};
}
// SQL callers supply the same host-normalized operands used by diagnostics.
inline ScalarEvidence DetectFuzzy(const std::string &text, const std::string &lower) {
	auto cleaned = lower;
	static const duckdb_re2::RE2 punctuation("[^\\p{L}\\p{N}_]+");
	duckdb_re2::RE2::GlobalReplace(&cleaned, punctuation, " ");
	std::istringstream input(cleaned);
	std::vector<std::string> split;
	for(std::string token; input >> token;) split.push_back(std::move(token));
	auto expanded = text_match::ExpandLegal(std::vector<std::string>(split.begin(), split.end()));
	if (expanded.size() > 1 && text_match::LegalTokens().count(expanded.back()))
		return {"company_name", true, false};
	auto address = text_match::ExplicitAddress(lower);
	if (!address.empty())
		return {"address", true, true};
	// Retain a street-shaped address hypothesis even without a supported country.
	static const duckdb_re2::RE2 street(R"(\b(?:street|road|lane|avenue|straße|strasse|weg|platz)\b)");
	static const duckdb_re2::RE2 digit("[0-9]");
	if (duckdb_re2::RE2::PartialMatch(lower, street) && duckdb_re2::RE2::PartialMatch(lower, digit))
		return {"address", true, true};
	size_t words = 0;
	static const duckdb_re2::RE2 alphabetic(R"(\p{L}+)");
	for (auto &token : split)
		words += duckdb_re2::RE2::FullMatch(token, alphabetic);
	static const duckdb_re2::RE2 mass(R"(\b[0-9]+(?:[.,][0-9]+)?\s*kg\b)");
	if (words >= 2 && (!text_numbers::Tokens(text).empty() || duckdb_re2::RE2::PartialMatch(lower, mass)))
		return {"material_text", true, false};
	static const duckdb_re2::RE2 person(R"(\p{L}[\p{L}'’.-]*(?:\s+\p{L}[\p{L}'’.-]*){1,3})");
	if (duckdb_re2::RE2::FullMatch(text, person) && text.back() != '.')
		return {"person_name", true, false};
	return {"free_text", true, false};
}
// Profiling excludes vetoed values; comparison deliberately counts them as
// nonmatches. Keeping this policy explicit prevents silent denominator drift.
enum class Denominator { ELIGIBLE, ALL_NONMISSING };
inline double Share(size_t matches, size_t nonmissing, size_t vetoed, Denominator policy) {
	if (vetoed > nonmissing || matches > nonmissing - vetoed)
		throw std::invalid_argument("invalid semantic-type observation counts");
	const auto count = policy == Denominator::ELIGIBLE ? nonmissing - vetoed : nonmissing;
	return count ? double(matches) / double(count) : 0.0;
}
inline std::string MatchCase(const std::string &validator, const std::string &veto, Denominator policy) {
	std::string result = "CASE";
	if (!veto.empty())
		result += " WHEN " + veto + (policy == Denominator::ELIGIBLE ? " THEN NULL" : " THEN 0.0");
	return result + " WHEN " + validator + " THEN 1.0 ELSE 0.0 END";
}
} // namespace text_types
} // namespace anofox
} // namespace duckdb
