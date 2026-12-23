---
name: anofox-tabular-profiling
description: >
  Table profiling with the anofox_tabular DuckDB extension: per-column statistics with
  `profile_table` (nulls, distinct counts, numeric stats, top values, lengths, detected
  patterns, NaN/Inf counts), a one-row overview with `profile_summary` and pairwise
  Pearson/Spearman correlations with `profile_correlations`, and semantic types with
  `profile_semantic_types`; also the DuckDB 2.0 `TABULAR PROFILE` statements. Use when a user
  asks to profile, explore or summarise a table, find null-heavy, constant, unique or correlated columns, or
  derive data-quality checks (thresholds, allowed values) from what the data looks like.
version: 2026.12.23
user-invocable: false
---

# Anofox Tabular — Profiling Cheat Sheet

**Extension:** `anofox_tabular` v2026.12.23 | **DuckDB:** v2.0.1 / v1.5.6 | **Naming:** short alias (`profile_table`) = canonical `anofox_tab_profile_table`

Describe a table before you validate it: one row per column, one row per table, one row per
numeric column pair. Load with `LOAD anofox_tabular;` (install: `INSTALL anofox_tabular FROM community;`).

```sql no-run
INSTALL anofox_tabular FROM community;
LOAD anofox_tabular;
```

## Critical gotchas

- **Column lists are `VARCHAR[]`, never a CSV string.** `profile_table('t', ['a', 'b'])`.
  `profile_table('t', 'a')` fails with a cast error (`VARCHAR` to `VARCHAR[]`).
- **`profile_table` options are positional only.** No named parameters (`columns := ...` is a binder error). To set `exact`
  without changing other values, pass `NULL` for the skipped ones:
  `profile_table('t', NULL, NULL, true)`. `NULL` keeps the default.
- **Table names are strings** (`'customers'`) and resolve in the caller's session and transaction
  (`SET schema`, `SET search_path`, `USE`, `TEMP` tables, views, and uncommitted rows all work
  natively via `bind_replace`; `EXPLAIN` performs zero table scans). In `profile_semantic_types`,
  `decide_model` is an alias for `model`, and supplying `model`/`decide_model`/`allow_remote`
  with `use_decide := false` raises a `BinderException`.
- **Errors are bind-time:** an unknown table is `profile_table: table 'x' does not exist`; an
  unknown column is `profile_table: column 'x' not found in table 't' (available columns: ...)`.
  Column names match case-insensitively. `sample_size <= 0` is `sample_size must be positive`.
- **Sampling is on by default above 1,000,000 rows.** Then `row_count` is the sample size, not
  the table size (`is_sampled = true`). Use `exact = true` for full-table counts, or
  `profile_summary` for the true `row_count`. The sample is a fixed-seed reservoir, so repeated
  runs give the same profile.
- **`min_val`, `max_val` and `top_values[].value` are `VARCHAR`.** Cast them back for
  arithmetic (`min_val::DOUBLE`). Ordering uses the column's own type, not the text.
  `TIMESTAMP WITH TIME ZONE` is shown in UTC (`2026-03-02 08:15:00+00`) whatever the session
  `TimeZone`; `INTERVAL` carries whole days out of the hours (`5 days`, not `120:00:00`).
- **NaN / ±Inf** are left out of `min_val`, `max_val`, `mean`, `median`, `stddev`, `p25`,
  `p75`, `skewness`, `kurtosis` and `top_values`; `nan_count` / `inf_count` count them. They
  still count in `distinct_count`, `is_unique`, `is_constant`. `profile_correlations` drops a
  row from a pair when either value is NULL, NaN or ±Inf.
- **Numeric-only columns are `NULL` for other types:** `mean`…`kurtosis`, `zero_count`,
  `negative_count`, `nan_count`, `inf_count`. `BOOLEAN` is not numeric (no `mean`). Length
  columns are `NULL` for numeric and temporal columns. `pattern_summary` is `NULL` for numeric,
  boolean, temporal and `BLOB` columns.
- **`is_unique` ignores NULLs.** A column with NULLs can be `is_unique = true`; pair it with
  `null_count = 0` before you call it a key. On an empty table `null_rate` is `NULL` and
  `is_unique` / `is_constant` are `true`.
- **`top_values` holds at most 5 values.** It is the complete value set only when
  `distinct_count <= 5`.
- These functions only describe. To enforce rules, use the check functions or `run_checks`
  (skill `anofox-tabular-data-quality`).

Sample data used below:

```sql
CREATE TABLE customers AS
SELECT i AS customer_id,
       CASE WHEN i % 8 = 0 THEN NULL ELSE 'c' || i || '@example.com' END AS email,
       ['basic', 'pro', 'pro', 'enterprise'][(i % 4) + 1] AS plan,
       CASE WHEN i % 25 = 0 THEN -5.0 ELSE 20.0 + (i % 9) * 3 END AS monthly_fee,
       (i % 4) * 2 + 1 AS seats,
       TIMESTAMPTZ '2026-01-01 00:00:00+00' + i * INTERVAL '7 hours' AS signed_up_at
FROM range(1, 101) t(i);
```

## `profile_table` — one row per column

```text
profile_table(table_name VARCHAR
              [, columns VARCHAR[] [, sample_size BIGINT [, exact BOOLEAN]]])
  -> TABLE(29 columns, one row per profiled column, in table order)
```

| Parameter | Type | Default | Meaning |
|---|---|---|---|
| `table_name` | `VARCHAR` | required | Table or view |
| `columns` | `VARCHAR[]` | all columns | Subset to profile; output stays in table order; unknown name = error |
| `sample_size` | `BIGINT` | `1000000` | Profile a reservoir sample of this many rows when the table is larger; must be > 0 |
| `exact` | `BOOLEAN` | `false` | `true` scans every row regardless of `sample_size` |

Output columns:

| Column | Type | Notes |
|---|---|---|
| `column_name`, `column_type` | `VARCHAR` | `column_type` as DuckDB prints it (`DECIMAL(21,1)`, `TIMESTAMP WITH TIME ZONE`) |
| `row_count` | `BIGINT` | Rows scanned (sample size when sampled) |
| `null_count` / `null_rate` | `BIGINT` / `DOUBLE` | `null_rate = null_count / row_count` |
| `distinct_count` / `distinct_rate` | `BIGINT` / `DOUBLE` | Distinct non-NULL values; rate over `row_count` |
| `min_val`, `max_val` | `VARCHAR` | Text; finite values only for numeric; `NULL` for LIST/STRUCT/MAP/UNION |
| `mean`, `median`, `stddev`, `p25`, `p75`, `skewness`, `kurtosis` | `DOUBLE` | Numeric only, finite values only; exact for integer/HUGEINT/DECIMAL above 2^53 |
| `top_values` | `STRUCT(value VARCHAR, count BIGINT)[]` | Up to 5, most frequent first; ties in ascending order of the column type |
| `avg_length` / `min_length` / `max_length` | `DOUBLE` / `BIGINT` / `BIGINT` | Characters for strings, bytes for BLOB, elements for lists, cardinality for maps |
| `pattern_summary` | `VARCHAR` | See below |
| `is_unique`, `is_constant` | `BOOLEAN` | Over non-NULL values |
| `zero_count`, `negative_count` | `BIGINT` | Numeric only |
| `is_sampled` / `actual_sample_size` | `BOOLEAN` / `BIGINT` | Whether a sample was profiled / rows scanned |
| `nan_count`, `inf_count` | `BIGINT` | Numeric only; `inf_count` counts `Inf` and `-Inf` |

`pattern_summary` for string columns is the first of `email`, `phone` (via
`phonenumber_is_valid`, region `US`), `uuid`, `url`, `ip_address`, `iso_date`,
`numeric_string` that at least 80% of non-NULL values match, else `mixed`. Complex columns get
`list`, `map`, `struct` or `union`.

For a `HUGEINT` / wide `DECIMAL` column whose exact sum would overflow (about 1e38), `mean` (and
for DECIMAL with a huge spread also `stddev`, `skewness`, `kurtosis`) is `NULL` and a warning
trace names the column; the profile does not fail.

```sql
SELECT column_name, column_type, null_rate, distinct_count, min_val, max_val,
       is_unique, negative_count, pattern_summary
FROM profile_table('customers');
```

```text
┌──────────────┬──────────────────────────┬───────────┬────────────────┬────────────────────────┬────────────────────────┬───────────┬────────────────┬─────────────────┐
│ column_name  │       column_type        │ null_rate │ distinct_count │        min_val         │        max_val         │ is_unique │ negative_count │ pattern_summary │
├──────────────┼──────────────────────────┼───────────┼────────────────┼────────────────────────┼────────────────────────┼───────────┼────────────────┼─────────────────┤
│ customer_id  │ BIGINT                   │       0.0 │            100 │ 1                      │ 100                    │ true      │              0 │ NULL            │
│ email        │ VARCHAR                  │      0.12 │             88 │ c100@example.com       │ c9@example.com         │ true      │           NULL │ email           │
│ plan         │ VARCHAR                  │       0.0 │              3 │ basic                  │ pro                    │ false     │           NULL │ mixed           │
│ monthly_fee  │ DECIMAL(21,1)            │       0.0 │             10 │ -5.0                   │ 44.0                   │ false     │              4 │ NULL            │
│ seats        │ BIGINT                   │       0.0 │              4 │ 1                      │ 7                      │ false     │              0 │ NULL            │
│ signed_up_at │ TIMESTAMP WITH TIME ZONE │       0.0 │            100 │ 2026-01-01 07:00:00+00 │ 2026-01-30 04:00:00+00 │ true      │           NULL │ NULL            │
└──────────────┴──────────────────────────┴───────────┴────────────────┴────────────────────────┴────────────────────────┴───────────┴────────────────┴─────────────────┘
```

Selected columns, unnest `top_values`:

```sql
SELECT column_name, tv.value, tv.count
FROM profile_table('customers', ['plan', 'seats']), unnest(top_values) AS u(tv)
ORDER BY column_name, tv.count DESC, tv.value;
```

Full scan versus sample (`row_count` is the scanned rows):

```sql
SELECT column_name, row_count, is_sampled, actual_sample_size
FROM profile_table('customers', ['monthly_fee'], 50);          -- 50 rows, is_sampled = true

SELECT column_name, row_count, is_sampled, actual_sample_size
FROM profile_table('customers', ['monthly_fee'], 50, true);    -- 100 rows, is_sampled = false

SELECT count(*) FROM profile_table('customers', NULL, NULL, true);  -- all columns, exact
```

NaN / Inf are counted, not used in the statistics:

```sql
CREATE TABLE sensor_readings AS
SELECT * FROM (VALUES (21.5::DOUBLE), ('nan'), (22.0), ('inf'), (19.5)) t(temperature);

SELECT column_name, round(mean, 2) AS mean, nan_count, inf_count, min_val, max_val
FROM profile_table('sensor_readings');
```

```text
┌─────────────┬────────┬───────────┬───────────┬─────────┬─────────┐
│ column_name │  mean  │ nan_count │ inf_count │ min_val │ max_val │
├─────────────┼────────┼───────────┼───────────┼─────────┼─────────┤
│ temperature │   21.0 │         1 │         1 │ 19.5    │ 22.0    │
└─────────────┴────────┴───────────┴───────────┴─────────┴─────────┘
```

TIMESTAMPTZ values are shown in UTC whatever the session time zone:

```sql
SET TimeZone = 'America/New_York';
SELECT min_val, max_val FROM profile_table('customers', ['signed_up_at']);
-- 2026-01-01 07:00:00+00 | 2026-01-30 04:00:00+00
SET TimeZone = 'UTC';
```

## `profile_summary` — one row per table

```text
profile_summary(table_name VARCHAR) -> TABLE(12 columns, one row)
```

Only `table_name` (table or view). Always scans the whole table (no sampling);
`duplicate_row_count` groups by every column, the most expensive part on wide or large tables.

| Column | Type | Notes |
|---|---|---|
| `row_count`, `column_count` | `BIGINT` | |
| `numeric_columns`, `string_columns`, `temporal_columns`, `boolean_columns`, `complex_columns`, `other_columns` | `BIGINT` | string = VARCHAR, BLOB; temporal = date/time/INTERVAL; complex = LIST/MAP/STRUCT/UNION; other = UUID, BIT, ENUM, JSON, ...; the six add up to `column_count` |
| `total_nulls` | `BIGINT` | NULL cells over all columns |
| `total_null_rate` | `DOUBLE` | `total_nulls / (row_count * column_count)` |
| `duplicate_row_count` | `BIGINT` | Rows that duplicate another full row |
| `estimated_memory_bytes` | `BIGINT` | Rough: `row_count * column_count * 8` |

```sql
SELECT row_count, column_count, numeric_columns, string_columns, temporal_columns,
       total_nulls, total_null_rate, duplicate_row_count
FROM profile_summary('customers');
-- 100 | 6 | 3 | 2 | 1 | 12 | 0.02 | 0
```

## `profile_correlations` — one row per numeric column pair

```text
profile_correlations(table_name VARCHAR [, columns VARCHAR[]])
  -> TABLE(column_a VARCHAR, column_b VARCHAR, pearson DOUBLE, spearman DOUBLE, n BIGINT)
```

| Parameter | Type | Default | Meaning |
|---|---|---|---|
| `table_name` | `VARCHAR` | required | Table or view |
| `columns` | `VARCHAR[]` | all numeric columns | Subset; non-numeric names are skipped silently; unknown name = error |

- Methods: Pearson and Spearman (rank), both always computed. No other methods, no p-values.
- Each unordered pair appears once, `column_a` before `column_b` in table order.
- Only numeric columns take part: string, date, timestamp, `INTERVAL` and `BOOLEAN` are skipped.
  Fewer than two numeric columns gives 0 rows (no error).
- `n` = rows where both values are finite. Coefficients are clamped to [-1, 1]. `NULL` when
  undefined: `n < 2`, or one column constant over the pairs. `n = 2` with varying values gives
  exactly `1.0` or `-1.0`.
- Integer / HUGEINT / DECIMAL columns are correlated exactly (values above 2^53 stay distinct).
- Pair count grows quadratically; on wide tables pass `columns`.

```sql
SELECT column_a, column_b, round(pearson, 3) AS pearson, round(spearman, 3) AS spearman, n
FROM profile_correlations('customers')
ORDER BY abs(pearson) DESC;

SELECT * FROM profile_correlations('customers', ['monthly_fee', 'seats', 'plan']);  -- plan skipped
```

Strongly correlated pairs (candidates for redundant columns or leakage):

```sql
SELECT column_a, column_b, pearson, spearman
FROM profile_correlations('customers')
WHERE abs(pearson) >= 0.9 OR abs(spearman) >= 0.9;
```

## Error cases

```sql
SELECT * FROM profile_table('customers', ['email_address']);
```

```text
Binder Error: profile_table: column 'email_address' not found in table 'customers' (available columns: customer_id, email, plan, monthly_fee, seats, signed_up_at)
```

## Settings

No profiling-specific settings. `SET anofox_tab_trace_level = 'debug'` shows the generated
profiling SQL and warnings (e.g. a skipped `mean` on overflow).

## Canonical workflow — profile, then codify checks

Profile, read the findings, then turn them into a checks table for `run_checks` (details of
check types, `params` and thresholds: skill `anofox-tabular-data-quality`).

| Profile finding | Check to derive |
|---|---|
| `null_rate` (observed) | `null_rate` with `upper_threshold` = observed rate + margin, capped at 1 (`run_checks` rejects rate thresholds outside 0..1); 0 for required columns |
| `distinct_count` 1 to 5 on a string column | `values_in_set` with `allowed_values` from `top_values` |
| `is_unique AND null_count = 0` | `duplicate_count` with `upper_threshold` 0 (key candidate) |
| `negative_count = 0` on a numeric column | `agg` `min` with `lower_threshold` 0 |
| `min_val` / `max_val` / `p25`, `p75` | `agg` min/max bounds, or the `iqr` / `zscore` functions |
| `pattern_summary = 'email'` | `regex_match`, or `email_is_valid` row-level |
| `duplicate_row_count > 0` (summary) | `duplicate_count` on the natural key |
| `row_count` (summary) | `volume` with a band around it |

```sql
-- 1. Overview and per-column profile
SELECT row_count, total_null_rate, duplicate_row_count FROM profile_summary('customers');

-- 2. Profile once, exactly (no sampling), and keep the result: every check below reads it.
CREATE TEMP TABLE customer_profile AS
SELECT * FROM profile_table('customers', NULL, NULL, true);

-- 3. Generate checks from the profile
CREATE TABLE dq_checks AS
SELECT column_name || '_null_rate' AS check_name, 'null_rate' AS check_type,
       'customers' AS table_name, column_name, NULL::VARCHAR AS params,
       NULL::DOUBLE AS lower_threshold,
       least(1.0, round(null_rate + 0.02, 2)) AS upper_threshold  -- rate thresholds must be 0..1
FROM customer_profile
UNION ALL
SELECT column_name || '_in_set', 'values_in_set', 'customers', column_name,
       json_object('allowed_values', list_transform(top_values, lambda x: x.value))::VARCHAR,
       1.0, NULL
FROM customer_profile
WHERE column_type = 'VARCHAR' AND distinct_count BETWEEN 1 AND 5   -- an all-NULL column has no values
UNION ALL
SELECT column_name || '_unique', 'duplicate_count', 'customers', column_name, NULL, NULL, 0
FROM customer_profile
WHERE is_unique AND null_count = 0
UNION ALL
SELECT column_name || '_non_negative', 'agg', 'customers', column_name, '{"agg": "min"}', 0, NULL
FROM customer_profile
WHERE negative_count IS NOT NULL;               -- every numeric column

-- 4. Run them: monthly_fee_non_negative fails (min -5.0), the rest pass
SELECT check_name, check_type, value, status
FROM run_checks('dq_checks')
ORDER BY status, check_name;
```

Thresholds derived from today's data encode today's problems: review the generated rows
(a non-negative rule that already fails, as here, is a finding, not a bad check) before you
schedule the suite. Derive rules from an exact profile (fourth argument `true`, as above): a sampled
profile (the default above `sample_size` rows) can miss rare categories for `allowed_values` and
duplicates for `is_unique`, so its rules are only candidates.

## Common patterns

```sql
-- Columns worth a closer look
SELECT column_name, null_rate, distinct_count, is_constant, nan_count, inf_count
FROM profile_table('customers')
WHERE null_rate > 0.1 OR is_constant OR coalesce(nan_count, 0) + coalesce(inf_count, 0) > 0;

-- Key candidates
SELECT column_name FROM profile_table('customers') WHERE is_unique AND null_count = 0;

-- Low-cardinality columns (category / enum candidates) with their values
SELECT column_name, distinct_count, list_transform(top_values, lambda x: x.value) AS vals
FROM profile_table('customers')
WHERE distinct_count BETWEEN 2 AND 5;

-- Persist a profile snapshot for drift comparison across loads
CREATE TABLE profile_history AS
SELECT current_date AS profiled_on, * FROM profile_table('customers');
```

Profiling a query result: put it in a view (or a table).

```sql
CREATE VIEW pro_customers AS SELECT * FROM customers WHERE plan = 'pro';
SELECT column_name, null_rate, round(mean, 2) AS mean FROM profile_table('pro_customers');
```

## `profile_semantic_types` — semantic type and evidence per column

```text
profile_semantic_types(table_name VARCHAR, columns := NULL::VARCHAR[],
    labels := NULL::VARCHAR[], sample_size := 200, use_decide := true,
    allow_remote := false, model := NULL::VARCHAR)
```

Alias of `anofox_tab_profile_semantic_types`. Named, constant options; TEMP tables and
uncommitted rows work. Output follows requested column order, or table order by default.

- **Decide dependency:** any selected VARCHAR requires loaded anofox_decide at bind
  time with `use_decide := true`, even when empty or validator-clean. For validators
  only, pass `use_decide := false`. The missing-extension error includes that hint.
- **Local by default:** resolve `model`, else `anofox_decide_model`, through the catalog
  without loading weights. An explicit empty model string, missing default or unknown
  model is a binder error. If catalog inspection fails, update decide or disable it.
  A materialized guard rechecks the model before inference. Hosted providers require
  `allow_remote := true`; this option does not apply to `semantic_check`/`run_checks`.
  Catalog checking is not atomic with decide's mutable registry: avoid concurrent
  re-registration pending an atomic local-only/pinned-model API.
- **Bytewise samples:** cast to VARCHAR with binary collation before DISTINCT, even
  for `COLLATE NOCASE` input. Sample at most 200 distinct non-NULL values per column in
  `hash(value), value` order. Shares count distinct samples, never physical rows.
- **Validators:** precedence is IBAN, VAT (`vat_id`), email (regex only), uuid, url,
  phone; the first with at least 80% wins. Phone uses the configured default region,
  whereas `profile_table` uses `US`. ISO dates and 4–5 digit numeric strings are excluded
  from both phone numerator and denominator; if none remain, its share is 0. They
  still count toward `sampled_count` and remain in evidence. Pure date/postal columns
  reach decide (or `none` with `use_decide := false`).
- **Arguments:** `columns := []` is an error; omitted/NULL means all columns. Labels
  must be nonempty with no NULL, blank or duplicate entries. Blank means only spaces,
  tabs or line breaks; duplicate comparison is exact and case-sensitive. Nonblank
  labels retain their spelling. These checks also apply with decide disabled.

Default labels: person_name, company_name, street_address, postal_code, city, country,
product_description, material_number, free_text_note, other.

Output: `column_name VARCHAR, semantic_type VARCHAR, confidence DOUBLE, share DOUBLE,
sampled_count BIGINT, method VARCHAR, evidence STRUCT(examples VARCHAR[], patterns
VARCHAR[], validator_shares MAP(VARCHAR, DOUBLE))`. Examples hold up to 3 sampled values;
`numeric_string` and `iso_date` are recorded when at least one sampled value matches,
never selected as validator types. The map contains all six validator shares.
Validator confidence equals share. Decide uses `decide_choice_distribution` with the
question `What kind of data value is this?`: argmax per value, then majority per column,
both ties resolved by label order. NULL refusals are excluded from the denominator.
Confidence is the mean winning-label probability over all answered values; runtime errors
propagate. Undetermined results have NULL type/confidence, share 0 and method `none`.
Empty/all-NULL columns, settled columns and unresolved non-VARCHAR columns never invoke decide.

```sql
SELECT column_name, semantic_type, share, evidence
FROM profile_semantic_types('customers', columns := ['email'], use_decide := false);
```

The offline stub demonstrates the call; it always selects the first label, so it does
not demonstrate classification accuracy:

```sql no-run
LOAD anofox_decide;
SELECT * FROM profile_semantic_types('customers', model := 'stub');
```

A hosted model without opt-in raises:

```text
profile_semantic_types: model 'x' runs remotely; pass allow_remote := true to send sampled values to it
```

Without decide loaded:

```text
profile_semantic_types needs the anofox_decide extension: INSTALL anofox_decide FROM community; LOAD anofox_decide; Or pass use_decide := false to use tabular's validators only.
```

## PEG SQL dialect (`TABULAR PROFILE`, DuckDB 2.0+)

```text
TABULAR PROFILE                [SQL] ON <table> [(<col>, ...)] [WITH (sample_size := n, exact := true)]
TABULAR PROFILE SUMMARY        [SQL] ON <table>
TABULAR PROFILE CORRELATIONS   [SQL] ON <table> [(<col>, ...)]
TABULAR PROFILE SEMANTIC TYPES [SQL] ON <table> [(<col>, ...)] [WITH (<option> := <value>, ...)]
```

The four forms lower to `profile_table`, `profile_summary`, `profile_correlations` and
`profile_semantic_types`. `SQL` comes after the mode; it returns the lowered query in one `sql`
column and runs nothing.

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

SELECT column_name, null_rate, distinct_count
FROM (TABULAR PROFILE ON customers (email, plan) WITH (exact := true));

SELECT row_count, duplicate_row_count FROM (TABULAR PROFILE SUMMARY ON customers);

SELECT column_a, column_b, pearson FROM (TABULAR PROFILE CORRELATIONS ON customers (monthly_fee, seats));

SELECT column_name, semantic_type
FROM (TABULAR PROFILE SEMANTIC TYPES ON customers (email) WITH (use_decide := false));

TABULAR PROFILE SQL ON customers (plan);
```

Pitfalls:

- **Activate first:** `SET active_grammar_extensions = ['tabular'];` (a list, combines with other
  grammar extensions). The legacy `SET current_dialect = 'tabular';` holds one dialect and
  overrides the list.
- **`SUMMARY` takes no column list and no `WITH`; `CORRELATIONS` takes no `WITH`.** Both are
  parser errors, like any unknown option.
- **`SEMANTIC TYPES` options** are `columns`, `labels`, `sample_size`, `use_decide`,
  `allow_remote`, `model`. Give the columns inline or as `columns := [...]`, not both. A hosted
  model needs `allow_remote := true`; without `anofox_decide` pass `use_decide := false`.
- `exact := true` works by name here; in `profile_table` it is the fourth positional argument.
- **TEMP tables and uncommitted rows are visible**: all four forms read in your transaction, so you
  can profile a staging table before `COMMIT`.

See `docs/guides/tabular-sql-dialect.md`.

For exact wide-decimal statistics, fixed-seed reservoir sampling, and semantic-type short-circuiting internals, see `docs/architecture/05-anomaly-detection-and-diffing.md` (and `docs/architecture/07-duckdb-compat-and-peg-dialect.md` for `TABULAR PROFILE` lowering).
