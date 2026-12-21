#pragma once
#include "anofox_text_numbers.hpp"
#include "re2/re2.h"
#include <cctype>
#include <map>
#include <vector>
#include <algorithm>
#include <set>
#include <string>
namespace duckdb {
namespace anofox {
namespace text_match {
using Attributes = std::map<std::string, std::set<std::string>>;
// Frozen explicit attribute grammar from bench/text/match-v3/rules16.py.
inline Attributes MaterialAttributes(std::string text) {
	duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2("×"), "x");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bhydrogenated[\s-]+nitrile[\s-]+butadiene[\s-]+rubber\b)"), "hnbr");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bhydrierter[\s-]+nitrilkautschuk\b)"), "hnbr");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bethylen[\s-]+propylen[\s-]+dien[\s-]+kautschuk\b)"), "epdm");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bethylene[\s-]+propylene[\s-]+diene[\s-]+rubber\b)"), "epdm");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bethylene[\s-]+propylene\b)"), "epdm");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bethylen[\s-]+propylen\b)"), "epdm");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bmethyl[\s-]+vinyl[\s-]+silicone[\s-]+rubber\b)"), "vmq");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bnitrile[\s-]+butadiene[\s-]+rubber\b)"), "nbr");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bfluorosilicone[\s-]+rubber\b)"), "fvmq");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bfluorsilikonkautschuk\b)"), "fvmq");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bfluorocarbon[\s-]+rubber\b)"), "fkm");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bperfluoro[\s-]+rubber\b)"), "ffkm");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bperfluorkautschuk\b)"), "ffkm");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bnitrilkautschuk\b)"), "nbr");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bfluorkautschuk\b)"), "fkm");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bpolytetrafluoroethylene\b)"), "ptfe");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bpolytetrafluorethylen\b)"), "ptfe");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bsilicone[\s-]+rubber\b)"), "vmq");
    duckdb_re2::RE2::GlobalReplace(&text, duckdb_re2::RE2(R"(\bsilikonkautschuk\b)"), "vmq");
	struct Rule {
		const char *key;
		const char *pattern;
		bool number;
	};
	static const Rule rules[] = {{"dn", R"(\bdn[\s,:=-]*([0-9]+(?:[.,][0-9]+)?)\b)", true},
	                             {"pn", R"(\bpn[\s,:=-]*([0-9]+(?:[.,][0-9]+)?)\b)", true},
	                             {"mm", R"((?:^|[^\p{L}\p{N}_])(?:l[\s,:=-]*)?([0-9]+(?:[.,][0-9]+)?(?:\s*x\s*[0-9]+(?:[.,][0-9]+)?)*)[\s,]*mm(?:$|[^\p{L}\p{N}_]))", false},
	                             {"diameter", R"((?:\bd[\s,]*|ø[\s,:=-]*)([0-9]+)\b)", false},
	                             {"dimensions", R"(\b([0-9]+(?:[.,][0-9]+)?\s*x\s*[0-9]+(?:[.,][0-9]+)?)\b)", false},
                                 {"inch", R"inch(\b([0-9]+\s+[0-9]+/[0-9]+|[0-9]+/[0-9]+|[0-9]+(?:[.,][0-9]+)?)\s*(?:"|″|′′))inch", false},
                                 {"grade", R"(\b(1\.[0-9]{4}|gg[0-9]+)\b)", false},
	                             {"rubber", R"(\b(nbr|fkm|viton|epdm|vmq|fvmq|ptfe|silicone|silikon|silikonkautschuk|hnbr|ffkm)\s*[0-9]*)", false},
	                             {"hardness", R"(\b(?:nbr|fkm|viton|epdm|vmq|fvmq|ptfe|silicone|silikon|silikonkautschuk|hnbr|ffkm)\s*([0-9]+)\b)", false},
	                             {"kw", R"(\b([0-9]+(?:[.,][0-9]+)?)[\s,]*kw\b)", true},
	                             {"voltage", R"(\b([0-9]+(?:[.,][0-9]+)?[\s,]*(?:v[\s,]*(?:ac|dc)|vac|vdc))\b)", false},
	                             {"blades", R"(\bz\s*([0-9]+)\b)", false},
	                             {"efficiency", R"(\bie\s*([0-9]+)\b)", false},
	                             {"poles", R"(\b([0-9]+)\s*(?:polig|pole|pol|poles)\b)", false}};
	Attributes out;
	for (auto &rule : rules) {
		duckdb_re2::RE2 pattern(rule.pattern);
		duckdb_re2::StringPiece input(text);
		std::string value;
		while (duckdb_re2::RE2::FindAndConsume(&input, pattern, &value)) {
			if (std::string(rule.key) == "inch" && value.find('/') == std::string::npos) value = text_numbers::NormalizeNumber(value);
            if (rule.number)
				value = text_numbers::NormalizeNumber(value);
			if (std::string(rule.key) == "voltage") {
				auto vpos = value.find('v');
				if (vpos != std::string::npos) {
					std::string num = value.substr(0, vpos);
					while (!num.empty() &&
					       (std::isspace(static_cast<unsigned char>(num.back())) || num.back() == ',')) {
						num.pop_back();
					}
					std::string unit = value.substr(vpos);
					unit.erase(std::remove_if(unit.begin(), unit.end(),
					                          [](unsigned char c) { return std::isspace(c) || c == ','; }),
					           unit.end());
					value = text_numbers::NormalizeNumber(num) + unit;
				}
			}
			if (std::string(rule.key) == "rubber" && value == "viton")
				value = "fkm";
			if (std::string(rule.key) == "rubber" && (value == "silicone" || value == "silikon" || value == "silikonkautschuk"))
                value = "vmq";
            if (std::string(rule.key) == "mm" || std::string(rule.key) == "dimensions") {
				std::string canonical;
				size_t begin = 0;
				do {
					auto end = value.find('x', begin);
					auto part = value.substr(begin, end == std::string::npos ? end : end - begin);
					part.erase(std::remove_if(part.begin(), part.end(), [](char c) { return c == ' ' || c == '\t'; }),
					           part.end());
					if (!canonical.empty())
						canonical += 'x';
					canonical += text_numbers::NormalizeNumber(part);
					if (end == std::string::npos)
						break;
					begin = end + 1;
				} while (true);
				value = std::move(canonical);
			}
			out[rule.key].insert(value);
		}
	}
	return out;
}
inline std::vector<std::string> MaterialConflicts(const Attributes &a, const Attributes &b) {
	std::vector<std::string> result;
	for (auto &attribute : a) {
		auto other = b.find(attribute.first);
		if (other != b.end() && attribute.second.size() == 1 && other->second.size() == 1 &&
		    attribute.second != other->second)
			result.push_back("attribute_conflict:" + attribute.first);
	}
	return result;
}
} // namespace text_match
} // namespace anofox
} // namespace duckdb
