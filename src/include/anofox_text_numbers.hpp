#pragma once
#include <set>
#include <string>

namespace duckdb {
namespace anofox {
namespace text_numbers {
using TokenSet = std::set<std::string>;
//! Typed numeric tokens, in lexical order. Frozen r4b numeric.py development rules.
//! Exact normalization for numeric captures from the shared NUMBER grammar.
std::string NormalizeNumber(std::string value);
TokenSet Tokens(const std::string &text);
//! Request-only penalty 1, catalogue-only penalty .25. Empty request scores zero.
double Tversky(const TokenSet &query, const TokenSet &document);
//! Empty union has agreement zero. Repeated mentions have no extra weight.
double Jaccard(const TokenSet &query, const TokenSet &document);
} // namespace text_numbers
} // namespace anofox
} // namespace duckdb
