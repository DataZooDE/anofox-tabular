#pragma once
#include "anofox_text_match_legal.hpp"
#include "anofox_text_match_address.hpp"
#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <string>
#include <regex>
#include <algorithm>

namespace duckdb {
namespace anofox {
namespace text_types {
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
	static const std::regex iban("[A-Za-z]{2}[0-9]{2}[A-Za-z0-9]{10,}");
	if (std::regex_match(compact, iban) && !vatCountry(compact.substr(0, 2)))
		return candidate("iban");
	// Registered-country VAT and IBAN can share prefixes: valid IBAN wins,
	// then a full-length IBAN-shaped attempt, then VAT syntax/attempt.
	if (validate("iban"))
		return {"iban", true, true};
	if (std::regex_match(compact, iban))
		return candidate("iban");
	if (compact.size() > 2 && vatCountry(compact.substr(0, 2)) && compact[2] >= '0' && compact[2] <= '9')
		return candidate("vat");
	if (value.find('@') != std::string::npos)
		return candidate("email");
	static const std::regex date("[0-9]{4}-[0-9]{2}-[0-9]{2}");
	if (std::regex_match(value, date))
		return candidate("date");
	static const std::regex numeric("[+-]?[0-9]+(\\.[0-9]+)?");
	if (value.size() > 4 && currency(value.substr(0, 3)) && value[3] == ' ')
		return candidate("money");
    // Unsigned numeric text is authoritative before permissive phone parsing.
    if (!value.empty() && value[0] >= '0' && value[0] <= '9' && std::regex_match(value, numeric)) {
        if (value.size() > 1 && value[0] == '0' && value[1] != '.')
            return {"identifier", true, false};
        return candidate("number");
    }
	if (validate("phone"))
		return {"phone", true, true};
	static const std::regex phoneAttempt(R"((\+|00|[Tt]el[.: ]|[Pp]hone[ :]).*)");
	if (std::regex_match(value, phoneAttempt))
		return candidate("phone");
	if (std::regex_match(value, numeric)) {
		auto start = value[0] == '+' || value[0] == '-' ? 1U : 0U;
		if (value.size() > start + 1 && value[start] == '0' && value[start + 1] != '.')
			return {"identifier", true, false};
		return candidate("number");
	}
	static const std::regex uuid("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}");
	if (std::regex_match(value, uuid))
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
	if (expanded.size() > 1 && (text_match::LegalTokens().count(expanded.back()) ||
        std::any_of(expanded.begin(), expanded.end(), [](const std::string &token) {
            static const std::set<std::string> connective = {"co", "und", "gesellschaft", "für", "haftung", "beschränkter", "mit", "haftungsbeschränkt"};
            return token.size() > 1 && text_match::LegalTokens().count(token) && !connective.count(token);
        })))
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
	if (words >= 2 && !text_numbers::Tokens(text).empty())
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
