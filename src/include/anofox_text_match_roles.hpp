#pragma once
#include "re2/re2.h"
#include <algorithm>
#include <string>
#include <vector>
namespace duckdb {
namespace anofox {
namespace text_match {
struct RoleToken {
	std::string text;
	size_t begin;
	size_t end;
};
inline std::vector<RoleToken> RoleTokens(const std::string &text) {
	static const duckdb_re2::RE2 word(R"([\p{L}]+)");
	std::vector<RoleToken> out;
	duckdb_re2::StringPiece match;
	size_t offset = 0;
	while (word.Match(text, offset, text.size(), duckdb_re2::RE2::UNANCHORED, &match, 1)) {
		auto begin = size_t(match.data() - text.data()), end = begin + match.size();
		offset = end;
		// Attribute/code tokens containing digits do not supply lexical role evidence.
		auto digit = [](char c) {
			return c >= '0' && c <= '9';
		};
		if ((begin && digit(text[begin - 1])) || (end < text.size() && digit(text[end])))
			continue;
		auto value = match.as_string();
		if (value == "dn" || value == "pn" || value == "mm" || value == "gg" || value == "kr")
			continue;
		out.push_back({value, begin, end});
	}
	return out;
}
inline bool RoleLexical(std::string a, std::string b) {
	if (a == b)
		return true;
	if (a.size() > b.size())
		std::swap(a, b);
	if (a.size() < 3)
		return false;
	if (b.compare(0, a.size(), a) == 0)
		return true;
	// A matched stem in a compound must not leave a spurious role suffix.
	if (b.size() > a.size() + 2 && b.compare(b.size() - a.size(), a.size(), a) == 0)
		return true;
	auto consonants = [](std::string value) {
		static const duckdb_re2::RE2 vowels("[aeiouäöü]");
		duckdb_re2::RE2::GlobalReplace(&value, vowels, "");
		return value;
	};
	auto x = consonants(a), y = consonants(b);
	size_t i = 0;
	for (auto c : y)
		if (i < x.size() && c == x[i])
			++i;
	if (x.size() >= 3 && i == x.size())
		return true;
	if (a.size() == b.size()) {
		size_t differences = 0;
		for (size_t j = 0; j < a.size(); ++j)
			differences += a[j] != b[j];
		std::sort(a.begin(), a.end());
		std::sort(b.begin(), b.end());
		if (differences == 2 && a == b)
			return true;
	}
	return false;
}
inline bool IsRole(const std::string &token) {
	for (auto prefix : {"ers", "ersatz", "verschlei", "rep", "spare", "repl", "wear", "kpl", "assy"})
		if (token.compare(0, std::char_traits<char>::length(prefix), prefix) == 0)
			return true;
	return token == "satz" || token == "kit" || token == "et";
}
template <class LOWER>
inline std::vector<std::string> RoleEvidence(const std::string &a, const std::string &b, LOWER lower) {
	auto left = RoleTokens(a), right = RoleTokens(b);
	for (auto *tokens : {&left, &right})
		for (auto &token : *tokens)
			token.text = lower(token.text);
	auto residual = [](const std::vector<RoleToken> &own, const std::vector<RoleToken> &other) {
		std::vector<RoleToken> result;
		for (auto &token : own)
			if (IsRole(token.text) && std::none_of(other.begin(), other.end(), [&](const RoleToken &candidate) {
				    return RoleLexical(token.text, candidate.text);
			    }))
				result.push_back(token);
		return result;
	};
	auto l = residual(left, right), r = residual(right, left);
	std::vector<std::string> result;
	if (l.empty() == r.empty())
		return result;
	for (auto &token : l.empty() ? r : l)
		result.push_back(std::string("role_asymmetry:") + (l.empty() ? "b:" : "a:") + std::to_string(token.begin) +
		                 ":" + std::to_string(token.end));
	return result;
}
} // namespace text_match
} // namespace anofox
} // namespace duckdb
