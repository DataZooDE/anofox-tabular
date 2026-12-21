> **Architecture (Track 2)** · [Architecture Hub](README.md) · [Next: Ch. 02 Master Data & Parsing](02-master-data-and-parsing.md)

# Chapter 01 — Extension Architecture & Execution Models

> **What this chapter covers:** How `anofox-tabular` bootstraps 11 heterogeneous modules inside one DuckDB extension binary, why every SQL function is registered twice via copy-then-rename, how process-wide settings stay consistent across concurrent queries, and why table functions split into two distinct execution models (`bind_replace` SQL rewrites vs. sibling-connection C++ scans)—including how `run_checks` bridges the gap.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../assets/overview-architecture-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="../assets/overview-architecture-light.svg">
  <img alt="Four-layer overview architecture of anofox-tabular showing SQL surface, module bands, dual execution engine, and shared runtime" src="../assets/overview-architecture-light.svg" width="880">
</picture>

---

## 1. The Engineering Problem

A single DuckDB extension that validates emails over SMTP, parses addresses with `libpostal`, checks EU VAT checksums, runs local CPU transformer inference (`ggml`), executes data-quality check suites, and registers a DuckDB 2.0 PEG SQL dialect has to solve four structural problems before any domain logic runs:

1. **Deterministic startup under partial failures.** Telemetry opt-outs must be honored *before* any load event is enqueued; shared options must exist before downstream modules query them; optional dependencies (`libpostal`, DuckDB 2.0 PEG hooks) must compile out cleanly without dead catalog entries; and a failed load must never claim success.
2. **Metadata-preserving dual names.** Every SQL function has a namespace-safe canonical name (`anofox_tab_*`) and a short ergonomic alias (`email_is_valid`). If the alias is constructed loosely instead of copied verbatim, DuckDB silently drops `bind_replace` hooks, null-handling flags, or DuckDB 2.0 fallibility metadata.
3. **Thread-safe configuration inside a parallel engine.** DuckDB executes chunks across worker threads from multiple client connections inside one process. Mutating a process-wide `SET` option from connection B must never tear or mix configurations mid-query on connection A.
4. **Re-entrancy and transaction visibility in table functions.** DuckDB does not allow a running table function to execute arbitrary nested SQL on its own active `ClientContext`. Every table function must therefore choose between rewriting itself into SQL at bind time or reading input through a secondary connection—and each choice carries strict consequences for `TEMP` tables and open transactions.

---

## 2. Extension Bootstrap: `LoadInternal` Initialization Order

Both the static extension entry point (`AnofoxTabularExtension::Load`) and the loadable binary entry point (`DUCKDB_CPP_EXTENSION_ENTRY(anofox_tabular, loader)`) delegate to a single `LoadInternal(ExtensionLoader &loader)` function in `src/anofox_tabular_extension.cpp`. Its execution order is load-bearing rather than incidental:

```text
LoadInternal(loader)
  1. loader.SetDescription(...)
  2. RegisterTelemetryOptions(loader)          -- options exist before any event
     └─ Resolve opt-out: DATAZOO_DISABLE_TELEMETRY env OR pre-set DBConfig option
     └─ If enabled: SetProduct("anofox_tabular", version, "oss")
                    AssociateGroup("deployment", distinct_id)
                    CaptureExtensionLoad(...)
        Else:       SetExtensionName("anofox_tabular")  -- keeps later re-enable accurate
  3. Module registrations (Options -> Functions per module):
     ├─ [if HAVE_LIBPOSTAL] Postal (Options, Functions)
     ├─ Phonenumber (Options, Functions)
     ├─ Email (Options [also registers anofox_tab_trace_*], Functions)
     ├─ Diff, Metric, Check, CheckSuite, Profile, OutlierTree (Functions)
     ├─ Money (Options, Functions)
     ├─ VAT (Options, Functions)
     ├─ NER (Options) -> Text (Functions)
     │   -> Embed (Options, Functions) -> Extract (Options, Functions)
     │   -> Match (Functions, RecordFunctions) -> Dedupe (Functions) -> Catalogue (Functions)
     └─ PII (Options, Functions)
  4. Integration contract:
     ├─ RegisterContractVersionFunction(loader)  -- no-op if already registered by sibling
     └─ ApplyContractTags(loader)                -- mutates catalog entries registered in (3)
  5. RegisterTabularPegDialect(loader)           -- DuckDB 2.0+ only; no-op on v1.5.6
  6. datazoo::RegisterBannerOption(loader)
  7. datazoo::ShowBanner(ANOFOX_TABULAR_BANNER)  -- strictly last
```

### Key Bootstrap Invariants

- **Pre-load telemetry opt-out:** SQL `SET anofox_telemetry_enabled = false` can only run *after* `LOAD`, so it cannot suppress the load event itself. `LoadInternal` checks two pre-load opt-out channels *before* starting the telemetry queue thread: the `DATAZOO_DISABLE_TELEMETRY` environment variable (`"1"`, `"true"`, or `"yes"`) and any value pre-populated in `DBConfig` via `allow_unrecognized_options` (`AddExtensionOption` adopts pre-set values without firing the `SET` callback, so `LoadInternal` explicitly reads `db.TryGetCurrentSetting`).
- **Options precede functions and dependent modules:** `RegisterNEROptions` runs before `RegisterTextFunctions`, the embedding/extraction/matching/dedupe/catalogue registrations, and `RegisterPIIOptions`/`RegisterPIIFunctions`, because those modules read the shared `anofox_tab_text_*` and `anofox_ner_*` settings.
- **Post-registration contract tagging:** `ApplyContractTags` runs *after* every module has registered its functions because neither DuckDB v1.5.6 nor v2.0.1 copies `CreateInfo::tags` into function catalog entries during `RegisterFunction`. `SetTableFunctionTags` looks up each registered catalog entry via `loader.TryGetTableFunction` and stamps `entry->tags` directly (`src/include/anofox_function_alias.hpp`).
- **Idempotent cross-extension registration:** `RegisterContractVersionFunction` checks `loader.TryGetFunction("anofox_contract_version")` first and returns early if another DataZoo extension (`anofox-forecast`, `anofox-statistics`, etc.) already registered it—registering a second identical overload would fail extension load. `datazoo::RegisterBannerOption` likewise tolerates repeated registration across multiple extensions without clobbering an already-set `datazoo_banner = false` value.
- **Banner last:** `ShowBanner` is called at the very end of `LoadInternal` so a load that throws earlier never prints a banner. Even on success, it stays silent unless `stderr` is an interactive terminal and the stamp under `~/.duckdb` is older than a day.

---

## 3. Dual-Name Registration (`anofox_function_alias.hpp`)

Every user-facing SQL function in `anofox-tabular` is exposed under a canonical `anofox_tab_<name>` identifier and a short alias `<name>`, with **exactly two intentional exceptions**:

- `anofox_ner_status()` — registered directly without a short alias in `src/anofox_pii.cpp` (`anofox_ner_*` is already the NER namespace).
- `anofox_contract_version()` — shared cross-extension contract function registered without an alias via `RegisterScalarFunction` in `src/anofox_contract.cpp`.

All other scalar and table functions go through four helpers in `src/include/anofox_function_alias.hpp`: `RegisterScalarFunctionWithAlias`, `RegisterScalarFunctionSetWithAlias`, `RegisterTableFunctionWithAlias`, and `RegisterTableFunctionSetWithAlias`.

### Why Copy-Then-Rename Instead of Re-Specifying

An alias is created by copying the fully configured `ScalarFunction` or `TableFunction` (or every overload of a `FunctionSet`), changing only `.name`, setting `alias_info.alias_of = primary_name`, and attaching the exact same `FunctionDescription` metadata. Reconstructing the alias from a subset of fields (name, argument types, callback) is a classic source of subtle drift: it silently drops `bind_replace`, `null_handling`, `stability`, named parameters, or statistics hooks. `test/sql/anofox_alias_fidelity.test` verifies that primary and alias catalog entries stay behaviorally identical.

### Four DuckDB Engine Invariants Enforced Centrally

Centralizing registration in `src/include/anofox_function_alias.hpp` lets the extension enforce four invariants once instead of repeating them in ~100 registration sites:

1. **Scalar fallibility (`duckdb_compat::SetFallible`).** In DuckDB 2.0, any exception thrown by a scalar function not explicitly marked fallible is converted into an `INTERNAL` error (and cannot be caught by `TRY(...)`). Every scalar function registered through the helpers is marked fallible automatically (no-op on v1.5.6).
2. **Constant-vector folding (`detail::ConstantResultForConstantArguments`).** DuckDB folds scalar calls whose arguments are all constants at bind time and expects a `VectorType::CONSTANT_VECTOR` result (debug builds assert this). Because most scalar implementations fill a flat vector row by row, the helper wraps the callback so `args.AllConstant()` converts the output vector to `CONSTANT_VECTOR` (which preserves row 0 and converts `STRUCT` children too). Functions marked `FunctionStability::VOLATILE` (such as `postal_load_data()`) are deliberately skipped so they are never folded.
3. **Explicit parameter names (`detail::NameParameters`).** On DuckDB 2.0, `duckdb_functions()` displays `col0, col1, ...` unless every overload carries parameter names. `NameParameters` maps `descriptions[i]` to overload `i`, or broadcasts a single `FunctionDescription` across prefix-arity function sets where every overload takes a prefix of the same parameter list.
4. **Dual-line bind adapter (`ScalarContextBind<F>`).** Most scalar functions only need a `ClientContext &` at bind time (for telemetry or reading a session setting). DuckDB 1.5.6 passes `(ClientContext &, ScalarFunction &, vector<unique_ptr<Expression>> &)` while DuckDB 2.0 passes a `BindScalarFunctionInput &`. `ScalarContextBind<F>` supplies both static overloads so `SetBindCallback` picks the matching signature on either line.

---

## 4. Settings Snapshots, Error Guards & Tracing

### Per-Statement Setting Snapshots (`StatementSettingsState`)

Configuration options for email (`anofox_tab_email_*`), PII (`anofox_pii_*`), and NER (`anofox_ner_*` / `anofox_tab_text_*`) are process-wide or session-mutable. Reading a global singleton once per `DataChunk` would introduce two failure modes: data races against a concurrent `SET` callback, and torn query results where chunks 1–4 run with `min_confidence = 0.5` and chunks 5–8 run with `0.8`.

`src/include/anofox_statement_settings.hpp` solves this with `StatementSettingsState<SNAPSHOT>`, a subclass of DuckDB's `ClientContextState`:

```cpp
// Registered on context->registered_state under a unique key.
// First chunk of a statement populates snapshot_ under mutex_; every subsequent
// chunk (on any worker thread) receives a value copy of that same snapshot.
// QueryBegin() and QueryEnd() clear snapshot_ so the next statement sees new SETs.
```

Scalar evaluation without a client context (constant folding) falls back to taking a fresh snapshot directly. Meanwhile, phone number functions (`src/anofox_phonenumber.cpp`) snapshot `anofox_tab_phonenumber_default_region` into `PhoneBindData` at bind time, achieving the same per-statement immutability.

### Error Annotation Without Changing Exception Classes (`DATAZOO_GUARD`)

DuckDB's `TableFunction` and `ScalarFunction` callbacks accept plain C++ function pointers, not capturing lambdas or `std::function`. `datazoo-banner/include/datazoo_banner_duckdb.hpp` defines a zero-overhead compile-time trampoline:

```cpp
template <class RETURN, class... ARGS, RETURN (*FN)(ARGS...), const BannerInfo *INFO>
struct GuardedFunction<RETURN(ARGS...), FN, INFO> {
    static RETURN Call(ARGS... args) {
        try {
            return FN(std::forward<ARGS>(args)...);
        } catch (const std::exception &caught) {
            RethrowWithHint(caught, *INFO);
        }
    }
};
```

`DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MyBind)` evaluates to `&GuardedFunction<...>::Call`—a plain function pointer. When an exception escapes:

- **`INTERRUPT`, `FATAL`, and `OUT_OF_MEMORY` are rethrown untouched.** Pressing Ctrl-C is not a bug, fatal errors mean teardown is underway, and `OUT_OF_MEMORY` must never allocate strings for a footer.
- **All other exceptions preserve their exact `ExceptionType`.** `RethrowWithHint` constructs `duckdb::ErrorData(error.Type(), WithIssueHint(error.RawMessage(), info))` and calls `.Throw()`, appending the issue link *after* the diagnostic instead of wrapping it in a generic runtime error. Client code and `TRY()` continue to see the original `BinderException` or `InvalidInputException`.

### Tracing (`src/anofox_trace.cpp`)

Tracing is controlled by `anofox_tab_trace_enabled` (default `true`) and `anofox_tab_trace_level` (`trace`, `debug`, `info` [default], `warn`, `error`, `critical`, `off`), registered inside `RegisterEmailOptions` (`src/anofox_email.cpp`).

A subtle implementation detail worth knowing when reading the build files: `vcpkg.json` and `CMakeLists.txt` still pull in header-only `spdlog` (and pass its include paths to the trace OBJECT library), but `src/anofox_trace.cpp` itself has **zero runtime formatting dependency**. It stores `enabled` (`std::atomic<bool>`) and `level` (`std::atomic<int>`) with `std::memory_order_relaxed` so hot paths (`EmailValidateFunction`, `PostalParseAddressFunction`) can gate message construction behind `AnofoxTraceConfig::Get().ShouldLog(level)` at near-zero cost. When a message passes the threshold, `AnofoxTrace` composes the full `"[anofox] [<level>] <message>\n"` line *before* locking a `static std::mutex output_mutex` and writing once to `std::cerr`, preventing interleaved output lines across DuckDB worker threads. Compiling `src/anofox_trace.cpp` as its own CMake OBJECT library with cleared include directories isolates it from DuckDB's header macro surface.

### Generic C-Resource Ownership (`UniqueHandle`)

Modules wrapping C libraries (`c-ares` channels, POSIX/Win32 sockets, `libpostal` parser responses) use `UniqueHandle<HandleT, Closer, INVALID_HANDLE>` (`src/include/anofox_raii.hpp`)—a move-only RAII wrapper parameterized by a stateless closer and an invalid sentinel so cleanup runs on every exit path and double-closes are impossible by construction.

---

## 5. The Two Table-Function Execution Models

The single most important architectural distinction for both users and contributors is **how a table function reads its input table**. Across `anofox-tabular`, table functions fall into two fundamental execution models, plus a deliberate hybrid pattern for `run_checks` and `profile_summary`.

### Model A: `bind_replace` SQL Rewrites

Used by:
- All individual data-quality metrics & checks (`src/anofox_metric.cpp`: `volume`, `null_rate`, `distinct_count`, `zscore`, `iqr`, `schema_check`, `freshness`; `src/anofox_check.cpp`: `regex_match`, `values_in_set`, `agg_check`, `duplicate_count`, `occurrence`, `match_rate`, `compliance`, `semantic_check`, `rel_count_change`, `metric_anomaly_iqr`, `rolling_values_in_set`, and their `_events` companions).
- Inline check suites (`src/anofox_check_suite.cpp`: `run_checks_spec`; table-backed `run_checks` is hybrid—see below).
- All diffing functions (`src/anofox_diff.cpp`: `diff_joindiff`, `diff_hashdiff`, `diff_schema`).
- `profile_semantic_types` (`src/anofox_profile.cpp`; `profile_summary` is hybrid—see below).
- Text table functions (`src/anofox_text_catalogue.cpp`, `src/anofox_text_match_records.cpp` for `text_match_records` and `text_match_types`, and `src/anofox_text_dedupe.cpp` for `text_dedupe_clusters`—note that `text_dedupe_clusters` reads its input relation via `bind_replace` so `TEMP` input tables work, while `src/include/anofox_text_dedupe_candidates.hpp` opens a private sibling connection solely to index `temp.main.__anofox_dedupe_vecs` for ANN blocks `> 2048` on DuckDB 2.0+; see [Ch. 06](06-local-text-models-and-dedupe.md)).

**How it works:** During binding, DuckDB invokes `TableFunction::bind_replace(ClientContext &, TableFunctionBindInput &)` instead of binding a custom scan operator. The extension:

1. Validates arguments at bind time (`RequireNameArgument`, `ValidateRate`, `ValidateFiniteDouble`, etc.).
2. Resolves the target relation's schema in the *caller's* `ClientContext` via `RequireRelationColumns` (`src/anofox_sql_utils.cpp`), which creates a scratch `Binder::CreateBinder(context)` and binds `SELECT * FROM <ref> LIMIT 0` without scanning any rows.
3. Generates a standard DuckDB SQL query, quoting every identifier via `QuoteSqlIdentifier`, every string literal via `EscapeSqlStringLiteral`, and every table reference via `BuildQueryTableRef`.
4. Parses the query with `ParseSubquery` (verifying it yields exactly one `SelectStatement`) and returns a `SubqueryRef`.

DuckDB then optimizes and executes that `SubqueryRef` as if the user had written the SQL directly.

**Subtle invariants in generated SQL (`src/anofox_sql_utils.cpp`):**

- **CTE shadowing prevention (`__anofox_` prefix):** In SQL, a CTE name shadows a base table of the same name. Every CTE in generated SQL is prefixed with `__anofox_` (`__anofox_daily`, `__anofox_vals`, `__anofox_stats`) so running a check on a user table literally named `daily` never causes the query to read its own CTE instead of the table.
- **Escaped quotes in relation names (`BuildQueryTableRef`):** Normally, a table name is referenced as `query_table('...')` so DuckDB supports tables, views, schemas, attached catalogs, and Parquet/CSV files uniformly. However, DuckDB v1.5.6's `QualifiedName::Parse` inside `query_table()` drops escaped double quotes (`""`) inside quoted identifiers. When `table_name` contains `"` and `SplitQualifiedName` splits it into 1–3 valid parts, `BuildQueryTableRef` emits properly double-quoted identifier segments directly instead of `query_table(...)`.
- **Automatic `TEMP` table and open-transaction support:** Because the `SubqueryRef` executes inside the caller's own query plan and `DuckTransaction`, `TEMP` tables, views, files, and uncommitted changes inside `BEGIN ... COMMIT` work transparently.

### Model B: Native C++ Scans via Sibling Connections

Used by:
- Anomaly detection (`anofox_isolation_forest.cpp`, `anofox_dbscan.cpp`, `anofox_outlier_tree.cpp` — IF and DBSCAN are registered from `src/anofox_metric.cpp`).
- Table-wide PII scans (`pii_scan_table`, `pii_audit_table` in `src/anofox_pii.cpp`).
- Per-column profiling & correlation matrices (`profile_table`, `profile_correlations` in `src/anofox_profile.cpp`), which execute dynamic per-column/per-pair SQL queries over a secondary connection and stream rows in C++. (See also the Hybrid section below for `profile_summary`, which uses `bind_replace` for its final query but opens a bind-time sibling connection and therefore enforces the same `TEMP`-table and uncommitted-write rejections.)

**Why a sibling connection is required:** While DuckDB is inside a table function's `Bind` or `Execute` callback, the caller's `ClientContext` already has an active query in flight and cannot recursively run a nested SQL query. To read the input table's rows into C++ structures (trees, neighborhoods, PII batches), the function opens a secondary connection on the same `DatabaseInstance` via `OpenSiblingConnection(context)` (`src/anofox_sql_utils.cpp`).

**What `OpenSiblingConnection` inherits—and what it refuses to copy:**

- **Copied (`SET SESSION`):** The caller's `search_path` (`SET schema` / `USE` / `SET search_path`) and `INHERITED_SESSION_SETTINGS` (`TimeZone`, `Calendar`), so unqualified table names resolve identically and `TIMESTAMPTZ` values render in the caller's timezone. Using `SET SESSION` ensures an option mutation never leaks globally.
- **Deliberately NOT copied:** Settings that alter SQL semantics assumed by internal queries (such as `integer_division`).

**Why `TEMP` tables and uncommitted writes fail closed:**

A sibling `Connection(*context.db)` gets its own empty temporary catalog and its own snapshot transaction. Without explicit guards, it would either throw a confusing "table does not exist" error on a `TEMP` table or—far worse—silently analyze stale committed data while ignoring `INSERT`/`UPDATE`/`DELETE` statements the user just ran inside `BEGIN ... COMMIT`.

`src/anofox_sql_utils.cpp` enforces two fail-closed bind-time checks:

1. **`RejectTempTable`:** Looks up `table_name` in the caller's catalog (`LookupRelation`); if `relation.found && relation.is_temp`, throws `BinderException("TEMP tables are not supported by <fn>; use a regular table ...")`. (`pii_scan_table` and `pii_audit_table` in `src/anofox_pii.cpp` check `IsTempRelation` directly when their sibling `LIMIT 0` probe fails and throw `InvalidInputException` with the same remediation hint.)
2. **`RejectUncommittedChanges`:** If `!context.transaction.IsAutoCommit() && context.transaction.HasActiveTransaction()` and `MetaTransaction::Get(context).ModifiedDatabase()` is non-null, throws `BinderException("<fn> reads the last committed data, but this transaction has uncommitted changes; call it after COMMIT, or outside a transaction")`. Autocommit queries and read-only transactions pass cleanly.

**Cancellation forwarding (`SiblingInterruptForwarder`):**

Ctrl-C or `Connection::Interrupt()` sets the interrupt flag on the *caller's* `ClientContext`, not on the sibling `Connection`. A long aggregate or scan on the sibling connection would otherwise run to completion after cancellation. `SiblingInterruptForwarder` (`src/anofox_sql_utils.cpp`) spawns a lightweight watcher thread polling `context_.IsInterrupted()` every `20 ms` and calling `sibling_.Interrupt()` whenever the caller is interrupted; it is declared *after* the sibling connection so RAII destroys and joins the watcher before the connection closes. Long C++ compute loops complement this with `ThrowIfInterrupted(context)`.

**Row-level `id_column` passthrough (`src/anofox_id_column.cpp`):**

Row-level anomaly functions accept `id_column := '<col>'`. `BindIdColumn` validates that the selected `output_mode` is row-level, resolves the column case-insensitively against the source table via `LIMIT 0` on a sibling connection, rejects collisions with existing output column names, and `InsertIdColumn` splices the column immediately after `row_id` (position 1) with its native DuckDB `LogicalType`.

### The Hybrid Cases: `run_checks` and `profile_summary`

Two table functions combine a `bind_replace` SQL rewrite with bind-time reads:

- **`profile_summary('t')` (`src/anofox_profile.cpp`):** Rewrites its final row-count and duplicate-row computation into `bind_replace` SQL, but opens a sibling connection at bind time to introspect columns and compute `total_nulls`. Consequently, `ProfileSummaryBindReplace` calls `RejectTempTable` and `RejectUncommittedChanges` up front—giving it Model B's transaction and `TEMP`-table boundaries despite returning a `SubqueryRef`.
- **`run_checks('dq_checks')` (`src/anofox_check_suite.cpp`):** Its *output* is a pure `bind_replace` `UNION ALL` query—so every **target table** being checked can be a `TEMP` table, a view, a Parquet file, or hold uncommitted writes in an open transaction. However, to *construct* that `UNION ALL` at bind time, `run_checks` must read the rows of `dq_checks` itself during `BindReplace`.

Rather than forcing all `run_checks` callers onto a sibling connection, `ReadCheckSpecs` implements a two-tier strategy:

1. **In-transaction storage scan (`ScanChecksTableInTransaction`):** Calls `LookupRelationEntry(context, checks_table)`. If the entry is a `CatalogType::TABLE_ENTRY` with `table.IsDuckTable()` and none of the required/optional check-definition columns is a generated column, `run_checks` scans `table.GetStorage()` directly using `DuckTransaction::Get(context, table.ParentCatalog())` and `storage.InitializeScan` / `storage.Scan`—the exact storage scan primitive DuckDB's own table scan uses, without starting a nested query. **Consequence:** regular tables, `TEMP` checks tables, attached DuckDB database tables, and uncommitted `BEGIN; INSERT INTO dq_checks ...; SELECT * FROM run_checks('dq_checks'); ROLLBACK;` definitions are all visible directly inside the caller's transaction.
2. **Sibling-connection fallback (`ReadChecksThroughConnection`):** If `checks_table` is a view, a Parquet/CSV file, a table from a foreign catalog, or a DuckDB table with a generated check column, `ScanChecksTableInTransaction` returns `false` and `ReadCheckSpecs` falls back to `OpenSiblingConnection`. That fallback enforces the standard sibling-connection invariants: `TEMP` views and uncommitted caller writes are rejected with actionable `BinderException` messages (suggesting a regular view or a checks table instead).

### Side-by-Side Comparison

| Property | Model A: `bind_replace` SQL Rewrite | Model B: Native C++ / Sibling Connection | Hybrid: `run_checks` / `profile_summary` |
|---|---|---|---|
| **Examples** | `volume`, `null_rate`, `agg_check`, `diff_joindiff`, `run_checks_spec`, `profile_semantic_types`, `text_match_records`, `text_match_types`, `text_dedupe_clusters` | `isolation_forest`, `dbscan`, `outlier_tree`, `pii_scan_table`, `pii_audit_table`, `profile_table`, `profile_correlations` | `run_checks('dq_checks')`, `profile_summary('t')` |
| **Execution engine** | DuckDB SQL optimizer & vectorized pipelines | C++ compute loop (or per-column sibling queries) streaming `DataChunk`s | Bind-time scan/sibling read + `bind_replace` SQL at run |
| **`TEMP` tables** | Supported | Rejected (`RejectTempTable` → `BinderException`; PII scans → `InvalidInputException` via `IsTempRelation`) | `run_checks`: supported for target tables AND DuckDB checks tables, rejected for `TEMP` checks views · `profile_summary`: rejected (`RejectTempTable`) |
| **Open `BEGIN` writes** | Visible in caller transaction | Rejected (`RejectUncommittedChanges`) | `run_checks`: visible for target tables AND DuckDB checks tables, rejected for checks views · `profile_summary`: rejected (`RejectUncommittedChanges`) |
| **DuckDB pushdown / parallelism** | Full native SQL parallelism | C++ internal parallelism (or single-connection sequential) | Full native SQL parallelism for rewritten query |
| **Cancellation** | Native DuckDB interrupt | `SiblingInterruptForwarder` (20 ms poll) + `ThrowIfInterrupted` | Native DuckDB interrupt (`profile_summary` bind-time sibling also uses `SiblingInterruptForwarder`) |

---

## 6. Source Map

| File | Key Symbols & Role |
|---|---|
| `src/anofox_tabular_extension.cpp` | `LoadInternal`, `RegisterTelemetryOptions`, `IsTelemetryDisabledByEnv`, `ANOFOX_TABULAR_BANNER` |
| `src/include/anofox_function_alias.hpp` | `RegisterScalarFunctionWithAlias`, `RegisterTableFunctionSetWithAlias`, `ScalarContextBind`, `ConstantResultForConstantArguments`, `SetTableFunctionTags` |
| `src/include/anofox_statement_settings.hpp` | `StatementSettingsState<SNAPSHOT>`, `StatementSettings`, `StatementContext` |
| `datazoo-banner/include/datazoo_banner_duckdb.hpp` | `DATAZOO_GUARD`, `DATAZOO_GUARDED_BLOCK`, `GuardedFunction`, `RethrowWithHint`, `RegisterBannerOption` |
| `src/anofox_trace.cpp`, `src/include/anofox_trace.hpp` | `AnofoxTraceConfig`, `AnofoxTrace`, `AnofoxLogLevel` (options registered in `src/anofox_email.cpp`) |
| `src/include/anofox_raii.hpp` | `UniqueHandle<HandleT, Closer, INVALID_HANDLE>` |
| `src/anofox_sql_utils.cpp`, `src/include/anofox_sql_utils.hpp` | `BuildQueryTableRef`, `QuoteSqlIdentifier`, `ParseSubquery`, `RequireRelationColumns`, `OpenSiblingConnection`, `RejectTempTable`, `RejectUncommittedChanges`, `SiblingInterruptForwarder` |
| `src/anofox_id_column.cpp` | `BindIdColumn`, `InsertIdColumn`, `AddIdColumnParameter` |
| `src/anofox_check_suite.cpp` | `ScanChecksTableInTransaction`, `ReadChecksThroughConnection`, `ReadCheckSpecs` |
| `CMakeLists.txt` | `HAVE_LIBPOSTAL`, isolated trace & telemetry OBJECT targets, `DATAZOO_BANNER_TELEMETRY`, Catch2 test registration |

> **See in practice**
> - **Track 1 Guides:** [01 Getting Started](../guides/01-getting-started.md) · [06 Python](../guides/06-python.md)
> - **API & Reference:** [00 Conventions](../api/00-conventions.md) · [Configuration](../reference/configuration.md) · [Network & Privacy](../reference/network-and-privacy.md)
> - **Tests:** [anofox_alias_fidelity.test](../../test/sql/anofox_alias_fidelity.test) · [anofox_check_suite_transaction.test](../../test/sql/anofox_check_suite_transaction.test) · [anofox_column_resolution.test](../../test/sql/anofox_column_resolution.test) · [test_anofox_raii.cpp](../../test/cpp/test_anofox_raii.cpp)
