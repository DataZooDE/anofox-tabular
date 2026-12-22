#include "catch.hpp"
#include "anofox_text_match_rules.hpp"
#include <cmath>
#include <limits>
#include <stdexcept>

using duckdb::anofox::text_match::FuzzyScore;
using duckdb::anofox::text_match::RecordWeight;

TEST_CASE("test/cpp/text_match fuzzy score formulas per kind", "[text-match]") {
    CHECK(FuzzyScore("company_name", .8, .5, .9) == .81);
    CHECK(std::abs(FuzzyScore("person_name", .8, .5, .9) - .83) < 1e-14);
    CHECK(std::abs(FuzzyScore("material_text", .8, .5, .9) - .8) < 1e-14);
    // The composite score clips the cosine to [0, 1]
    CHECK(FuzzyScore("free_text", -0.5, 1, 1) == 0);
    CHECK(FuzzyScore("address", 1.00001, 0, 0) == 1);
}

TEST_CASE("test/cpp/text_match record weights per kind", "[text-match]") {
    CHECK(RecordWeight("material_text") == .5);
    CHECK(RecordWeight("free_text") == .1);
    CHECK(RecordWeight("kind") == 0);
    CHECK(RecordWeight("identifier") == .1);
}

TEST_CASE("test/cpp/text_match rules reject unknown kinds and non-finite components", "[text-match]") {
    CHECK_THROWS_AS(RecordWeight("unknown"), std::invalid_argument);
    CHECK_THROWS_AS(FuzzyScore("free_text", std::numeric_limits<double>::quiet_NaN(), 0, 0), std::invalid_argument);
}
