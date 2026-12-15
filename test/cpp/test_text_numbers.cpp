#include "catch.hpp"
#include "anofox_text_numbers.hpp"
#include "anofox_text_catalogue_score.hpp"
#include <limits>
#include "duckdb/common/re2_regex.hpp"
#include <fstream>
#include <iomanip>
#include <sstream>
#ifndef ANOFOX_TEXT_NUMBERS_GOLDEN
#define ANOFOX_TEXT_NUMBERS_GOLDEN "test/data/text_numbers/development.golden"
#endif
using namespace duckdb::anofox::text_numbers;

TEST_CASE("test/cpp/text_numbers_rules", "[text-numbers]") {
	CHECK(Tokens("DN-025.00 PN 16,0") == TokenSet {"dn:25", "pressure:16"});
	CHECK(Tokens("2,50 kW 2500 W 0.4 kV 400V") == TokenSet {"power:2500", "voltage:400"});
	CHECK(Tokens("0,00010 m 0.01cm 0,1mm") == TokenSet {"length:0.1"});
	CHECK(Tokens("1.6 MPa 1600kPa 16bar PN16") == TokenSet {"pressure:16"});
	CHECK(Tokens("2 × 3,50 x 4 cm") == TokenSet {"tuple:length:20,35,40"});
	CHECK(Tokens("1x2x3x4 mm 4 x 3 x 2 x 1mm") == TokenSet {"tuple:length:1,2,3,4", "tuple:length:4,3,2,1"});
	CHECK(Tokens("DIN-001:2 ISO 4017 EN 10216-2") ==
	      TokenSet {"standard:din:001:2", "standard:iso:4017", "standard:en:10216-2"});
	CHECK(Tokens("6205-2RS 6205-ZZ 2026-12-10") == TokenSet {"code:6205-2rs", "code:6205-zz"});
	CHECK(Tokens("4-pole 4 poles 04polig B03 S1 abc2,500") ==
	      TokenSet {"poles:4", "code:b:3", "code:s:1", "code:abc:2.5"});
	CHECK(Tokens("DN32 PN16 ISO4017 10x20mm NPS 1/2 inch") ==
	      TokenSet {"dn:32", "pressure:16", "standard:iso:4017", "tuple:length:10,20", "dn:15"});
	CHECK(Tokens("quantity 73 position 4 2026-12-10 1/2 inch 24\" ABCD3") == TokenSet {});
	// Unsupported notation is not generalized: retain numeric.py's partial matches.
	CHECK(Tokens("1e3 W 1-2mm 1,000W") == TokenSet {"length:2", "power:1"});
	CHECK(Tokens("NPS 7 NPS 1  1/4") == TokenSet {}); // fixed literal table, including mixed-fraction spacing
	CHECK(Tokens("1mm x 2cm") == TokenSet {"length:1", "length:20"});
	CHECK(Jaccard({}, {}) == 0);
	CHECK(Jaccard({"dn:25"}, {}) == 0);
	CHECK(Jaccard({"dn:25", "pressure:16"}, {"dn:25", "power:100"}) == Approx(1.0 / 3));
	CHECK(Jaccard(Tokens("DN25 DN25"), Tokens("NPS 1")) == 1);
}
TEST_CASE("test/cpp/text_numbers_nps", "[text-numbers]") {
	const std::pair<const char *, int> table[] = {
	    {"1/8", 6},  {"1/4", 8},    {"3/8", 10}, {"1/2", 15},   {"3/4", 20}, {"1", 25},   {"1 1/4", 32}, {"1 1/2", 40},
	    {"2", 50},   {"2 1/2", 65}, {"3", 80},   {"3 1/2", 90}, {"4", 100},  {"5", 125},  {"6", 150},    {"8", 200},
	    {"10", 250}, {"12", 300},   {"14", 350}, {"16", 400},   {"18", 450}, {"20", 500}, {"22", 550},   {"24", 600}};
	for (const auto &entry : table) {
		INFO(entry.first);
		CHECK(Tokens(std::string("NPS ") + entry.first + " inch") == TokenSet {"dn:" + std::to_string(entry.second)});
		CHECK(Tokens(std::string("nps") + entry.first + "″") == TokenSet {"dn:" + std::to_string(entry.second)});
	}
}
TEST_CASE("test/cpp/text_numbers_python_parity", "[text-numbers]") {
	std::ifstream in(ANOFOX_TEXT_NUMBERS_GOLDEN);
	REQUIRE(in.good());
	size_t records = 0;
	std::string id, text, expected;
	while (in >> std::quoted(id) >> std::quoted(text) >> std::quoted(expected)) {
		INFO(id);
		INFO(text);
		TokenSet gold;
		std::istringstream tokens(expected);
		std::string token;
		while (std::getline(tokens, token, '|'))
			gold.insert(token);
		CHECK(Tokens(text) == gold);
		++records;
	}
	REQUIRE(in.eof());
	CHECK(records == 5400);
}

TEST_CASE("test/cpp/text_numbers_long_input", "[text-numbers]") {
	// Long free text must not exhaust the regex engine's stack.
	CHECK(Tokens(std::string(65536, '9') + " unlabelled") == TokenSet {});
	CHECK(Tokens(std::string(65536, 'a') + " DN25") == TokenSet {});
	CHECK(Tokens("DN٢٥ ٢٥mm") == TokenSet {});
	CHECK(Tokens("M10ä äDN25 4 polig PN 16 25 mm NPS 1 1/4") == TokenSet {"poles:4", "pressure:16", "length:25"});
}

TEST_CASE("test/cpp/text_numbers_tversky", "[text-numbers]") {
	const auto q = Tokens("DN32");
	CHECK(Tversky(q, Tokens("DN32 PN16 S1")) == Approx(2.0 / 3));
	CHECK(Tversky(q, Tokens("DN32 PN16")) == Approx(0.8));
	CHECK(Tversky(q, Tokens("DN40 PN16")) == 0);
	CHECK(Tversky({}, Tokens("DN32")) == 0);
	CHECK(Tversky(q, {}) == 0);
	CHECK(Tversky(Tokens("DN32 DN32"), q) == 1);
	CHECK(0.8 + 0.75 * Tversky(q, Tokens("DN32 PN16 S1")) == Approx(1.3));
	// Identical cosine supplied to both candidates isolates a genuine ranking flip.
	const auto request = Tokens("DN32 PN16");
	const auto correct = Tokens("DN32 PN16 S1 400V 2kW");
	const auto wrong = Tokens("DN32");
	CHECK(Jaccard(request, correct) < Jaccard(request, wrong));
	CHECK(Tversky(request, correct) == Approx(8.0 / 11));
	CHECK(Tversky(request, wrong) == Approx(0.5));
	CHECK(0.8 + 0.75 * Tversky(request, correct) > 0.8 + 0.75 * Tversky(request, wrong));
	// Missing query fields cost 1; catalogue-only fields cost .25 (asymmetric).
	CHECK(Tversky(Tokens("DN32 PN16"), Tokens("DN32 S1")) == Approx(1.0 / 2.25));
}

// The runner links both extension internals and DuckDB's shared library. Keep
// their RE2 ownership separate: DuckDB's Regex constructor lives in the library.
TEST_CASE("test/cpp/text_numbers_regex_lifetime", "[text-numbers][regex-lifetime]") {
	CHECK(Tokens("DN32") == TokenSet {"dn:32"});
	duckdb_re2::Regex regex("DN[0-9]+");
	CHECK(duckdb_re2::RegexMatch("DN32", regex));
}

TEST_CASE("test/cpp/text_numbers_byte_cap", "[text-numbers][catalogue-review]") {
    CHECK(Tokens("DN32 " + std::string(65531, ' ') + " PN16") == TokenSet {"dn:32"});
    CHECK(Tokens(std::string(65532, ' ') + "DN32") == TokenSet {"dn:32"});
    CHECK(Tokens(std::string(65535, ' ') + "× DN50") == TokenSet {});
}

TEST_CASE("test/cpp/text_catalogue_dot_score", "[catalogue-review]") {
    using duckdb::anofox::CatalogueDotScore;
    CHECK(CatalogueDotScore({0, 0}, {1, 0}) == 0);
    CHECK(CatalogueDotScore({std::numeric_limits<float>::quiet_NaN(), 0}, {1, 0}) == 0);
    CHECK(CatalogueDotScore({std::numeric_limits<float>::infinity(), 0}, {1, 0}) == 0);
    CHECK(CatalogueDotScore({0.6f, 0.8f}, {1, 0}) == Approx(0.6));
    CHECK(CatalogueDotScore({1.000001f}, {1}) == 1);
    CHECK(CatalogueDotScore({-1.000001f}, {1}) == -1);
    CHECK(CatalogueDotScore({1, 0}, {-1, 0}) == -1);
}
