> **Architecture (Track 2)** · [Docs Hub](../README.md) · [User Guides (Track 1)](../guides/01-getting-started.md) · [API Reference](../api/00-conventions.md)

# Architecture Hub

How `anofox-tabular` works under the hood: extension initialization, execution models, parsing pipelines, local CPU inference, numerical and temporal invariants, and DuckDB cross-version compatibility.

If you want to *use* the extension in SQL or Python, start with **Track 1**: the [User Guides](../guides/01-getting-started.md) and [API Reference](../api/00-conventions.md). Come to **Track 2** when you need to understand *why* a function behaves the way it does, what trade-offs govern its accuracy and throughput, or where a subsystem lives in C++.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../assets/two-track-map-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="../assets/two-track-map-light.svg">
  <img alt="Two-track documentation map linking Track 1 guides and API reference with Track 2 architecture chapters" src="../assets/two-track-map-light.svg" width="880">
</picture>

---

## The Architectural Thesis

A data-quality and master-data extension for DuckDB faces an awkward tension: half of its workload belongs inside DuckDB's own relational optimizer (aggregations, joins, rolling date windows, schema diffs), while the other half cannot be expressed in SQL at all (async DNS/SMTP state machines, `libpostal` CRF parsing, exact currency-tagged decimals, deterministic PII recognizers, multi-threaded `ggml` transformer inference, and exact-or-ANN vector deduplication).

`anofox-tabular` resolves this tension with three deliberate architectural splits:

1. **Dual table-function execution.** Functions that reduce cleanly to relational algebra use DuckDB's `bind_replace` hook to rewrite into standard SQL subqueries—inheriting DuckDB's vectorized execution, parallelism, `TEMP` tables, and caller-transaction visibility. Functions that compute stateful C++ algorithms (Isolation Forest, DBSCAN, OutlierTree, PII table scans, and per-column profiling aggregates) open a controlled *sibling connection* with explicit fail-closed guards against `TEMP` tables and uncommitted writes.
2. **One shared CPU inference runtime.** NER, text embeddings, hybrid catalogue mapping, zero-shot span extraction, and tiered deduplication all share a single `ggml` execution substrate (`src/anofox_text_runtime.cpp`) with SHA-256 artifact verification, memory-mapped `safetensors`, pinned thread budgets, and length-bucketed batching—avoiding duplicate runtimes and CPU oversubscription inside DuckDB's task scheduler.
3. **Single-source dual-line portability.** Every SQL function compiles from one C++17 source tree against both DuckDB v1.5.6 and DuckDB v2.0.1 via `duckdb-compat`. The contextual `tabular` PEG SQL dialect activates automatically on DuckDB 2.0+ and lowers strictly into the same portable SQL functions, with zero reserved keywords.

---

## Recommended Reading Order

Read Chapter 01 first to understand the extension's registration, settings, and execution-model invariants. Chapters 02–06 are largely independent and can be read in any order based on the module you care about; Chapter 07 explains the cross-version build layer and the DuckDB 2.0+ PEG dialect that spans all modules.

| # | Chapter | Core Engineering Topics | Companion Track 1 Guides & API |
|---|---|---|---|
| **01** | [Extension Architecture](01-extension-architecture.md) | `LoadInternal` sequence, dual-name alias registration (`anofox_function_alias.hpp`), `StatementSettings`, `DATAZOO_GUARD`, tracing, and `bind_replace` vs. sibling-connection execution | [01 Getting Started](../guides/01-getting-started.md) · [06 Python](../guides/06-python.md) · [00 Conventions](../api/00-conventions.md) |
| **02** | [Master Data & Parsing](02-master-data-and-parsing.md) | 3-stage Email pipeline (RE2, `c-ares` DNS, non-blocking SMTP + tri-state `NULL`), clean-room Phone port + generated metadata, `libpostal` mutex serialization & bundle lifecycle, 28-country VAT checksums, exact `DECIMAL(18,3)` Money | [07 Customer Master Data](../guides/07-customer-master-data.md) · [01 Email](../api/01-email.md) – [05 VAT](../api/05-vat.md) |
| **03** | [PII & NER Engine](03-pii-and-ner-engine.md) | Offset-preserving Unicode/line-wrap normalization (`SpaceFoldedText`), deterministic anti-false-positive gates (Luhn+IIN, SWIFT+MOD-97, DE context gates, URL vs. email), local `ggml` NER pool & windowing, overlap resolution, masking invariants | [04 PII](../guides/04-pii.md) · [06 PII API](../api/06-pii.md) |
| **04** | [Data Quality & Integration Contract](04-data-quality-and-contract.md) | Bind-time validation, `NaN`/`±Inf` asymmetry, exact centering & split 128-bit wide sums, SCD2 `±infinity` & UTC normalization, rolling windows & `_events`, `run_checks`/`run_checks_spec` transaction scanning, `ON VIOLATION` fail-closed `COALESCE`, integration contract | [02 Data Quality Checks](../guides/02-data-quality-checks.md) · [09 TABULAR Dialect](../guides/tabular-sql-dialect.md) · [07 DQ API](../api/07-data-quality.md) · [11 Contract](../api/11-integration-contract.md) |
| **05** | [Anomaly Detection, Diffing & Profiling](05-anomaly-detection-and-diffing.md) | Isolation Forest (iForest / EIF / SCiForest), 1D vs. multivariate DBSCAN, OutlierTree conditional splits & explanations, `diff_joindiff` / `diff_hashdiff` / `diff_schema`, table profiling & deterministic-first `profile_semantic_types` | [03 Anomaly Detection](../guides/03-anomaly-detection.md) · [05 Diffing & Migration](../guides/05-diffing-and-migration.md) · [08 Anomaly](../api/08-anomaly-detection.md) – [10 Profiling](../api/10-profiling.md) |
| **06** | [Local Text Models & Deduplication](06-local-text-models-and-dedupe.md) | Shared runtime (`src/anofox_text_runtime.cpp`), SentencePiece-Unigram vs. WordPiece, Granite/E5 embeddings, `cosine + 0.75 * Tversky` catalogue mapping & spill storage, typed record matching, GLiNER2 extraction, tiered AVX2 ANN deduplication | [08 Text Cleansing](../guides/text-cleansing.md) · [12 Text API](../api/12-text.md) |
| **07** | [DuckDB Compatibility & PEG Dialect](07-duckdb-compat-and-peg-dialect.md) | Single-source v1.5.6 / v2.0.1 shims (`duckdb-compat`), Packrat PEG `DialectExtension('tabular')`, zero-reserved-keyword `TABULAR` prefix, AST lowering & `SQL` audit symmetry, cross-extension grammar boundaries | [09 TABULAR Dialect](../guides/tabular-sql-dialect.md) · [Updating DuckDB](../dev/updating-duckdb.md) |

---

## Complete C++ Source Map

All extension sources live under `src/` with headers under `src/include/`.

### Core Entry Point & Shared Infrastructure

| File(s) | Responsibility | Architecture Chapter |
|---|---|---|
| `src/anofox_tabular_extension.cpp` | `LoadInternal` entry point: telemetry opt-out resolution, module option/function registration order, contract tags, PEG dialect, banner | [Ch. 01](01-extension-architecture.md) |
| `src/include/anofox_function_alias.hpp` | Dual-name (`anofox_tab_*` + alias) copy-then-rename registration, DuckDB 2.0 fallibility, constant folding, parameter naming, post-registration tags | [Ch. 01](01-extension-architecture.md) · [Ch. 07](07-duckdb-compat-and-peg-dialect.md) |
| `src/anofox_sql_utils.cpp`, `src/include/anofox_sql_utils.hpp` | Identifier/literal quoting, `BuildQueryTableRef`, `ParseSubquery`, `RequireRelationColumns`, `OpenSiblingConnection`, `SiblingInterruptForwarder`, `RejectTempTable`, `RejectUncommittedChanges`, UTC SQL & exact centering | [Ch. 01](01-extension-architecture.md) · [Ch. 04](04-data-quality-and-contract.md) |
| `src/include/anofox_statement_settings.hpp` | `StatementSettingsState<SNAPSHOT>`: per-statement immutable snapshots of process-wide settings via `ClientContextState` | [Ch. 01](01-extension-architecture.md) |
| `src/anofox_trace.cpp`, `src/include/anofox_trace.hpp` | Atomic-threshold, mutex-serialized `std::cerr` tracing (`[anofox] [<level>] ...`), compiled as an isolated CMake OBJECT library | [Ch. 01](01-extension-architecture.md) |
| `src/anofox_id_column.cpp`, `src/include/anofox_id_column.hpp` | `id_column` named parameter resolution, collision checking, and row-level passthrough | [Ch. 01](01-extension-architecture.md) · [Ch. 05](05-anomaly-detection-and-diffing.md) |
| `src/include/anofox_raii.hpp`, `src/anofox_curl_ca.cpp` | Move-only `UniqueHandle` RAII guard for C handles; cross-platform TLS CA bundle discovery for `libcurl` | [Ch. 01](01-extension-architecture.md) · [Ch. 02](02-master-data-and-parsing.md) |
| `src/include/anofox_text_fold.hpp` | Shared Unicode NBSP trimming (`U+00A0`, `U+2007`, `U+202F`) and full-width ASCII folding (`U+FF01..U+FF5E`, `U+3000`) | [Ch. 02](02-master-data-and-parsing.md) |
| `src/include/anofox_tabular_banner.hpp`, `datazoo-banner/` | `ANOFOX_TABULAR_BANNER` metadata, `DATAZOO_GUARD` error-hint trampoline, daily interactive terminal banner | [Ch. 01](01-extension-architecture.md) |
| `src/include/anofox_duckdb_vectors.hpp`, `duckdb-compat/` | DuckDB v1.5.6 / v2.0.1 vector and API compatibility shims | [Ch. 07](07-duckdb-compat-and-peg-dialect.md) |
| `posthog-telemetry/` | Opt-out usage telemetry (`anofox_telemetry_enabled`, `DATAZOO_DISABLE_TELEMETRY`) | [Ch. 01](01-extension-architecture.md) |

### The 11 Functional Modules + PEG Dialect

| Module | Source Files | External / Vendored Libraries | Architecture Chapter |
|---|---|---|---|
| **1. Email** | `src/anofox_email.cpp`, `src/anofox_email_dns.cpp`, `src/anofox_email_smtp.cpp` | Bundled RE2, `c-ares`, OS sockets (`poll`/`WSAPoll`) | [Ch. 02](02-master-data-and-parsing.md) |
| **2. Postal** | `src/anofox_postal.cpp`, `src/include/anofox_postal_path.hpp` | `libpostal` (non-Windows, optional), `libcurl`, `posix_spawnp("tar")` | [Ch. 02](02-master-data-and-parsing.md) |
| **3. Phone** | `src/anofox_phonenumber.cpp`, `src/anofox_phonenumber_metadata.cpp`, `src/anofox_phonenumber_metadata_data.inc` | Bundled RE2 (clean-room port; metadata generated by `scripts/generate_phone_metadata.py`) | [Ch. 02](02-master-data-and-parsing.md) |
| **4. Money** | `src/anofox_money.cpp`, `src/anofox_money_currency.cpp`, `src/include/anofox_money.hpp` | None (checked `int64_t` `DECIMAL(18,3)` math) | [Ch. 02](02-master-data-and-parsing.md) |
| **5. VAT** | `src/anofox_vat.cpp`, `src/anofox_vat_country.cpp`, `src/anofox_vat_checksum.cpp` | None (`std::regex` + 16 check-digit algorithms) | [Ch. 02](02-master-data-and-parsing.md) |
| **6. PII & NER** | `src/anofox_pii.cpp`, `src/anofox_pii_recognizers_extra.cpp`, `src/anofox_pii_names.cpp`, `src/anofox_ner.cpp`, `src/anofox_ner_ggml.cpp`, `src/anofox_text_registry.inc` | OpenSSL (`SHA256`), `vendor/anofox-ggml-adapter`, `libcurl` | [Ch. 03](03-pii-and-ner-engine.md) |
| **7. Data Quality & Contract** | `src/anofox_metric.cpp`, `src/anofox_check.cpp`, `src/anofox_check_suite.cpp`, `src/anofox_contract.cpp` | Bundled RE2, bundled `duckdb_yyjson` | [Ch. 04](04-data-quality-and-contract.md) |
| **8. Anomaly Detection** | `src/anofox_isolation_forest.cpp`, `src/anofox_dbscan.cpp`, `src/anofox_outlier_tree.cpp` (IF/DBSCAN registered from `src/anofox_metric.cpp`) | None | [Ch. 05](05-anomaly-detection-and-diffing.md) |
| **9. Diffing** | `src/anofox_diff.cpp` | None (`bind_replace` SQL rewrites) | [Ch. 05](05-anomaly-detection-and-diffing.md) |
| **10. Profiling** | `src/anofox_profile.cpp` | Optional `anofox-decide` SQL interop for `profile_semantic_types` | [Ch. 05](05-anomaly-detection-and-diffing.md) |
| **11. Text Models & Dedupe** | `src/anofox_text_runtime.cpp`, `src/anofox_text.cpp`, `src/anofox_tokenizer_unigram.cpp`, `src/anofox_text_embed*.cpp`, `src/anofox_text_catalogue.cpp`, `src/anofox_text_numbers.cpp`, `src/anofox_text_match*.cpp`, `src/anofox_text_extract*.cpp`, `src/anofox_text_dedupe*.cpp` (+ `.inc` registries/storage) | `vendor/anofox-ggml-adapter`, OpenSSL (`EVP` SHA-256), `libcurl`, `duckdb_yyjson` | [Ch. 06](06-local-text-models-and-dedupe.md) |
| **PEG SQL Dialect** | `src/anofox_peg_dialect.cpp`, `src/include/anofox_peg_dialect.hpp` | DuckDB 2.0+ `DialectExtension` / Packrat PEG | [Ch. 04](04-data-quality-and-contract.md) · [Ch. 07](07-duckdb-compat-and-peg-dialect.md) |

---

## Test Inventory

- **SQLLogicTest suite (`test/sql/`, 289 files: 287 active [286 `.test` + 1 `.slt`], 2 disabled postal suites):** End-to-end SQL coverage across all 11 modules, alias fidelity, error prefixes, vectorization pins, UTC/ICU independence, `NaN`/`Inf`/exact-centering edge cases, check suites, integration contract (`contract_anofox_tabular.test`), PEG dialect, and text/NER end-to-end pipelines.
- **Catch2 C++ unit tests (`test/cpp/`, 27 test files):** Direct white-box verification of C++ internals linked into `unittest` (`test_email_internal.cpp`, `test_anofox_isolation_forest.cpp`, `test_anofox_dbscan.cpp`, `test_anofox_outlier_tree.cpp`, `test_pii_name_dictionary.cpp`, `test_ner_*.cpp`, `test_tokenizer_unigram.cpp`, `test_text_*.cpp`, `test_tabular_peg_dialect.cpp`) plus a standalone Catch2 executable target in `CMakeLists.txt` for header-only data structures (`test_ner_lru_cache.cpp`, `test_ner_input_bounding.cpp`, `test_anofox_raii.cpp`).
- **Python & parity tests (`python/tests/`):** Package loader/DataFrame wrappers plus `test_phone_parity.py`, which checks every region's example numbers against the upstream `phonenumbers` library.

---

## Glossary

| Term | Meaning |
|---|---|
| **`bind_replace`** | DuckDB table-function hook that replaces a function call at bind time with a parsed `SubqueryRef` executed inside the caller's plan and transaction |
| **Sibling connection** | A secondary `Connection(*context.db)` opened via `OpenSiblingConnection` (`src/anofox_sql_utils.cpp`) that inherits `search_path`, `TimeZone`, and `Calendar` but cannot read caller `TEMP` objects or uncommitted writes |
| **`StatementSettings`** | Per-statement `ClientContextState` snapshot (`src/include/anofox_statement_settings.hpp`) preventing concurrent `SET` calls from mixing configurations mid-query |
| **`DATAZOO_GUARD`** | Compile-time function-pointer trampoline (`datazoo-banner/include/datazoo_banner_duckdb.hpp`) appending issue-tracker hints to thrown exceptions while preserving `ExceptionType` |
| **`SpaceFoldedText`** | Offset-mapped text normalization (`src/anofox_pii.cpp`) that folds Unicode space separators (and optionally single line breaks) to ASCII spaces while mapping matches back to exact UTF-8 byte offsets |
| **Exact centering** | Shifting integer (`HUGEINT`) or `DECIMAL(38,s)` columns by an exact reference (`MIN // 2 + MAX // 2` or `MIN`) before casting differences to `DOUBLE` to preserve precision above $2^{53}$ |
| **Split 128-bit sum** | Splitting unscaled `HUGEINT` values into `u >> 64` and `u & (2^64 - 1)` in `src/anofox_check.cpp` so wide `SUM`/`AVG` checks never depend on row order for overflow |
| **Integration Contract** | Cross-extension discovery protocol (`anofox_contract_version()` + `duckdb_functions().tags`) exposing uniform `check`, `matrix`, and `events` schemas to consumers such as `anofox-visualization` |
| **Thread budget** | `min(PhysicalCpuCores(), TaskScheduler::NumberOfThreads())`, pinned once when a `ggml` model loads so concurrent DuckDB workers never oversubscribe CPU cores |
