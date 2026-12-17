#pragma once
#include <string>
#include <vector>
#include <set>
#include <utility>
#include <algorithm>
namespace duckdb {
namespace anofox {
namespace text_match {
// Frozen development vocabulary from tools/export_text/granite/scoring_rules.py.
// Generic business words deliberately remain in all matching operands.
inline const std::set<std::string> &LegalTokens() {
	static const std::set<std::string> tokens = {"gmbh",
	                                             "co",
	                                             "kg",
	                                             "ag",
	                                             "mbh",
	                                             "und",
	                                             "gesellschaft",
	                                             "für",
	                                             "haftung",
	                                             "beschränkter",
	                                             "mit",
	                                             "se",
	                                             "ug",
	                                             "haftungsbeschränkt",
	                                             "e",
	                                             "v",
	                                             "k",
	                                             "gbr",
	                                             "ohg",
	                                             "llc",
	                                             "llp",
	                                             "plc",
	                                             "ltd",
	                                             "inc"};
	return tokens;
}
// Frozen GENERIC_TOKENS from tools/export_text/granite/scoring_rules.py.
inline const std::set<std::string> &CompanyGenericTokens() {
    static const std::set<std::string> tokens = {"a","an","and","at","beratung","bv","companies","company","consulting","corp","corporation","das","de","dem","den","der","des","die","dienstleistungen","for","global","group","gruppe","handel","holding","holdings","in","inc","incorporated","industrial","industrie","industries","international","investment","investments","limited","llc","llp","ltd","management","national","nv","of","on","plc","sa","sarl","service","services","solutions","the","to","trading","vermögensverwaltung","verwaltung","von","zu","zum","zur"};
    return tokens;
}
inline std::vector<std::string> ExpandLegal(const std::vector<std::string> &words) {
	using Words = std::vector<std::string>;
	static const std::vector<std::pair<Words, Words>> phrases = {{{"gesellschaft", "bürgerlichen", "rechts"}, {"gbr"}},
	                                                             {{"limited", "liability", "company"}, {"llc"}},
	                                                             {{"limited", "liability", "partnership"}, {"llp"}},
	                                                             {{"public", "limited", "company"}, {"plc"}},
	                                                             {{"eingetragener", "kaufmann"}, {"e", "k"}},
	                                                             {{"eingetragener", "verein"}, {"e", "v"}},
	                                                             {{"offene", "handelsgesellschaft"}, {"ohg"}},
	                                                             {{"societas", "europaea"}, {"se"}},
	                                                             {{"aktiengesellschaft"}, {"ag"}},
	                                                             {{"incorporated"}, {"inc"}},
	                                                             {{"kommanditgesellschaft"}, {"kg"}},
	                                                             {{"limited"}, {"ltd"}},
	                                                             {{"unternehmergesellschaft"}, {"ug"}}};
	Words out;
	for (size_t i = 0; i < words.size();) {
		bool matched = false;
		for (const auto &phrase : phrases) {
			if (i + phrase.first.size() <= words.size() &&
			    std::equal(phrase.first.begin(), phrase.first.end(), words.begin() + i)) {
				out.insert(out.end(), phrase.second.begin(), phrase.second.end());
				i += phrase.first.size();
				matched = true;
				break;
			}
		}
		if (!matched)
			out.push_back(words[i++]);
	}
	return out;
}
} // namespace text_match
} // namespace anofox
} // namespace duckdb
