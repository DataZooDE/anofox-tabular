#include "anofox_text_match_rules.hpp"
#include <cassert>
#include <cmath>
#include <limits>

int main() {
    using namespace duckdb::anofox::text_match;
    assert(FuzzyScore("company_name", .8, .5, .9) == .81);
    assert(std::abs(FuzzyScore("person_name", .8, .5, .9) - .83) < 1e-14);
    assert(std::abs(FuzzyScore("material_text", .8, .5, .9) - .8) < 1e-14);
    assert(FuzzyScore("free_text", -0.5, 1, 1) == 0);
    assert(FuzzyScore("address", 1.00001, 0, 0) == 1);
    assert(RecordWeight("material_text") == .5);
    assert(RecordWeight("free_text") == .1);
    assert(RecordWeight("kind") == 0);
    assert(RecordWeight("identifier") == .1);
    bool rejected = false;
    try { RecordWeight("unknown"); } catch (const std::invalid_argument &) { rejected = true; }
    assert(rejected);
    rejected = false;
    try { FuzzyScore("free_text", std::numeric_limits<double>::quiet_NaN(), 0, 0); }
    catch (const std::invalid_argument &) { rejected = true; }
    assert(rejected);
}
