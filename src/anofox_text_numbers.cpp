#include "anofox_text_numbers.hpp"
#include "anofox_text_embed.hpp"
#include <string_view>
#include <algorithm>
#include <functional>
#include <map>
#include "re2/re2.h"
#include "utf8proc.hpp"
#include <array>
#include <memory>
#include <stdexcept>

namespace duckdb {
namespace anofox {
namespace text_numbers {
namespace {
// Every supported factor is a power of ten. Move the decimal point in strings:
// no floating-point rounding, fixed-width integer overflow, or locale dependence.
std::string Number(std::string value, int exponent = 0) {
	auto point = value.find_first_of(".,");
	auto decimals = point == std::string::npos ? 0 : int(value.size() - point - 1);
	if (point != std::string::npos)
		value.erase(point, 1);
	auto scale = decimals - exponent;
	if (scale < 0) {
		value.append(-scale, '0');
		scale = 0;
	}
	if (value.size() <= size_t(scale))
		value.insert(0, size_t(scale) + 1 - value.size(), '0');
	if (scale)
		value.insert(value.size() - scale, ".");
	auto first = value.find_first_not_of('0');
	if (first == std::string::npos)
		return "0";
	if (value[first] == '.')
		--first;
	value.erase(0, first);
	if (scale) {
		while (value.back() == '0')
			value.pop_back();
		if (value.back() == '.')
			value.pop_back();
	}
	return value;
}
const std::map<std::string, int> NPS_DN = {
    {"1/8", 6},  {"1/4", 8},    {"3/8", 10}, {"1/2", 15},   {"3/4", 20}, {"1", 25},   {"1 1/4", 32}, {"1 1/2", 40},
    {"2", 50},   {"2 1/2", 65}, {"3", 80},   {"3 1/2", 90}, {"4", 100},  {"5", 125},  {"6", 150},    {"8", 200},
    {"10", 250}, {"12", 300},   {"14", 350}, {"16", 400},   {"18", 450}, {"20", 500}, {"22", 550},   {"24", 600}};
struct Unit {
	std::string type;
	int exponent;
};
const std::map<std::string, Unit> UNITS = {{"mm", {"length", 0}},   {"cm", {"length", 1}},    {"m", {"length", 3}},
                                           {"w", {"power", 0}},     {"kw", {"power", 3}},     {"v", {"voltage", 0}},
                                           {"kv", {"voltage", 3}},  {"bar", {"pressure", 0}}, {"kpa", {"pressure", -2}},
                                           {"mpa", {"pressure", 1}}};
const std::string NUM = R"(\d+(?:[.,]\d+)?)";
using Match = std::array<std::string, 3>;
using duckdb_re2::RE2;
using duckdb_re2::StringPiece;
struct Rule {
	// Unique ownership avoids interposing DuckDB's shared_ptr<RE2> control-block
	// implementation when the runner links both static and shared RE2 copies.
	std::unique_ptr<RE2> pattern;
	std::function<std::string(const Match &)> parse;
	Rule(const std::string &expression, std::function<std::string(const Match &)> parser)
	    : pattern(std::make_unique<RE2>(expression)), parse(std::move(parser)) {
		if (!pattern->ok())
			throw std::logic_error("text_numbers: invalid normalization rule");
	}
};
const std::array<Rule, 9> &Rules() {
	static const std::array<Rule, 9> rules = {{
	    {std::string(R"(\bnps\s*(\d+(?:\s+\d+/\d+|/\d+)?)\s*(?:inch|in\b|["″])?)"),
		 [](const Match &m) {
		     auto found = NPS_DN.find(m[1]);
		     return found == NPS_DN.end() ? std::string() : "dn:" + std::to_string(found->second);
	     }},
	    {std::string(R"(\bdn[\s-]*()" + NUM + R"()\b)"), [](const Match &m) { return "dn:" + Number(m[1]); }},
	    {std::string(R"(\bpn[\s-]*()" + NUM + R"()\b)"), [](const Match &m) { return "pressure:" + Number(m[1]); }},
	    {std::string(R"(\b(?:)" + NUM + R"(\s*x\s*){1,3})" + NUM + R"(\s*(mm|cm|m)\b)"),
		 [](const Match &m) {
		     static const RE2 numbers(NUM);
		     const auto &text = m[0];
		     std::string result = "tuple:length:";
		     StringPiece capture;
		     size_t offset = 0;
		     while (numbers.Match(text, offset, text.size(), RE2::UNANCHORED, &capture, 1)) {
			     if (result.back() != ':')
				     result += ',';
			     result += Number(capture.as_string(), UNITS.at(m[1]).exponent);
			     offset = size_t(capture.data() - text.data()) + capture.size();
		     }
		     return result;
	     }},
	    {std::string(R"(\b(din|iso|en)\s*[- ]?\s*(\d+(?:[-:]\d+)*)\b)"),
		 [](const Match &m) { return "standard:" + m[1] + ":" + m[2]; }},
	    {std::string(R"(\b(\d{3,}-[a-z0-9]*[a-z][a-z0-9]*)\b)"), [](const Match &m) { return "code:" + m[1]; }},
	    {std::string(R"(\b()" + NUM + R"()\s*(kw|kv|kpa|mpa|bar|mm|cm|w|v|m)\b)"),
		 [](const Match &m) {
		     auto &unit = UNITS.at(m[2]);
		     return unit.type + ":" + Number(m[1], unit.exponent);
	     }},
	    {std::string(R"(\b(\d+)\s*-?\s*(?:pole|polig|poles)\b)"),
		 [](const Match &m) { return "poles:" + Number(m[1]); }},
	    {std::string(R"(\b([a-z]{1,3})(\d+(?:[.,]\d+)?)\b)"),
		 [](const Match &m) { return "code:" + m[1] + ":" + Number(m[2]); }}}};
	return rules;
}
} // namespace
std::string NormalizeNumber(std::string value) { return Number(std::move(value)); }
TokenSet Tokens(const std::string &input) {
	size_t bytes = std::min(input.size(), text_embed::MAX_INPUT_BYTES);
	if (bytes < input.size())
		while (bytes && (static_cast<unsigned char>(input[bytes]) & 0xC0) == 0x80)
			--bytes;
	const std::string_view text(input.data(), bytes);
	std::string normalized;
	for (size_t i = 0; i < text.size(); ++i) {
		if (text.compare(i, 2, "×") == 0) {
			normalized += 'x';
			++i;
		} else if (static_cast<unsigned char>(text[i]) >= 128) {
			utf8proc_int32_t cp;
			auto count =
			    utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(text.data() + i), text.size() - i, &cp);
			if (count <= 0) {
				normalized += text[i];
				continue;
			}
			const auto category = utf8proc_category(cp);
			// RE2's word boundaries are ASCII. Mask Unicode alphanumerics as word
			// characters so a numeric field cannot begin/end inside a Unicode word.
			// Non-ASCII digits themselves remain unsupported by the frozen rules.
			if ((category >= UTF8PROC_CATEGORY_LU && category <= UTF8PROC_CATEGORY_LO) ||
			    (category >= UTF8PROC_CATEGORY_ND && category <= UTF8PROC_CATEGORY_NO)) {
				normalized.append(count, '_');
			} else if (category == UTF8PROC_CATEGORY_ZS || category == UTF8PROC_CATEGORY_ZL ||
			           category == UTF8PROC_CATEGORY_ZP || cp == 0x85) {
				// Python accepts Unicode whitespace, but its NPS lookup requires a
				// literal ASCII space in mixed fractions: a tab preserves that distinction.
				normalized.append(count, '\t');
			} else {
				normalized.append(text, i, count);
			}
			i += count - 1;
		} else if (text[i] == '\v' || (text[i] >= '\x1c' && text[i] <= '\x1f')) {
			normalized += '\t'; // Python's additional ASCII whitespace characters.
		} else
			normalized += text[i] >= 'A' && text[i] <= 'Z' ? char(text[i] + ('a' - 'A')) : text[i];
	}
	TokenSet result;
	std::map<size_t, size_t> used;
	for (const auto &rule : Rules()) {
		std::array<StringPiece, 3> captures;
		size_t offset = 0;
		while (rule.pattern->Match(normalized, offset, normalized.size(), RE2::UNANCHORED, captures.data(),
		                           int(captures.size()))) {
			const auto begin = size_t(captures[0].data() - normalized.data());
			const auto finish = begin + captures[0].size();
			offset = finish;
			auto next = used.lower_bound(begin);
			if ((next != used.end() && next->first < finish) ||
			    (next != used.begin() && std::prev(next)->second > begin))
				continue;
			Match match;
			for (size_t i = 0; i < match.size(); ++i)
				match[i] = captures[i].as_string();
			auto token = rule.parse(match);
			if (!token.empty()) {
				result.insert(std::move(token));
				used.emplace(begin, finish);
			}
		}
	}
	return result;
}
static size_t IntersectionSize(const TokenSet &query, const TokenSet &document) {
	size_t intersection = 0;
	auto a = query.begin(), b = document.begin();
	while (a != query.end() && b != document.end()) {
		if (*a < *b)
			++a;
		else if (*b < *a)
			++b;
		else {
			++intersection;
			++a;
			++b;
		}
	}
	return intersection;
}
double Tversky(const TokenSet &query, const TokenSet &document) {
	if (query.empty())
		return 0;
	const auto intersection = IntersectionSize(query, document);
	return double(intersection) / (query.size() + 0.25 * (document.size() - intersection));
}
double Jaccard(const TokenSet &query, const TokenSet &document) {
	const auto intersection = IntersectionSize(query, document);
	const auto denominator = query.size() + document.size() - intersection;
	return denominator ? double(intersection) / denominator : 0;
}
} // namespace text_numbers
} // namespace anofox
} // namespace duckdb
