#pragma once

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace duckdb {
namespace anofox {
namespace text_match {

//! Owner-frozen typed-match-dev-3 formulas. Cosine diagnostics retain the raw
//! value; only the composite score clips it. Vetoes and validation are applied
//! by the shared scorer before these formulas are used.
inline double FuzzyScore(const std::string &kind, double cosine, double jaroWinkler, double mongeElkan) {
    if (!std::isfinite(cosine) || !std::isfinite(jaroWinkler) || !std::isfinite(mongeElkan)) {
        throw std::invalid_argument("text_match_score: non-finite similarity component");
    }
    const auto clipped = std::max(0.0, std::min(1.0, cosine));
    if (kind == "company_name") {
        return .50 * clipped + .10 * jaroWinkler + .40 * mongeElkan;
    }
    if (kind == "person_name") {
        return .70 * clipped + .30 * mongeElkan;
    }
    if (kind == "material_text") {
        return .60 * clipped + .10 * jaroWinkler + .30 * mongeElkan;
    }
    if (kind == "address" || kind == "free_text") {
        return clipped;
    }
    throw std::invalid_argument("text_match_score: expected a fuzzy kind");
}

//! KIND is a constraint and must never enter comparison counts or denominators.
//! Material/free-text weights include the owner's 2026-12-16 addendum.
inline double RecordWeight(const std::string &kind) {
    if (kind == "person_name" || kind == "material_text") {
        return .50;
    }
    if (kind == "company_name") {
        return .30;
    }
    if (kind == "kind") {
        return 0;
    }
    if (kind == "address" || kind == "free_text" || kind == "email" || kind == "phone" || kind == "vat" ||
        kind == "iban" || kind == "number" || kind == "date" || kind == "money" || kind == "identifier") {
        return .10;
    }
    throw std::invalid_argument("text_match_records: unresolved or unknown kind has no aggregation weight");
}

} // namespace text_match
} // namespace anofox
} // namespace duckdb
