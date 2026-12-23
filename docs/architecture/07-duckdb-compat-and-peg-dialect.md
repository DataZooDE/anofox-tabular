> **Architecture (Track 2)** · [Previous: Ch. 06 Local Text Models & Deduplication](06-local-text-models-and-dedupe.md) · [Architecture Hub](README.md) · [Docs Hub](../README.md)

# Chapter 07 — DuckDB Dual-Line Compatibility & the `'tabular'` PEG SQL Dialect

> **What this chapter covers:** `anofox-tabular` compiles from a single source tree against both **DuckDB v1.5.6** (the `variegata` line) and **DuckDB v2.0.1** (the `cyanoptera` line), while exposing a full contextual Packrat PEG SQL dialect (`SET current_dialect = 'tabular'`) exclusively on DuckDB 2.0+. This chapter explains why version-number `#ifdef`s fail across DuckDB lines, how API-shape SFINAE shims in `duckdb-compat/` keep one codebase clean, and how `src/anofox_peg_dialect.cpp` adds 10 statement families and 12 inline expression forms with zero reserved keywords and zero regressions on standard SQL.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../assets/peg-dialect-lowering-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="../assets/peg-dialect-lowering-light.svg">
  <img alt="DuckDB 2.0 Packrat PEG tabular dialect lowering and DuckDB 1.5.6 compatibility boundary" src="../assets/peg-dialect-lowering-light.svg" width="880">
</picture>

---

## 1. Single-Source Build Across DuckDB v1.5.6 and v2.0.1

### The fundamental problem: why version macros lie

DuckDB's C++ extension API is not ABI- or source-stable between major releases. Between `v1.5.6` and `v2.0.1`, DuckDB changed function names from `std::string` to explicit `Identifier`, made `FlatVector::GetData<T>` return `const T *`, gave individual `Vector`s their own sizes, turned uncaught exceptions from non-fallible scalar functions into `INTERNAL` errors, moved `ListVector`/`StructVector` headers, replaced `Connection::SendQuery` with `Submit`, made `ParserOptions()` private, and refactored `TableFunction::named_parameters` into signature `TypedKwargs`.

Yet `community-extensions` builds both `repo.variegata` (`v1.5.6`) and `repo.ref` (`v2.0.x`) from the **exact same commit**. Maintaining two branches causes constant drift. Meanwhile, `#if DUCKDB_VERSION >= ...` is structurally broken because **DuckDB v1.5.6 backports a subset of 2.0 APIs** (marked `NOTE(backport)` in DuckDB headers — e.g. `SetChildCardinality`, `SetFallible`, and implicitly convertible `Identifier`), so no single version number accurately describes which API shape a given header exposes.

### API-shape SFINAE dispatch (`duckdb-compat/`)

`anofox-tabular` solves this via the header-only submodule `duckdb-compat/` (namespace `duckdb_compat`, included via `include_directories(duckdb-compat/include)` — never `target_link_libraries`, which breaks DuckDB's CMake target export step).

Every compatibility helper in `duckdb-compat/include/duckdb_compat.hpp` and `duckdb-compat/include/duckdb_compat/dispatch.hpp` detects the **exact API shape at compile time** using two overloads:

```cpp
namespace detail {
// New API (DuckDB 2.0, or 1.5.6 backport): enabled only when GetDataMutable<T> exists.
template <class T, class FV = duckdb::FlatVector>
auto FlatData(duckdb::Vector &vector, int) -> decltype(FV::template GetDataMutable<T>(vector)) {
    return FV::template GetDataMutable<T>(vector);
}
// Legacy API (DuckDB 1.x): fallback when the int overload is SFINAE-eliminated.
template <class T, class FV = duckdb::FlatVector>
T *FlatData(duckdb::Vector &vector, long) {
    return FV::template GetData<T>(vector);
}
} // namespace detail

template <class T>
T *FlatData(duckdb::Vector &vector) {
    return detail::FlatData<T>(vector, 0); // 0 prefers int over long
}
```

Two C++ subtleties make this pattern reliable across GCC, Clang, and MSVC:
- **Dependent template parameters (`class FV = duckdb::FlatVector`):** Naming `duckdb::FlatVector::GetDataMutable` directly inside a non-dependent context would fail Clang's two-phase lookup on 1.5.6 before overload resolution. Making the DuckDB class a defaulted template parameter defers lookup to substitution time so SFINAE discards the missing overload cleanly.
- **Unconstrained `long` fallback:** Avoiding deprecated symbols in the `long` overload's *signature* prevents DuckDB 2.0 deprecation warnings whenever the `int` overload wins (the `long` body is never instantiated).

### Critical compatibility shims & the bugs they prevent

| Shim / Convention | Location | DuckDB v1.5.6 shape | DuckDB v2.0.1 shape | Failure prevented |
|---|---|---|---|---|
| **`FlatData<T>(vec)`** | `duckdb_compat.hpp` | `FlatVector::GetData<T>` (`T *`) | `FlatVector::GetDataMutable<T>` (`GetData` became `const T *`) | Write compile errors on 2.0 |
| **`SetChildCardinality(chunk, n)`** & **`SetVectorSize(vec, n)`** | `dispatch.hpp`, `duckdb_compat.hpp` | `SetCardinality(n)` (backported alias on 1.5.6); vectors have no own size | `SetChildCardinality(n)` / `FlatVector::SetSize` | On 2.0, calling `SetCardinality` alone leaves vectors at size 0; `IS NULL` reads garbage (caught by 2.0 debug `DataChunk::Verify`) |
| **`UnifiedVectorFormat`** & **`VectorRef`** | `dispatch.hpp`, `src/include/anofox_duckdb_vectors.hpp` | `v.ToUnifiedFormat(count, fmt)`; `StructVector` in `vector.hpp`, entries are `unique_ptr<Vector>` | `v.ToUnifiedFormat(fmt)`; `StructVector` moved to `duckdb/common/vector/`, entries are `Vector` | Avoids `reinterpret_cast(fmt.data)` UB and avoids `__has_include` picking up a stray system 2.0 header during a 1.5.6 build (includes `generic_executor.hpp`, present on both lines) |
| **`ParsedConstant(val)`** | `duckdb_compat.hpp` | `make_uniq<ConstantExpression>(val)` | `ConstantExpression::FromValue(val)` | Removed constructor on 2.0 |
| **`ParseStatements(ctx, sql)`** & **`ParseWithContextSettings`** | `duckdb_compat.hpp`, `src/anofox_sql_utils.cpp` | `Parser(ctx.GetParserOptions())` / `Parser()` | `Parser(ctx)` (`GetParserOptions` and default `ParserOptions()` became private) | Bind-time SQL rewrite parsing across both lines |
| **`StreamQuery(con, sql)`** | `src/anofox_sql_utils.cpp` | `con.SendQuery(sql)` | `con.Submit(sql)` | Streaming sibling scans in anomaly/profiling/dedupe |
| **`AddNamedParameter`** & **`NameArguments`** | `duckdb_compat.hpp` | `fn.named_parameters[name] = type`; scalar named args bind positionally with alias recovery | `WithTypedKwargs` / `ExtendTypedKwargs` (not `AddKeywordOnly`, which makes options required); standard params via `NameArguments` | Optional named table parameters and named scalar args (`text_embed`, `text_extract`, `text_match_score`) |
| **`Register*WithAlias`** & **`SetFallible`** | `src/include/anofox_function_alias.hpp` | `errors = CAN_THROW_RUNTIME_ERROR`; mutable `set.functions` | `SetFallible()`; immutable `shared_ptr<const T>` sets via `ForEachFunction` (`ApplyToFunctions`); `ConstantResultForConstantArguments` | Prevents 2.0 turning user `InvalidInputException`s into `INTERNAL` errors, fixes `col0`/`col1` metadata, and satisfies 2.0 constant-folding assertions |
| **`LogicalTypeId::VARCHAR`** | All `src/*.cpp` | Construct `LogicalType(LogicalTypeId::VARCHAR)` | Same | Eliminates duplicate-symbol linker errors on `duckdb::LogicalType::VARCHAR` across static/loadable extension boundaries |
| **`lambda x: expr`** | Generated SQL & `test/sql/*.test` | Accepts both `x -> expr` and `lambda x: expr` | Rejects `x -> expr` arrow syntax | `diff_joindiff` `changed_columns`, `TABULAR CHECK ... ON VIOLATION`, `TABULAR EXTRACT AS COLUMNS`, and SQL tests run on both lines |

Where runtime behavior genuinely depends on DuckDB 2.0 capabilities (for example gating `retrieval := 'duckir'` / `'vss'` in `src/include/anofox_text_dedupe_candidates.hpp`), the codebase uses a compile-time shape trait rather than a version number:

```cpp
constexpr bool IS_DUCKDB_2_OR_LATER =
    duckdb_compat::EntryLookupTakesQualifiedName::value &&
    !std::is_convertible_v<std::string, duckdb_compat::IdentifierType>;
```

Build-system details (`docs/dev/updating-duckdb.md`) reinforce the single-source contract: the `Makefile` sets `OVERRIDE_GIT_DESCRIBE` when `./duckdb` sits on a release tag so DuckDB 2.0's `duckdb/scripts/ci/release_version.txt` doesn't stamp `v2.0.1-devNNNNN`; DuckDB 2.0 compiles with `-march=x86-64-v3` (FMA can alter the last ULP of `DOUBLE` results relative to v1.5.6); and `CMakeLists.txt` explicitly links the static extension into `unittest` because DuckDB 2.0 no longer links out-of-tree extensions into its test binary automatically.

### Conditional PEG dialect registration (`__has_include` + SFINAE)

`src/anofox_peg_dialect.cpp` uses a two-layer compile-time guard so DuckDB 1.5.6 compiles cleanly without any CMake version flag:

1. **Header probe (`__has_include`):**
   ```cpp
   #if defined(__has_include) && __has_include("duckdb/parser/peg/dialect_extension.hpp")
   #define ANOFOX_HAS_PEG_DIALECT_HEADERS 1
   #include "duckdb/parser/peg/dialect_extension.hpp"
   #include "duckdb/parser/peg/parsed_grammar.hpp"
   #include "duckdb/parser/peg/transformer/peg_transformer.hpp"
   #else
   #define ANOFOX_HAS_PEG_DIALECT_HEADERS 0
   #endif
   ```
2. **Registration SFINAE (`RegisterDialectImpl`):** Even when the header is present, `RegisterDialectImpl(..., int)` checks `DialectExtension::Register(DBConfig &, shared_ptr<DialectExtension>)` by shape, with a `long` no-op fallback. `RegisterTabularPegDialect` catches `InvalidInputException` containing `"already registered"` so repeated extension loads remain idempotent. On v1.5.6, `HasTabularPegDialectSupport()` returns `false` and `RegisterTabularPegDialect` is a no-op, while the two portable runtime targets added alongside the dialect — `run_checks_spec(spec_json)` and 3-arg `pii_mask(text, strategy, types)` — remain available on both DuckDB lines.

> **User-visible runtime differences (DuckDB v1.5.6 vs. v2.0)**
> - **2.0-only features:** `SET current_dialect = 'tabular'` and `> 2,048`-row `duckir`/`vss` ANN deduplication activate only on DuckDB 2.0+ (v1.5.6 runs every portable SQL function and falls back to Exact AVX2 for deduplication).
> - **Lambda syntax:** DuckDB 2.0 rejects `x -> expr` arrows; use `lambda x: expr` everywhere (supported on both lines).
> - **Transactions & Python cursors:** On DuckDB 2.0, any error inside an open `BEGIN ... COMMIT` aborts the transaction until `ROLLBACK`, and Python `conn.execute(...)` cursors must be exhausted (or closed with `conn.complete()`) before issuing further statements on the same connection.
> - **Cross-line numeric & lexical deltas:** Non-ASCII `text_match_score` / `text_match_records` pairs can shift slightly because host DuckDB `jaro_winkler_similarity` differs across lines (see [Chapter 06](06-local-text-models-and-dedupe.md#cross-line-host-jarowinkler-note)), and DuckDB 2.0's `-march=x86-64-v3` FMA codegen can differ by the last ULP on `DOUBLE` aggregates.

---

## 2. The `'tabular'` Packrat PEG SQL Dialect (`src/anofox_peg_dialect.cpp`)

### The problem & conceptual model

Standard SQL table functions are portable and unambiguous, but complex cleansing pipelines quickly turn into deeply nested strings and boilerplate: hand-authoring JSON arrays for `run_checks_spec`, repeating `SELECT * REPLACE (pii_mask(...))`, or writing triple-nested `list_extract(list_transform(list_reverse_sort(list_filter(...))))` expressions to pull the top-confidence span per label from `text_extract`.

DuckDB 2.0 introduces a **Packrat PEG** parser extensible via both composable `GrammarExtension` (`SET active_grammar_extensions = ['tabular']`) and legacy `DialectExtension` (`SET current_dialect = 'tabular'`). Rather than inventing a second execution engine, the `'tabular'` grammar is a **pure AST-lowering front end**: every statement and inline expression lowers directly into standard DuckDB `SelectStatement` and `FunctionExpression` AST nodes targeting the existing canonical `anofox_tab_*` functions.

### Single-source grammar builder (`BuildTabularGrammarChanges`)

Both `TabularGrammarExtension` and `TabularDialectExtension` delegate to the same grammar builder (`AppendTabularGrammar` / `BuildTabularGrammarChanges(ParsedGrammar &g)`), registered via `__has_include` + SFINAE so both DuckDB 2.0.1 and 1.5.6 build cleanly from one source tree without duplicating a single production rule. Every injected rule is prefixed with `Tabular*` (including `TabularShowModels` and `TabularShowStatus`) to avoid rule-name collisions when composed with other extensions (`SET active_grammar_extensions = ['tabular', 'scenario']`).

### Why zero reserved keywords + mandatory `TABULAR` prefix eliminates collisions

Adding new SQL keywords to `ReservedKeyword` is a notorious source of silent breakage: tables or columns named `mask`, `profile`, `diff`, `match`, `extract`, `map`, `events`, `violation`, or `quarantine` suddenly fail to parse, and standard SQL constructs like `EXTRACT(YEAR FROM ts)`, `MAP {'a': 1}`, or `CREATE TABLE t (id INT CHECK (id > 0))` conflict with domain verbs.

`BuildTabularGrammarChanges` enforces two strict invariants:

1. **Zero `ReservedKeyword` additions:** Every keyword (`TABULAR`, `MASK`, `PROFILE`, `DIFF`, `ANOMALIES`, `VALIDATE`, `PARSE`, `SCAN`, `AUDIT`, `VIOLATION`, `QUARANTINE`, `AGAINST`, `VS`, `CATALOGUE`, …) is matched strictly as a contextual literal inside grammar rules.
2. **Mandatory leading prefix:** Every statement rule injected into `SelectAtom` and every inline expression rule injected into `SingleExpression` begins with `'TABULAR'` (and status commands injected into `DescribeStatement` begin with `'SHOW' 'TABULAR'`).

In a Packrat PEG parser, ordered choices are tried left-to-right with memoization. Any standard SQL statement or expression that does not start with `TABULAR` (or `SHOW TABULAR`) fails on token 0/1 in $O(1)$ and backtracks immediately into DuckDB's stock grammar.

**Verification:** In a pre-merge parser sweep over `test/sql/*.test`, parsing all **5,342 existing SQL statements** under `SET current_dialect = 'tabular'` produced **0 parser errors**. As a continuous regression guard, `test/cpp/test_tabular_peg_dialect.cpp` explicitly creates a table named `tabular` with columns `id CHECK (id > 0)`, `mask`, `profile`, `diff`, `anomalies`, `validate`, `parse`, `match`, `scan`, `audit`, `extract`, `map`, `events`, `violation`, and `quarantine`, verifying standard `EXTRACT(...)`, `MAP {...}`, and bare/qualified identifier queries alongside dialect syntax.

### Ordered-choice precedence

Because `ParsedGrammar::PrependChoice(target, rule)` inserts at the **head** of `target`'s choice list, rules that share a common prefix must be prepended **least-specific first** so the most specific rule is attempted first at parse time:

- **`TABULAR CHECK` (`SelectAtom`):** Prepended in order `TabularCheckSuite` → `TabularCheckEvents` → `TabularCheckViolationSubquery` → `TabularCheckViolationTable`. At parse time, `ON VIOLATION` (table, then subquery) and `EVENTS` are tried before the generic `TABULAR CHECK ON <table> (...)` suite rule.
- **`TABULAR DIFF` (`SelectAtom`):** `TabularDiffTable` prepended before `TabularDiffSchema`, so `TABULAR DIFF SCHEMA` matches ahead of `TABULAR DIFF ['TABLE'] <src> ...`.
- **Check rule bodies (`TabularCheckBody`):** All 18 structured rule forms (`VOLUME`, `NULL_RATE`, `DISTINCT_COUNT`, `UNIQUE`, `DUPLICATE_COUNT`, `VALUES`, `REGEX`, `NOT_NULL`, `EXPECT`, `AGG`, `FRESHNESS`, `SCHEMA`, `OCCURRENCE`, `MATCH_RATE`, `SEMANTIC`, `REL_COUNT_CHANGE`, `METRIC_ANOMALY_IQR`, `ROLLING_VALUES`) precede the fallback arbitrary `Expression` alternative; similarly `>=` and `<=` precede `>` and `<` in `TabularCheckCompareOp`.

### Transformer mechanics: `UnwrapTabularNode` & `FinalizeTransformProcess`

DuckDB 2.0's PEG transformer represents parsed subtrees as nested `ChoiceParseResult`, `ListParseResult`, `OptionalParseResult`, and leaf token nodes, evaluating transformations via `TransformProcess` state machines:

- **`FinalizeTransformProcess`:** Every statement and inline expression rule registers a 3-line process factory (`Transform*Process`) that returns `transformer.MakeProcess<FinalizeTransformProcess>(transformer, pr, Transform*Expr)`. `FinalizeTransformProcess` recursively drives child transformations first and invokes the C++ lowering callback once child results are ready, returning an `arena_ptr<TransformResultValue>` containing a `unique_ptr<SelectStatement>`, `unique_ptr<QueryNode>`, `unique_ptr<ParsedExpression>`, or `FunctionArgument`.
- **`UnwrapTabularNode` vs. `UnwrapToParens`:** PEG choice/grouping rules wrap matched nodes in arbitrary layers of `ChoiceParseResult` and 1-child `ListParseResult` containers. `UnwrapTabularNode` peels those wrappers **but stops when `cur->Name() == "Expression"`** — preserving DuckDB's `Expression` non-terminal intact so arbitrary SQL predicates inside `TabularCheckBody` dispatch cleanly to DuckDB's own expression transformer. `UnwrapToParens` peels down to the 3-child `'(' D ')'` list expected by `PEGTransformerFactory::ExtractResultFromParens`.
- **Collapsed sub-rule dispatch (`ExtractFirstToken`):** Rather than registering 18 separate PEG transform callbacks for every check rule inside `TabularCheckBody`, `BuildCheckEntryData` unwraps the body once and inspects `ExtractFirstToken(inner)` (walking down `Choice`/`List`/`Optional` to the leading uppercase keyword/operator/identifier), dispatching directly to per-rule C++ helpers (`TransformRuleVolumeImpl` … `TransformRuleRollingValuesImpl`, or `TransformRuleExprImpl` for free expressions).

### Complete lowering map & semantic guards

| Dialect construct | Grammar hook | Lowered standard DuckDB AST | Bind/parse-time guards |
|---|---|---|---|
| `TABULAR CHECK ON t [WITH (...)] (...)` | `SelectAtom` | `SELECT * FROM anofox_tab_run_checks_spec('<yyjson array>')` | Rejects row-only `NOT_NULL(col)` and unbounded row-level rules (`amount > 0`, `EXPECT`, `VALUES IN`, `REGEX`) unless `WARN` is set; emits `lower_exclusive`/`upper_exclusive` for strict `>`/`<`; auto-deduplicates omitted check names (`_2`, `_3`); skips `filter_expr`/`identifier_column` on `schema_check` |
| `TABULAR CHECK ON t\|(subq) (...) ON VIOLATION DROP\|TAG\|QUARANTINE` | `SelectAtom` | Fail-closed `COALESCE(CAST((pred) AS BOOLEAN), FALSE)` per rule; `DROP` → `WHERE all_pass`; `TAG` → `*, all_pass AS _check_passed, list_filter(..., lambda x: x IS NOT NULL) AS _failed_checks`; `QUARANTINE` → `SELECT *, <failed_list> AS _failed_checks FROM <src> WHERE NOT <all_pass>` | Rejects all 13 dataset-only check types (`IsDatasetOnlyCheckType`), `WARN`, and suite bounds with `ParserException` |
| `TABULAR CHECK EVENTS ON t (<rule>)` | `SelectAtom` | `anofox_tab_rel_count_change_events`, `anofox_tab_metric_anomaly_iqr_events`, or `anofox_tab_rolling_values_in_set_events` | Requires exactly 1 time-aware rule |
| `TABULAR MASK ON t\|(subq) (...)` | `SelectAtom` | `SELECT * REPLACE (anofox_tab_pii_mask[_value](...) AS col, ...)` | Supports 2-arg `pii_mask`, 3-arg type-filtered `pii_mask`, and `pii_mask_value` (`AS <TYPE>`) |
| `TABULAR SCAN\|AUDIT PII ON t [(cols)] [BY id]` | `SelectAtom` | `anofox_tab_pii_scan_table` / `anofox_tab_pii_audit_table` | Maps `BY id` to `id_column := '<id>'` |
| `TABULAR EXTRACT (labels) FROM t.c\|(subq).c [AS COLUMNS\|SPANS]` | `SelectAtom` | Calls `anofox_tab_text_extract` once in `__src`; `AS COLUMNS` (default) projects highest-confidence span per label (ties broken by `-s.start_pos`, excluding `__anofox_spans`); `AS SPANS` unnests into 5 span columns | `FROM t.c` requires qualified `table.column` (`Schema` or `Catalog` non-empty) |
| `TABULAR MAP col FROM src TO CATALOGUE cat (id, desc)` | `SelectAtom` | `anofox_tab_text_map_to_catalogue` | Passes `WITH (...)` options as named arguments |
| `TABULAR MATCH [TYPES] ON t [BY id] (l = r [AS k], ...)` | `SelectAtom` | `anofox_tab_text_match_records` / `anofox_tab_text_match_types` | Builds `kinds := MAP {...}` only for pairs carrying `AS <kind>` |
| `TABULAR DEDUPE ON t BY id (col [AS k], ...) [BLOCK BY (...)] [WITH (...)]` | `SelectAtom` | `anofox_tab_text_dedupe_clusters` | Rejects combining inline `AS <kind>` with `WITH (kinds = ...)` or `BLOCK BY (...)` with `WITH (block_by = ...)` |
| `TABULAR PROFILE [SUMMARY\|CORRELATIONS\|SEMANTIC TYPES] ON t` | `SelectAtom` | `anofox_tab_profile_table` / `_summary` / `_correlations` / `_semantic_types` | Maps `WITH (sample_size, exact)` positionally for `profile_table` (filling defaults `NULL`, `1000000`) |
| `TABULAR ANOMALIES ON t (cols) USING <algo> [BY id]` | `SelectAtom` | Auto-routes 1 vs. $>1$ columns: `isolation_forest[_mv]`, `dbscan[_mv]`, or `outlier_tree` | Rejects unknown `WITH` keys; defaults `output_mode` to `'scores'`/`'clusters'`/`'outliers'` when `BY` is present and `output_mode` is omitted; appends `id_column` when `BY` is present |
| `TABULAR DIFF [TABLE\|SCHEMA] s (AGAINST\|TO\|VS) t ...` | `SelectAtom` | `anofox_tab_diff_joindiff`, `anofox_tab_diff_hashdiff` (`USING HASH`), or `anofox_tab_diff_schema` | Rejects unknown `WITH` keys and `COMPARE (...)` with `USING HASH`; single key lowers as `VARCHAR`, multiple keys as `VARCHAR[]` |
| `SHOW TABULAR MODELS\|STATUS` | `DescribeStatement` | `anofox_tab_text_model_status()` or `UNION ALL` health query across contract/NER/phone/PII/text/(optional) postal | Returns `unique_ptr<QueryNode>` |
| Inline `TABULAR VALIDATE\|PARSE\|MASK\|EXTRACT\|MATCH SCORE` | `SingleExpression` | Direct `FunctionExpression` targeting `anofox_tab_*` scalars (`email_is_valid`, `phonenumber_is_valid`/`_parse`/`_format`, `vat_is_valid[_syntax]`/`_exists`/`_split`, `pii_is_valid_*`, `postal_parse_address`, `pii_mask[_value]`, `text_extract`, `text_match_score`) | Composes inside `SELECT`, `WHERE`, `CASE`, CTEs, and `TABULAR CHECK ... ON VIOLATION` rules. VAT validation in `src/anofox_vat.cpp` is strictly offline (zero network calls): `TABULAR VALIDATE VAT <expr> VIA prefix` lowers to `anofox_tab_vat_exists` (known country prefix + ≥1 digit only — weaker than `syntax`/`checksum`); `VIA vies` is rejected with a `ParserException` |

Because `TABULAR` statements lower purely into standard AST calls to the underlying `anofox_tab_*` table functions, every verb inherits the exact `TEMP`-table and uncommitted-transaction behavior of its target (see [Chapter 01 — The Two Table-Function Execution Models](01-extension-architecture.md#5-the-two-table-function-execution-models)): sibling-connection targets (`TABULAR ANOMALIES`, `TABULAR SCAN/AUDIT PII`, and `TABULAR PROFILE` table/summary/correlations) reject `TEMP` tables and uncommitted writes, whereas `bind_replace` targets (`TABULAR CHECK`, `TABULAR MASK`, `TABULAR DIFF`, `TABULAR EXTRACT`, `TABULAR MAP`, `TABULAR MATCH`, and `TABULAR PROFILE SEMANTIC TYPES`) run inside the caller's transaction.

### Execute vs. `SQL` audit symmetry

Every statement verb accepts an optional `SQL` modifier (`TabularSqlFlag`) immediately after the verb (e.g. `TABULAR CHECK SQL ON ...`, `TABULAR EXTRACT SQL ...`, `TABULAR DIFF SQL ...`). Both Execute and `SQL` modes pass through the **exact same AST builder** (`MakeTableFunctionSelect` or `ParseStandardSelect`). When `is_sql` is true, `WrapAsSqlAudit` simply serializes `stmt->ToString()` and parses `SELECT '<escaped_sql>' AS sql` using `Parser(ParserOptions::Builtin())` — completely independent of the active dialect.

This single-construction design enforces two properties:
1. **Zero audit drift:** The SQL returned by `SQL` mode is guaranteed to be the exact lowered AST executed without `SQL`.
2. **Offline inspection:** Auditing model-backed statements (`TABULAR EXTRACT SQL`, `TABULAR MAP SQL`) or running `EXPLAIN TABULAR ...` never triggers model downloads or inference.

### Cross-extension grammar boundaries

`anofox-tabular`, `anofox-decide`, and `anofox-scenario` deliberately partition their SQL grammar namespaces so users never encounter verb ambiguity across the DataZoo ecosystem:

| Extension | Dialect / Grammar | Disjoint syntax surface | Responsibility |
|---|---|---|---|
| **`anofox-tabular`** | `GrammarExtension("tabular")` + `DialectExtension("tabular")` | `TABULAR CHECK/MASK/SCAN/AUDIT/EXTRACT/MAP ... TO CATALOGUE/MATCH/DEDUPE/PROFILE/ANOMALIES/DIFF`, `SHOW TABULAR MODELS\|STATUS`, inline `TABULAR ...` | Data quality, PII, local text cleansing, deduplication, profiling, anomalies, table/schema diffing |
| **`anofox-decide`** | `DialectExtension("decide")` | `DECIDE`, `DECIDE CHECK`, `DECIDE MAP FROM ... INTO`, `DECIDE JOIN`, `DECIDE PLOT` | Natural-language SQL, semantic policy checks, schema/column ETL mapping, semantic joins |
| **`anofox-scenario`** | `GrammarExtension("scenario")` + `DialectExtension("scenario")` | `CREATE/MERGE/DIFF SCENARIO ... (AGAINST\|TO\|VS)`, `SHOW SCENARIOS`, `AT (SCENARIO => ...)`, `WHAT IF` | Branchable table scenarios, delta/merge-back, algebraic ephemeral what-if |

Two design choices enable clean cross-extension composition:
- **Explicit verb disambiguation:** `TABULAR MAP <col> FROM <src> TO CATALOGUE <cat> (<id>, <desc>)` (row value→catalogue mapping) is grammatically disjoint from `DECIDE MAP FROM <src> INTO <target>` (schema/column ETL mapping); `TABULAR DIFF` shares `AGAINST`/`TO`/`VS` ergonomics with `anofox-scenario` while remaining prefixed and disjoint from `DIFF SCENARIO`.
- **Composable registration:** Registering both `GrammarExtension("tabular")` (`SET active_grammar_extensions = ['tabular', 'scenario']`) and legacy `DialectExtension("tabular")` (`SET current_dialect = 'tabular'`) from one grammar builder lets users combine `anofox-tabular` with sibling DuckDB 2.0 extensions without sacrificing backwards compatibility.

---

## Source Map

| File | Responsibility |
|---|---|
| `duckdb-compat/include/duckdb_compat.hpp` · `duckdb-compat/include/duckdb_compat/dispatch.hpp` · `sql_ast.hpp` | Header-only API-shape SFINAE shims (`FlatData`, `SetChildCardinality`, `SetVectorSize`, `ParsedConstant`, `ParseStatements`, `AddNamedParameter`, `NameArguments`, `ForEachFunction`, `SetFallible`, `ToUnifiedFormat`, `Ident`/`Str`, AST/DML visitors) |
| `src/include/anofox_duckdb_vectors.hpp` | Dual-line `ListVector`/`StructVector` include bridge (`generic_executor.hpp`) + `VectorRef` (`unique_ptr<Vector>` vs. `Vector`) |
| `src/include/anofox_function_alias.hpp` | Canonical `anofox_tab_*` + short alias copy-then-rename registration, `SetFallible`, `ConstantResultForConstantArguments`, `ScalarContextBind`, `SetTableFunctionTags` |
| `src/anofox_sql_utils.cpp` | `ParseWithContextSettings` (`Parser(ctx)` vs. `Parser(ctx.GetParserOptions())`), `StreamQuery` (`Submit` vs. `SendQuery`), `ResolveViewColumns` SFINAE |
| `src/anofox_peg_dialect.cpp` · `src/include/anofox_peg_dialect.hpp` | `__has_include` + SFINAE `DialectExtension("tabular")` registration, `BuildTabularGrammarChanges(ParsedGrammar &)`, `UnwrapTabularNode`, `UnwrapToParens`, `ExtractFirstToken`, `FinalizeTransformProcess` factories, Execute vs. `SQL` audit lowering |
| `src/anofox_check_suite.cpp` · `src/anofox_pii.cpp` | Portable runtime targets lowered to by the dialect on both 1.5.6 and 2.0: `run_checks_spec(spec_json)` (`duckdb_yyjson`) and 3-arg `pii_mask(text, strategy, types)` |

> **See in practice:**
> - **Guides (Track 1):** [The TABULAR SQL Dialect (DuckDB 2.0+)](../guides/tabular-sql-dialect.md)
> - **API & Developer Runbooks:** [00 — Conventions](../api/00-conventions.md) · [06 — PII (`pii_mask` 3-arg)](../api/06-pii.md) · [07 — Data Quality (`run_checks_spec`)](../api/07-data-quality.md) · [Updating DuckDB](../dev/updating-duckdb.md)
> - **Tests:** [test_tabular_peg_dialect.cpp](../../test/cpp/test_tabular_peg_dialect.cpp) · [anofox_check_suite_spec.test](../../test/sql/anofox_check_suite_spec.test) · [anofox_pii_mask_types.test](../../test/sql/anofox_pii_mask_types.test) · [duckdb-compat/test/probe.cpp](../../duckdb-compat/test/probe.cpp)
