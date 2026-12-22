#pragma once

#include "duckdb/main/database.hpp"
#include "duckdb/main/extension/extension_loader.hpp"

// DuckDB 2.0 ships the PEG parser headers, v1.5.6 does not. The checks are nested because a
// preprocessor without __has_include cannot parse `defined(__has_include) && __has_include(...)`.
// ANOFOX_TEST_NO_PEG_HEADERS forces the v1.5.6 path on a 2.0 source tree.
#ifndef ANOFOX_TEST_NO_PEG_HEADERS
#ifdef __has_include
#if __has_include("duckdb/parser/peg/dialect_extension.hpp")
#if __has_include("duckdb/parser/peg/parsed_grammar.hpp")
#define ANOFOX_HAS_PEG_DIALECT_HEADERS 1
#if __has_include("duckdb/parser/grammar_extension.hpp")
#if __has_include("duckdb/parser/grammar_change.hpp")
#define ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS 1
#endif
#endif
#endif
#endif
#endif
#endif

#ifndef ANOFOX_HAS_PEG_DIALECT_HEADERS
#define ANOFOX_HAS_PEG_DIALECT_HEADERS 0
#endif
#ifndef ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS
#define ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS 0
#endif

#if ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS
#include "duckdb/parser/grammar_change.hpp"
#endif

namespace duckdb {
class ParsedGrammar;

namespace anofox {

//! Register the TABULAR syntax on DuckDB 2.0+ (no-op on DuckDB 1.x), both as the "tabular"
//! DialectExtension (SET current_dialect = 'tabular') and as the "tabular" GrammarExtension, which
//! composes with other extensions (SET active_grammar_extensions = ['tabular']).
void RegisterTabularPegDialect(DatabaseInstance &db);
void RegisterTabularPegDialect(ExtensionLoader &loader);

//! Returns true if the current build has DuckDB 2.0 PEG DialectExtension support.
bool HasTabularPegDialectSupport();
//! Returns true if the current build has DuckDB 2.0 composable GrammarExtension support.
bool HasTabularGrammarExtensionSupport();

#if ANOFOX_HAS_PEG_DIALECT_HEADERS
//! Apply the TABULAR grammar to `g` (the dialect path).
void BuildTabularGrammarChanges(ParsedGrammar &g);
#endif
#if ANOFOX_HAS_GRAMMAR_EXTENSION_HEADERS
//! The same TABULAR grammar as a list of changes (the grammar extension path).
vector<GrammarChange> BuildTabularGrammarChangeList();
#endif

} // namespace anofox
} // namespace duckdb
