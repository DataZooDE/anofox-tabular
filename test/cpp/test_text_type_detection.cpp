#include "catch.hpp"
#include "anofox_text_type_detection.hpp"

using duckdb::anofox::text_types::Denominator;
using duckdb::anofox::text_types::MatchCase;
using duckdb::anofox::text_types::Share;

TEST_CASE("test/cpp/text_types share honours the denominator policy", "[text-match]") {
    REQUIRE(Share(15, 20, 5, Denominator::ALL_NONMISSING) == .75);
    REQUIRE(Share(15, 20, 5, Denominator::ELIGIBLE) == 1.0);
    REQUIRE(Share(0, 5, 5, Denominator::ELIGIBLE) == 0.0);
}

TEST_CASE("test/cpp/text_types match expression honours the denominator policy", "[text-match]") {
    REQUIRE(MatchCase("valid", "veto", Denominator::ELIGIBLE) ==
            "CASE WHEN veto THEN NULL WHEN valid THEN 1.0 ELSE 0.0 END");
    REQUIRE(MatchCase("valid", "veto", Denominator::ALL_NONMISSING) ==
            "CASE WHEN veto THEN 0.0 WHEN valid THEN 1.0 ELSE 0.0 END");
}
