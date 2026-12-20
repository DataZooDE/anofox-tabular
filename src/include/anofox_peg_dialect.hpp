#pragma once

#include "duckdb/main/database.hpp"
#include "duckdb/main/extension/extension_loader.hpp"

namespace duckdb {
class ParsedGrammar;

namespace anofox {

//! Register the "tabular" PEG DialectExtension on DuckDB 2.0+ (no-op on DuckDB 1.x).
void RegisterTabularPegDialect(DatabaseInstance &db);
void RegisterTabularPegDialect(ExtensionLoader &loader);

//! Returns true if the current build has DuckDB 2.0 PEG DialectExtension support.
bool HasTabularPegDialectSupport();

#if defined(__has_include) && __has_include("duckdb/parser/peg/parsed_grammar.hpp")
//! Single-source-of-truth grammar builder for future composable GrammarExtension support.
void BuildTabularGrammarChanges(ParsedGrammar &g);
#endif

} // namespace anofox
} // namespace duckdb
