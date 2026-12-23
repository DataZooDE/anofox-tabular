> **Architecture (Track 2)** · [Previous: Ch. 03 PII & NER Engine](03-pii-and-ner-engine.md) · [Architecture Hub](README.md) · [Next: Ch. 05 Anomaly Detection, Diffing & Profiling](05-anomaly-detection-and-diffing.md)

# Chapter 04 — Data Quality Engine, Suites & Integration Contract

> **What this chapter covers:** How `anofox-tabular`'s data-quality checks compile into exact, overflow-safe, timezone-independent SQL at bind time; why `NaN`/`±Inf` behave differently in outlier checks vs. aggregate assertions; how SCD2 `±infinity` dates, UTC normalization, and `fill_missing_days` work; how `run_checks` and `run_checks_spec` isolate errors; why `ON VIOLATION` wraps predicates in fail-closed `COALESCE`; and how the cross-extension Integration Contract exposes schemas to downstream tools.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../assets/dq-pipeline-flow-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="../assets/dq-pipeline-flow-light.svg">
  <img alt="Dual data quality paths: dataset check suites producing the 11-column contract and events output, and row-level ON VIOLATION filtering with fail-closed COALESCE into DROP, TAG, and QUARANTINE" src="../assets/dq-pipeline-flow-light.svg" width="880">
</picture>

---

## 1. The Engineering Problem

Writing ad-hoc SQL assertions looks deceptively simple until production edge cases hit:

- **Silent numerical corruption:** Casting a 19-digit `BIGINT` or `DECIMAL(18,2)` to `DOUBLE` collapses adjacent values above $2^{53}$ into identical floats; summing `HUGEINT` or wide `DECIMAL(38,s)` columns in DuckDB can throw `Overflow in HUGEINT addition` depending on *row order* (`6e37, 6e37, -6e37`); and a single `NaN` poisons `AVG`/`STDDEV`/`QUANTILE_CONT`.
- **Temporal drift:** `CAST(timestamptz AS TIMESTAMP)` and `current_date` depend on whether the `icu` extension is loaded and what session `TimeZone` is active. Slowly Changing Dimension Type 2 (SCD2) tables routinely use `'infinity'::TIMESTAMP` for open current rows, which breaks `MAX(updated_at)` freshness checks if left unfiltered.
- **SQL three-valued logic traps:** In row-level filtering, `WHERE pred` silently drops `NULL` rows, while `WHERE NOT pred` *also* drops `NULL` rows—making naive `DROP` and `QUARANTINE` views lose `NULL`-evaluating records between the cracks.
- **Suite fragility:** One broken check (a renamed column or bad regex) in a 50-check suite must not abort the remaining 49 checks.

All direct metrics (`src/anofox_metric.cpp`), checks (`src/anofox_check.cpp`), and suites (`src/anofox_check_suite.cpp`) run as `bind_replace` SQL rewrites (see [Ch. 01](01-extension-architecture.md#model-a-bind_replace-sql-rewrites)) so DuckDB optimizes and parallelizes every scan while the C++ binder enforces these numerical, temporal, and structural invariants before generating a single line of SQL.

---

## 2. Bind-Time Validation & Exact Numerical Semantics

### Fail-Fast Bind Validation

Before DuckDB touches a data page, every check validates its inputs in C++:

- **Identifiers & columns:** `RequireNameArgument` rejects `NULL`/blank table or column names; `RequireRelationColumns` binds `SELECT * FROM <ref> LIMIT 0` in the caller's context (supporting `TEMP` tables, views, and files) and resolves column names case-insensitively (`MatchColumnNames`); `RequireNumericColumn` rejects non-numeric columns on statistical checks.
- **Bounds & rates:** `ValidateFiniteDouble`, `ValidateNonNegative`, `ValidateRate` (`[0, 1]`), and `ValidateThresholdOrder` (`lower <= upper`) reject invalid thresholds immediately. `NormalizeBoundThreshold` treats `-Inf` as an unbounded lower threshold (`NULL`) and `+Inf` as an unbounded upper threshold (`NULL`), while rejecting `NaN` or inverted infinities (`+Inf` lower / `-Inf` upper).
- **Direct RE2 regex validation (`ValidateRegexPattern`):** DuckDB v2.0.1 deferred invalid constant regex errors in `regexp_matches` from bind time to execution time. `ValidateRegexPattern` (`src/anofox_check.cpp`) therefore compiles the pattern directly with `duckdb_re2::RE2` at bind time so invalid regexes fail consistently on both DuckDB 1.5.6 and 2.0.
- **Single-expression SQL validation (`ParseSingleExpression`):** Caller expressions in `compliance`, `params.expression`, and `filter_expr` are parsed via `ParseWithContextSettings(context, "SELECT " + expr)` and verified to contain exactly one `SelectNode` expression with no `FROM`, `WHERE`, `GROUP BY`, `HAVING`, `QUALIFY`, CTEs, modifiers, or alias, then re-serialized via `ToString()` (stripping trailing comments so nothing can break out of generated parentheses). Expressions still execute with the caller's privileges.

### `NaN` / `±Inf` Asymmetry: Outlier Checks vs. Aggregate Checks

Non-finite IEEE 754 floats (`NaN`, `+Inf`, `-Inf`) mean different things for outlier discovery than for aggregate assertions, so the engine deliberately treats them asymmetrically:

| Check Family | Behavior on `NaN` / `±Inf` | Rationale & Implementation |
|---|---|---|
| **`zscore`, `iqr`** (`src/anofox_metric.cpp`) | **Ignore in statistics, count in message** | Filters `__anofox_vals AS (SELECT val FROM __anofox_all_vals WHERE isfinite(val))` and reports `'; N NaN/Inf value(s) ignored'`. Leaving `NaN` in would turn `AVG`/`STDDEV`/`Q3` into `NaN` and flag every normal row as an outlier. |
| **`agg_check` & suite `agg`** (`src/anofox_check.cpp`) | **Fail loudly (`status = 'fail'`)** | `BuildFiniteAggregateExpr` computes `AGG(...) FILTER (WHERE isfinite(...))` (preventing DuckDB's `STDDEV` out-of-range crash on `NaN`/`Inf`), then returns `CAST('nan' AS DOUBLE)` whenever `nonfinite_count > 0`, hitting `WHEN isnan(value) THEN 'fail'`. An aggregate assertion must never silently pass on corrupted floats. |

### Exact Centering, Exact Comparisons & Order-Independent Split 128-Bit Sums

Three numerical safeguards protect wide integer and `DECIMAL` columns in `src/anofox_sql_utils.cpp` and `src/anofox_check.cpp`:

1. **Exact centering for spread statistics (`ExactCenteringType`, `CenteringReferenceSQL`):** A `BIGINT` or `DECIMAL` above $2^{53}$ loses its low bits when cast directly to `DOUBLE` (`9007199254740992` and `9007199254740993` become equal, making `STDDEV` report a constant column!). For integer types (`TINYINT`..`HUGEINT`, `UTINYINT`..`UBIGINT`), `zscore` and `iqr` first shift by the overflow-free `HUGEINT` midpoint `(MIN(x) // 2 + MAX(x) // 2)`; for `DECIMAL(w,s)`, they shift in `DECIMAL(38,s)` by `MIN(x)`. Differences are then cast to `DOUBLE` (spread and z-scores are shift-invariant) and location outputs (`mean`, `q1`, `q3`, bounds) add the reference back.
2. **Exact aggregate comparisons (`BuildAggregateSQL`):** `MIN`, `MAX`, and `SUM` on integer or `DECIMAL` columns (plus `MEDIAN` on `DECIMAL`) compute in `HUGEINT` or `DECIMAL(38,s)` and compare against the exact decimal text of the threshold (`BoundViolationSQL`), avoiding binary `DOUBLE` drift like `918624.94999999995`.
3. **Order-independent split 128-bit sums (`IsWideSumAggregate`, `BuildSplitSumSQL`):** DuckDB accumulates `SUM`/`AVG` of `HUGEINT` and wide `DECIMAL(w > 18)` in a 128-bit `HUGEINT` and throws `Overflow in HUGEINT addition` the moment any partial sum overflows—which depends on row order (`6e37, 6e37, -6e37` can fail even though the true sum `6e37` fits!). `WideSumRiskColumnSQL` first checks whether `GREATEST(SUM(pos), SUM(neg)) >= 9.9e37 / 10^scale` in `DOUBLE`. When safe, DuckDB's native aggregate runs at full speed. When at risk, `BuildSplitSumSQL` splits each unscaled `HUGEINT` $u$ into its high and low 64-bit halves:

```text
high_sum = SUM(u >> 64)
low_sum  = SUM(u & (2^64 - 1))
high     = high_sum + (low_sum >> 64)
low      = low_sum  & (2^64 - 1)
exact    = high * 2^64 + low    (valid iff high in [-2^63, 2^63 - 1] and |exact| < 10^38 for DECIMAL)
```

Neither split sum can overflow below $2^{63}$ rows, making overflow strictly order-independent: exact sums that fit succeed regardless of row order, while genuine overflows raise a deterministic error (or an `'error'` row inside `run_checks`).

---

## 3. Temporal Semantics: `±infinity`, UTC Normalization & Rolling Windows

### SCD2 `±infinity` Dates and Timestamps (`InfiniteTimeSQL`)

Data warehouses routinely represent open-ended Slowly Changing Dimension Type 2 (SCD2) intervals with `valid_to = 'infinity'::TIMESTAMP` or `DATE 'infinity'`. Treating `'infinity'` as a real update timestamp makes `freshness` pass forever; bucketing it as a date breaks rolling calendar windows.

`InfiniteTimeSQL` (`COALESCE(NOT isfinite(col), FALSE)`, using `TRY_CAST` for `VARCHAR`) excludes `±infinity` rows from `freshness`, `rel_count_change`, `metric_anomaly_iqr`, and `rolling_values_in_set`, and appends the ignored count to `message` (`'. N row(s) with an infinite timestamp ignored'`). Conversely, passing `'infinity'` as a query parameter (`reference_date`, `reference_time`, `start_date`, `end_date`) is rejected at bind time because infinity has no trailing window or age.

### ICU- and Timezone-Independent UTC Normalization

DuckDB changes how `CAST(timestamptz AS TIMESTAMP)` and `current_date` behave depending on whether the optional `icu` extension is loaded and what session `TimeZone` is configured. `src/anofox_sql_utils.cpp` eliminates that divergence completely:

| Input Column Type | `UtcTimestampSQL` / `UtcDateSQL` Expression | Why |
|---|---|---|
| `TIMESTAMPTZ` | `make_timestamp(epoch_us(col))` (then `CAST(... AS DATE)` for dates) | `epoch_us` of an instant is timezone-independent; `make_timestamp(BIGINT)` always constructs a plain UTC `TIMESTAMP`, identical with or without ICU. |
| `TIMESTAMP` / `DATE` | `CAST(col AS TIMESTAMP)` / `CAST(col AS DATE)` | Taken as UTC as stored. |
| `VARCHAR` | `CASE WHEN <TextHasZoneSQL> THEN make_timestamp(epoch_us(TRY_CAST(col AS TIMESTAMPTZ))) ELSE TRY_CAST(col AS TIMESTAMP/DATE) END` | Strings carrying a time-of-day plus offset/zone (`'2026-10-29 04:00:00+02'`, `'...Z'`) resolve to their true UTC instant (plain `CAST AS TIMESTAMP` would silently drop `+02`!); zone-less strings parse as UTC (casting to `TIMESTAMPTZ` would shift them by session TZ). Unparseable strings yield `NULL` and are counted as skipped rows rather than failing the query. |
| Current time (`UtcNowSQL`) | `make_timestamp(epoch_us(now()))` | Avoids `current_date` / `today()`, which depend on ICU and session `TimeZone`. |

In `freshness`, a `latest_timestamp` *after* `reference_time` (`age_seconds < 0`) passes (data is not stale) but appends an explicit clock-skew / timezone-mismatch warning to `message`; an empty table or all-NULL timestamp column **fails** (unlike rate/count checks that pass trivially on empty inputs) because freshness cannot be proved without data.

### Rolling Windows, `fill_missing_days`, Date Ranges & `_events` Companions

All three time-aware checks (`rel_count_change`, `metric_anomaly_iqr`, `rolling_values_in_set` in `src/anofox_check.cpp`) follow a single-scan CTE architecture:

1. Scan the input relation **once** into per-day aggregates (`__anofox_daily` or `__anofox_dv`), excluding `NULL` and `±infinity` dates.
2. Materialize `__anofox_ref`: either one row (`COALESCE(reference_date, MAX(d))`) or, when `start_date := ...` and `end_date := ...` are supplied together, an inclusive daily series via `generate_series(start_date, end_date, INTERVAL '1 day')`. `window_days` is bounded to `[1, MAX_WINDOW_DAYS = 36500]`.
3. Join each reference day against its rolling window without rescanning the base table:
   - **`rel_count_change`** (default `window_days = 7`, bounds `[-0.5, 0.5]`): Compares `ref_d`'s row or `COUNT(DISTINCT count_column)` count against the strictly preceding window `[ref_d - window_days, ref_d)`.
     - **`fill_missing_days = false` (default):** Averages only days that have rows (`AVG(c)`).
     - **`fill_missing_days = true` (`BuildRelCountBaselineSQL`):** Divides `SUM(c)` by `calendar_days = GREATEST(ref_d - GREATEST(ref_d - window_days, MIN(d)), 0)`. Days without rows *after* history begins count as `0` (so an outage drags down the baseline accurately), while days *before* the table's earliest data `MIN(d)` are never miscounted as outages.
   - **`metric_anomaly_iqr`** (default `window_days = 30`, `k = 1.5`, `mode = 'both'|'upper'|'lower'`): Computes `Q1`/`Q3` via `QUANTILE_CONT` over `[ref_d - window_days, ref_d)` and flags `metric_value < Q1 - k*IQR` or `> Q3 + k*IQR`. In row-count mode (`metric_column` NULL), a reference day with no rows evaluates to `0` (`COALESCE(..., 0)`) so a halted feed triggers an anomaly instead of passing trivially.
   - **`rolling_values_in_set`** (default `window_days = 7`, `min_rate = 1.0`): Evaluates the trailing inclusive window `(ref_d - window_days, ref_d]` and returns up to `SAMPLE_LIMIT = 5` lexicographically sorted distinct offending values.
4. **`_events` companions (`WrapAsEventsSQL`):** `rel_count_change_events`, `metric_anomaly_iqr_events`, and `rolling_values_in_set_events` call the exact same SQL builder (`Build*SQL`) and wrap it in a projection filtering `WHERE status IN ('fail', 'warn')` into the 7-column contract `events` schema (`ds, kind, label, severity ['alarm'|'warning'], value, threshold, series`), ordered by `ds`.

---

## 4. Check Suites (`run_checks` & `run_checks_spec`) and Date Tokens

Implemented in `src/anofox_check_suite.cpp`.

### Three Definition Sources, One Unified Execution Engine

Every check suite—whether stored in a table, a view/file, or passed inline as JSON—converges on `ExecuteCheckSpecs`:

1. **`run_checks('table')` on a DuckDB table (`ScanChecksTableInTransaction`):** Scans `table.GetStorage()` directly using the caller's `DuckTransaction` (provided none of the 10 check-spec columns is a generated column). Regular tables, `TEMP` tables, attached DuckDB tables, and uncommitted writes inside `BEGIN ... COMMIT` are all visible.
2. **`run_checks('view_or_file')` (`ReadChecksThroughConnection`):** Views, Parquet/CSV files, foreign catalogs, and tables with generated columns fall back to `OpenSiblingConnection` (rejecting `TEMP` views and uncommitted caller writes; see [Ch. 01](01-extension-architecture.md#the-hybrid-cases-run_checks-and-profile_summary)).
3. **`run_checks_spec('<json array>')` (`ParseCheckSpecsJson`):** Parses an inline JSON array of check objects using DuckDB's bundled `duckdb_yyjson`—requiring **zero** dependency on the optional `json` SQL extension. Accepts `params` either as a nested JSON object or as a JSON-encoded string. This is also the exact target to which DuckDB 2.0 `TABULAR CHECK ON t (...)` lowers (see [Ch. 07](07-duckdb-compat-and-peg-dialect.md)).

### Error Isolation, Strict Keys & Status Semantics

- **16 supported suite check types:** `volume`, `null_rate`, `distinct_count`, `duplicate_count`, `regex_match`, `values_in_set`, `agg`, `compliance`, `semantic_check`, `freshness`, `occurrence`, `match_rate`, `rel_count_change`, `metric_anomaly_iqr`, `rolling_values_in_set`, `schema_check`. Direct-only types (`zscore`, `iqr`, `*_events`) and the alias mismatch `agg_check` produce dedicated guidance messages (`DirectOnlyCheckTypeMessage`). `semantic_check` enforces `allow_remote := false` by default (bind-time + runtime `decide_models()` check) so column values are never sent to hosted models without explicit opt-in.
- **Strict and inclusive bounds (`lower_exclusive` / `upper_exclusive`):** Optional JSON booleans in `run_checks_spec` (emitted by `TABULAR CHECK` for `>` and `<`) switch both `DOUBLE` and exact aggregate comparisons from inclusive (`>=`/`<=`) to strict (`>`/`<`), so `VOLUME > 0` fails on an empty table and `NULL_RATE(x) < 0.05` fails at `0.05`. Unbounded row-level rules in `TABULAR CHECK` suite mode require a bound or `WARN`.
- **Typo prevention (`ValidateParamsKeys`):** Every JSON key inside `params` is checked against the per-type whitelist plus common `fail_on_empty` (disallowed on `schema_check`). A typo like `"refernce_date"` produces an `'error'` row instead of silently falling back to the default.
- **Unique names (`ValidateUniqueCheckNames`):** Duplicate `check_name` entries mark every conflicting check as `'error'` so result histories remain unambiguous.
- **Per-check `BindProbe` isolation:** Each check builds its SQL branch and runs `BindProbe(context, sql)` inside a `try/catch`. Missing tables, missing columns, invalid regexes, or binder errors turn *only* that check into an `'error'` row (`BuildErrorRowSQL`), while `INTERRUPT`, `FATAL`, and `INTERNAL` exceptions still propagate. Runtime errors inside `filter_expr` are isolated per row via `TolerantBooleanSQL`.
- **Uniform 11-column result contract:** Every branch projects `(run_ts, check_name, check_type, table_name, column_name, identifier, value, lower_threshold, upper_threshold, status, message)`, combined with `UNION ALL` and ordered deterministically by `check_name NULLS LAST, identifier NULLS LAST`. Setting `monitor_only = true` maps threshold violations from `'fail'` to `'warn'`.

### UTC Date Tokens (`SubstituteDateTokens`)

Inside `filter_expr`, `params.reference_date`, and `params.reference_time`, `run_checks` and `run_checks_spec` expand `${today}`, `${yesterday}`, `${today+N}`, `${today-N}`, `${yesterday+N}`, and `${yesterday-N}` (with 1–6 digit offsets `N`). Each token expands to `CAST(make_timestamp(epoch_us(now())) AS DATE) ± N`—strictly UTC and free of ICU or session-timezone drift. Unknown or unterminated tokens turn the offending check into an `'error'` row.

---

## 5. Row-Level Filtering: `ON VIOLATION TAG | DROP | QUARANTINE`

Dataset assertions (`run_checks` / `run_checks_spec`) summarize a table into status rows. Data pipelines also need Delta Live Tables (DLT)-style **row-level gates** that route individual rows inline. On DuckDB 2.0+, the `tabular` PEG dialect (`src/anofox_peg_dialect.cpp`, `BuildCheckViolationStmt`) adds `ON VIOLATION TAG | DROP | QUARANTINE` to `TABULAR CHECK`:

```sql no-run
-- DuckDB 2.0+
SET current_dialect = 'tabular';
TABULAR CHECK ON orders (
    has_customer:    not_null(customer_id),
    positive_amount: amount > 0
) ON VIOLATION QUARANTINE;
```

### Why Fail-Closed `COALESCE` Is Mandatory

Dataset-only rules (`volume`, `null_rate`, `agg`, `freshness`, `ROLLING_VALUES(...)`, etc.) are rejected at parse/transform time (`IsDatasetOnlyCheckType`) because they cannot be evaluated on a single row. Conversely, row-only `not_null(col)` is rejected in dataset-suite mode unless `ON VIOLATION` is present.

Every row-level predicate `pred` is lowered by `BuildCheckViolationStmt` as:

```text
safe_pred_i  = COALESCE(CAST((pred_i) AS BOOLEAN), FALSE)
all_pass     = (safe_pred_1 AND safe_pred_2 AND ...)
failed_list  = list_filter([
                 CASE WHEN NOT safe_pred_1 THEN '<name_1>' END,
                 CASE WHEN NOT safe_pred_2 THEN '<name_2>' END, ...
               ], lambda x: x IS NOT NULL)
```

Wrapping every predicate in `COALESCE(..., FALSE)` enforces **fail-closed three-valued logic**: if `amount` is `NULL`, `amount > 0` evaluates to SQL `UNKNOWN` (`NULL`), which becomes `FALSE` (a violation). Without `COALESCE`, `WHERE amount > 0` would drop the `NULL` row from `DROP`, while `WHERE NOT (amount > 0)` would *also* drop it from `QUARANTINE`—silently losing data. With fail-closed `COALESCE`:

| Mode | Lowered Standard SQL (`BuildCheckViolationStmt`) | Partition Invariant |
|---|---|---|
| **`DROP`** | `SELECT * FROM <src> WHERE <all_pass>` | Clean rows only (original schema unchanged) |
| **`TAG`** | `SELECT *, <all_pass> AS _check_passed, <failed_list> AS _failed_checks FROM <src>` | Every input row preserved; `_check_passed` is strictly non-NULL `BOOLEAN` |
| **`QUARANTINE`** | `SELECT *, <failed_list> AS _failed_checks FROM <src> WHERE NOT <all_pass>` | Strict complement of `DROP`: `COUNT(DROP) + COUNT(QUARANTINE) == COUNT(source)`, even when `<src>` already contains a `_failed_checks` column |

Adding `SQL` (`TABULAR CHECK SQL ON orders (...) ON VIOLATION ...`) wraps the generated SQL in a single-row `SELECT '<sql>' AS sql` audit query instead of executing it (see [Ch. 07](07-duckdb-compat-and-peg-dialect.md)).

---

## 6. Cross-Extension Integration Contract (`src/anofox_contract.cpp`)

Multiple DataZoo extensions (`anofox-tabular`, `anofox-forecast`, `anofox-statistics`, `anofox-visualization`) run inside the same DuckDB database. Downstream consumers such as `anofox_plot` need to recognize which table functions produce check summaries, correlation matrices, or event streams without hardcoding a fragile list of function names.

`src/anofox_contract.cpp` implements Integration Contract version **`"1"`** (`ANOFOX_CONTRACT_VERSION`) via two catalog mechanisms:

1. **Shared version scalar (`anofox_contract_version()`):** Registered without an alias and guarded by `loader.TryGetFunction("anofox_contract_version")` so whichever DataZoo extension loads first registers it once and subsequent extensions skip cleanly. Always writes a `VectorType::CONSTANT_VECTOR` containing `'1'`.
2. **Post-registration catalog tags (`ApplyContractTags`):** Runs after all modules register, calling `SetTableFunctionTags` on both the canonical `anofox_tab_*` name and its short alias to set `{'anofox.output': '<schema>', 'anofox.contract': '1'}` in `duckdb_functions().tags`:

| Contract Schema (`anofox.output`) | Tagged Producers (canonical + alias) | Required Contract Columns |
|---|---|---|
| **`check`** | `anofox_tab_run_checks` / `run_checks`, `anofox_tab_run_checks_spec` / `run_checks_spec` | `check_name`, `status`, `value`, `lower_threshold`, `upper_threshold`, `identifier`, `message`, `run_ts` |
| **`matrix`** | `anofox_tab_profile_correlations` / `profile_correlations` | `column_a`, `column_b`, `pearson` |
| **`events`** | `rel_count_change_events`, `metric_anomaly_iqr_events`, `rolling_values_in_set_events` (and `anofox_tab_*`) | `ds`, `kind`, `label`, `severity`, `value`, `threshold`, `series` |

A producer is added to `CONTRACT_PRODUCERS` only once its output directly carries every required column of that schema; `test/sql/contract_anofox_tabular.test` verifies both the catalog tags and every producer's column layout on every build.

---

## 7. Source Map

| File | Key Symbols & Role |
|---|---|
| `src/anofox_metric.cpp`, `src/include/anofox_metric.hpp` | `volume`, `null_rate`, `distinct_count`, `zscore` (`NaN` ignore + centering), `iqr` (`NaN` ignore + centering), `schema_check`, `freshness` (UTC + SCD2 `±infinity` + clock-skew warning) |
| `src/anofox_check.cpp`, `src/include/anofox_check.hpp` | `ParseSingleExpression`, `ValidateRegexPattern`, `BuildAggregateSQL`, `BuildSplitSumSQL`, `WideSumRiskColumnSQL`, `BuildFiniteAggregateExpr`, `InfiniteTimeSQL`, `BuildRelCountBaselineSQL`, `GenerateRelCountChangeSQL`, `GenerateMetricAnomalyIQRSQL`, `GenerateRollingValuesInSetSQL`, `WrapAsEventsSQL` |
| `src/anofox_check_suite.cpp`, `src/include/anofox_check_suite.hpp` | `ScanChecksTableInTransaction`, `ReadChecksThroughConnection`, `ParseCheckSpecsJson`, `SubstituteDateTokens`, `ValidateParamsKeys`, `ValidateUniqueCheckNames`, `BuildValidatedCheckSQL`, `ExecuteCheckSpecs`, `run_checks`, `run_checks_spec` |
| `src/anofox_sql_utils.cpp`, `src/include/anofox_sql_utils.hpp` | `UtcTimestampSQL`, `UtcDateSQL`, `UtcNowSQL`, `ExactCenteringType`, `CenteringReferenceSQL`, `CenteredDoubleSQL`, `ValidateRate`, `ValidateThresholdOrder` |
| `src/anofox_peg_dialect.cpp` | `BuildCheckSuiteStmt`, `BuildCheckViolationStmt` (`ON VIOLATION DROP \| TAG \| QUARANTINE` with fail-closed `COALESCE`), `TransformTabularCheckEventsExpr` |
| `src/anofox_contract.cpp`, `src/include/anofox_contract.hpp` | `ANOFOX_CONTRACT_VERSION`, `CONTRACT_PRODUCERS`, `RegisterContractVersionFunction`, `ApplyContractTags` |

> **See in practice**
> - **Track 1 Guides:** [02 Data Quality Checks](../guides/02-data-quality-checks.md) · [09 TABULAR SQL Dialect](../guides/tabular-sql-dialect.md)
> - **API Pages:** [07 Data Quality](../api/07-data-quality.md) · [11 Integration Contract](../api/11-integration-contract.md)
> - **Tests:** [anofox_check_suite.test](../../test/sql/anofox_check_suite.test) · [anofox_check_suite_spec.test](../../test/sql/anofox_check_suite_spec.test) · [anofox_check_suite_transaction.test](../../test/sql/anofox_check_suite_transaction.test) · [anofox_check_fill_missing_days.test](../../test/sql/anofox_check_fill_missing_days.test) · [anofox_check_infinity.test](../../test/sql/anofox_check_infinity.test) · [anofox_nan_inf.test](../../test/sql/anofox_nan_inf.test) · [anofox_exact_centering.test](../../test/sql/anofox_exact_centering.test) · [anofox_check_overflow_exact.test](../../test/sql/anofox_check_overflow_exact.test) · [contract_anofox_tabular.test](../../test/sql/contract_anofox_tabular.test)
