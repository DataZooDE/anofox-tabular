#pragma once
#include "re2/re2.h"
#include <algorithm>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>
namespace duckdb {
namespace anofox {
namespace text_match {
namespace material_v3 {
// Python str regex classes: Unicode letters/numbers/underscore and whitespace.
inline std::string Classes(std::string pattern) {
	const std::vector<std::pair<std::string, std::string>> replacements = {
	    {"\\d", "\\p{Nd}"}, {"\\s", "\\p{Z}\\x{0009}-\\x{000D}\\x{001C}-\\x{001F}\\x{0085}"}};
	// Whitespace must be a class outside an existing class.
	for (size_t pos = 0; (pos = pattern.find("\\s", pos)) != std::string::npos;) {
		bool inside =
		    pattern.rfind('[', pos) != std::string::npos &&
		    (pattern.rfind(']', pos) == std::string::npos || pattern.rfind('[', pos) > pattern.rfind(']', pos));
		auto value = inside ? replacements[1].second : "[" + replacements[1].second + "]";
		pattern.replace(pos, 2, value);
		pos += value.size();
	}
	for (size_t pos = 0; (pos = pattern.find("\\d", pos)) != std::string::npos; pos += 6)
		pattern.replace(pos, 2, "\\p{Nd}");
	return pattern;
}
inline std::string Left() {
	return R"((?:^|[^\p{L}\p{N}_]))";
}
inline std::string Right() {
	return R"((?:$|[^\p{L}\p{N}_]))";
}
// Only the selected body is consumed: boundary delimiters remain available to
// the next match. All patterns are linear-time RE2 and operate on UTF-8 points.
inline std::string Replace(const std::string &text, const duckdb_re2::RE2 &pattern,
                           const std::function<std::string(const std::string &, int)> &replacement) {
	std::string out;
	size_t cursor = 0, last = 0;
	std::vector<duckdb_re2::StringPiece> groups(pattern.NumberOfCapturingGroups() + 1);
	while (cursor <= text.size() &&
	       pattern.Match(text, cursor, text.size(), duckdb_re2::RE2::UNANCHORED, groups.data(), groups.size())) {
		int body = 1;
		while (body < int(groups.size()) && groups[body].data() == nullptr)
			++body;
		if (body == int(groups.size()))
			break;
		size_t begin = groups[body].data() - text.data(), end = begin + groups[body].size();
		out.append(text, last, begin - last);
		out += replacement(groups[body].as_string(), body);
		last = end;
		cursor = end;
	}
	out.append(text, last, std::string::npos);
	return out;
}
// Frozen, independently authored ISO 1629/ASTM D1418 nomenclature surfaces.
// Provenance and finite coverage: bench/text/match-v3/material-v3-candidate-grid.md.
inline std::string Aliases(const std::string &text) {
	static const std::vector<std::pair<std::string, std::string>> rules = {
	    {"hydrogenated[\\s-]+nitrile[\\s-]+butadiene[\\s-]+rubber", "hnbr"},
	    {"ethylen[\\s-]+propylen[\\s-]+dien[\\s-]+kautschuk", "epdm"},
	    {"ethylene[\\s-]+propylene[\\s-]+diene[\\s-]+rubber", "epdm"},
	    {"methyl[\\s-]+vinyl[\\s-]+silicone[\\s-]+rubber", "vmq"},
	    {"hydrierter[\\s-]+nitrilkautschuk", "hnbr"},
	    {"ethylene[\\s-]+propylene", "epdm"},
	    {"ethylen[\\s-]+propylen", "epdm"},
	    {"nitrile[\\s-]+butadiene[\\s-]+rubber", "nbr"},
	    {"fluorosilicone[\\s-]+rubber", "fvmq"},
	    {"fluorsilikonkautschuk", "fvmq"},
	    {"fluorocarbon[\\s-]+rubber", "fkm"},
	    {"perfluorkautschuk", "ffkm"},
	    {"perfluoro[\\s-]+rubber", "ffkm"},
	    {"silikonkautschuk", "vmq"},
	    {"nitrilkautschuk", "nbr"},
	    {"silicone[\\s-]+rubber", "vmq"},
	    {"fluorkautschuk", "fkm"},
	    {"silikon", "vmq"},
	    {"viton", "fkm"}};
	static const duckdb_re2::RE2 pattern([] {
		std::string p = "(?i)" + Left() + "(";
		for (size_t i = 0; i < rules.size(); ++i) {
			if (i)
				p += '|';
			p += Classes(rules[i].first);
		}
		return p + ")" + Right();
	}());
	return Replace(text, pattern, [](const std::string &body, int) {
		for (auto &r : rules)
			if (duckdb_re2::RE2::FullMatch(body, duckdb_re2::RE2("(?i)" + Classes(r.first))))
				return r.second;
		return body;
	});
}
inline std::string Decimal(std::string s) {
	std::replace(s.begin(), s.end(), ',', '.');
	auto dot = s.find('.');
	auto whole = s.substr(0, dot);
	auto first = whole.find_first_not_of('0');
	whole = first == std::string::npos ? "0" : whole.substr(first);
	if (dot == std::string::npos)
		return whole;
	auto fraction = s.substr(dot + 1);
	while (!fraction.empty() && fraction.back() == '0')
		fraction.pop_back();
	return whole + (fraction.empty() ? "" : "." + fraction);
}
inline std::string Measures(const std::string &folded) {
	static const duckdb_re2::RE2 pattern(
	    Classes(R"(((?:(?:ø|Ø)\s*\d+(?:[.,]\d+)?|\d+(?:[.,]\d+)?(?:\s*(?:x|×)\s*\d+(?:[.,]\d+)?)+)\s*mm))" + Right() +
		        "|" + R"((?:^|[^\p{L}\p{N}_×xØø])((?:l[\s,]*)?\d+(?:[.,]\d+)?[\s,]*mm))" + Right()));
	static const duckdb_re2::RE2 number(Classes(R"(\d+(?:[.,]\d+)?)"));
	return Replace(Aliases(folded), pattern, [](const std::string &body, int slot) {
		if (slot == 1)
			return body;
		duckdb_re2::StringPiece value;
		number.Match(body, 0, body.size(), duckdb_re2::RE2::UNANCHORED, &value, 1);
		return Decimal(value.as_string()) + "mm";
	});
}
inline std::set<std::string> Codes(const std::string &original) {
	static const duckdb_re2::RE2 mask([] {
		std::vector<std::pair<std::string, bool>> rules = {
		    {R"((?:DN|PN)\s*\d+(?:[.,]\d+)?)", true},
		    {R"((?:L|D|B|H)\s*\d+(?:[.,]\d+)?\s*(?:mm|cm|m)?)", true},
		    {R"(\d+(?:[.,]\d+)?(?:\s*(?:x|×)\s*\d+(?:[.,]\d+)?)+(?:\s*mm)?)", false},
		    {R"(\d+(?:[.,]\d+)?\s*(?:mm|cm|m))", true},
		    {R"(1\.\d{4})", true},
		    {R"((?:GGG?|C|S)\d+)", true},
		    {R"mask(\d+(?:\s+\d+/\d+|/\d+)?(?:"|″))mask", false}};
		std::string p = "(?i)";
		for (size_t i = 0; i < rules.size(); ++i) {
			if (i)
				p += '|';
			p += Left() + "(" + Classes(rules[i].first) + ")" + (rules[i].second ? Right() : "");
		}
		return p;
	}());
	static const duckdb_re2::RE2 token(Left() + R"(([A-Za-z0-9]+(?:-[A-Za-z0-9]+)*))" + Right());
	static const duckdb_re2::RE2 lower("[a-z]"), alpha("[A-Za-z]"), digit("[0-9]"), upper("[A-Z]{5,12}");
	static const std::set<std::string> excluded = {"epdm", "nbr", "hnbr", "fkm", "ffkm", "vmq", "fvmq",
	                                               "ptfe", "epm", "mm",   "cm",  "kg",   "inch"};
	auto text = Replace(Aliases(original), mask, [](const std::string &, int) { return " "; });
	std::set<std::string> out;
	bool hasLower = duckdb_re2::RE2::PartialMatch(original, lower);
	Replace(text, token, [&](std::string t, int) {
		bool mixed = t.size() >= 3 && t.size() <= 24 && duckdb_re2::RE2::PartialMatch(t, alpha) &&
		             duckdb_re2::RE2::PartialMatch(t, digit);
		bool letters = hasLower && duckdb_re2::RE2::FullMatch(t, upper);
		for (auto &c : t)
			if (c >= 'A' && c <= 'Z')
				c += 32;
		if ((mixed || letters) && !excluded.count(t))
			out.insert(t);
		return t;
	});
	return out;
}
inline bool CodeConflict(const std::string &a, const std::string &b) {
	auto left = Codes(a), right = Codes(b);
	if (left.empty() || right.empty())
		return false;
	for (auto &t : left)
		if (right.count(t))
			return false;
	return true;
}
} // namespace material_v3
} // namespace text_match
} // namespace anofox
} // namespace duckdb
