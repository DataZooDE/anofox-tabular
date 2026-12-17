#pragma once
#include "anofox_text_match_material.hpp"
namespace duckdb {
namespace anofox {
namespace text_match {
// Conservative GB/DE explicit evidence grammar frozen in rules16.py.
inline Attributes ExplicitAddress(const std::string &text) {
	Attributes out;
	auto collect = [&](const char *key, const std::string &pattern) {
		duckdb_re2::RE2 re(pattern);
		duckdb_re2::StringPiece input(text);
		std::string value;
		if (duckdb_re2::RE2::FindAndConsume(&input, re, &value))
			out[key].insert(value);
	};
	collect("country", R"((?:,|\s)\s*(gb|de)\s*$)");
	collect("unit", R"(\b(?:flat|apt|apartment|unit|wohnung|whg|suite|app|og|eg)\.?\s*([0-9]+[a-z]?)\b)");
	auto street = text.substr(0, text.find(','));
	static const duckdb_re2::RE2 road(
	    R"((?:street|st\.?|road|rd\.?|lane|ln\.?|avenue|ave\.?|way|drive|dr\.?|close|platz|straße|strasse|str\.?|weg|ring|allee|gasse)\b)");
	if (duckdb_re2::RE2::PartialMatch(street, road)) {
		std::string house;
		if (duckdb_re2::RE2::PartialMatch(street, duckdb_re2::RE2(R"(^\s*([0-9]+[a-z]?)\b)"), &house) ||
		    duckdb_re2::RE2::PartialMatch(street, duckdb_re2::RE2(R"(\b([0-9]+[a-z]?)\s*$)"), &house))
			out["house_number"].insert(house);
	}

    if (out.count("house_number")) {
        auto canonicalStreet = street;
        duckdb_re2::RE2::GlobalReplace(&canonicalStreet, duckdb_re2::RE2(R"(^\s*[0-9]+[a-z]?\s+|\s+[0-9]+[a-z]?\s*$)"), "");
        duckdb_re2::RE2::GlobalReplace(&canonicalStreet, duckdb_re2::RE2(R"(\bst\.?\b)"), "street");
        duckdb_re2::RE2::GlobalReplace(&canonicalStreet, duckdb_re2::RE2(R"(\.)"), "");
        duckdb_re2::RE2::GlobalReplace(&canonicalStreet, duckdb_re2::RE2(R"(\s+)"), " ");
        duckdb_re2::RE2::GlobalReplace(&canonicalStreet, duckdb_re2::RE2(R"(^\s+|\s+$)"), "");
        out["_street"] = {canonicalStreet};
        if (!out.count("unit"))
            collect("unit", R"(^[^,]+,\s*([0-9]{1,4}[a-z]?)\s*,)");
    }
    std::string floor;
    if (duckdb_re2::RE2::PartialMatch(text, duckdb_re2::RE2(R"(\b([0-9]+)\.?\s*og\b)"), &floor) ||
        duckdb_re2::RE2::PartialMatch(text, duckdb_re2::RE2(R"(\bog\.?\s*([0-9]+)\b)"), &floor))
        out["unit"] = {"floor:" + floor};
    else if (!out.count("unit") && duckdb_re2::RE2::PartialMatch(text, duckdb_re2::RE2(R"(\beg\b)")))
        out["unit"] = {"floor:0"};
	if (out["country"].count("gb"))
		collect("postcode", R"(\b([a-z]{1,2}[0-9][a-z0-9]?\s*[0-9][a-z]{2})\b)");
	if (out["country"].count("de"))
		collect("postcode", R"(\b([0-9]{5})\b)");
	collect("level", R"(\b(?:floor|level|stock)\s*([0-9]+)\b)");
	collect("entrance", R"(\b(?:entrance|eingang)\s*([a-z0-9]+)\b)");
	collect("staircase", R"(\b(?:staircase|stiege)\s*([a-z0-9]+)\b)");
    if (out.count("postcode")) {
        auto value = *out["postcode"].begin();
        duckdb_re2::RE2::GlobalReplace(&value, duckdb_re2::RE2("\\s"), "");
        out["postcode"] = {value};
    }
	out.erase("country");
	return out;
}

inline bool CorroboratedUnit(const Attributes &a, const Attributes &b) {
    for (auto key : {"_street", "house_number", "postcode"}) {
        auto x = a.find(key), y = b.find(key);
        if (x == a.end() || y == b.end() || x->second.size() != 1 ||
            y->second.size() != 1 || x->second != y->second)
            return false;
    }
    return true;
}
} // namespace text_match
} // namespace anofox
} // namespace duckdb
