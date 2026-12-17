#include "anofox_text_type_detection.hpp"
#include <cassert>
int main() {
    using namespace duckdb::anofox::text_types;
    assert(Share(15, 20, 5, Denominator::ALL_NONMISSING) == .75);
    assert(Share(15, 20, 5, Denominator::ELIGIBLE) == 1.0);
    assert(Share(0, 5, 5, Denominator::ELIGIBLE) == 0.0);
    assert(MatchCase("valid", "veto", Denominator::ELIGIBLE) ==
           "CASE WHEN veto THEN NULL WHEN valid THEN 1.0 ELSE 0.0 END");
    assert(MatchCase("valid", "veto", Denominator::ALL_NONMISSING) ==
           "CASE WHEN veto THEN 0.0 WHEN valid THEN 1.0 ELSE 0.0 END");
}
