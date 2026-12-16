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
	collect("unit", R"(\b(?:flat|apt|apartment|unit|wohnung|whg|suite)\.?\s*([0-9]+[a-z]?)\b)");
	auto street = text.substr(0, text.find(','));
	static const duckdb_re2::RE2 road(
	    R"((?:street|st\.?|road|rd\.?|lane|ln\.?|avenue|ave\.?|way|drive|dr\.?|close|platz|straße|strasse|str\.?|weg|ring|allee|gasse)\b)");
	if (duckdb_re2::RE2::PartialMatch(street, road)) {
		std::string house;
		if (duckdb_re2::RE2::PartialMatch(street, duckdb_re2::RE2(R"(^\s*([0-9]+[a-z]?)\b)"), &house) ||
		    duckdb_re2::RE2::PartialMatch(street, duckdb_re2::RE2(R"(\b([0-9]+[a-z]?)\s*$)"), &house))
			out["house_number"].insert(house);
	}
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
} // namespace text_match
} // namespace anofox
} // namespace duckdb
