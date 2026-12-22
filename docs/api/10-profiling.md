# Profiling

> Per-column statistics, a one-row table overview and pairwise correlations of numeric columns.

**Use this page to:**
- Get null rates, distinct counts, numeric statistics and frequent values per column
- Detect columns that hold emails, phone numbers, UUIDs, URLs, IP addresses or ISO dates
- Get a quick overview of a table: rows, column types, nulls, duplicate rows
- Find correlated numeric columns

All four profiling functions (`profile_table`, `profile_summary`, `profile_correlations`, and
`profile_semantic_types`) execute inside the caller's session and transaction via `bind_replace`.
They resolve table names like your session (`SET schema`, `USE`), work directly on regular tables,
views, `TEMP` tables, and uncommitted transaction writes inside `BEGIN ... COMMIT`, and perform
zero table scans during `EXPLAIN`. `TIMESTAMP WITH TIME ZONE` values are shown in UTC whatever
the session `TimeZone` (see [Values shown as text](#values-shown-as-text)). An unknown table is
`profile_table: table 'ordrs' does not exist`. See
[Conventions](00-conventions.md#table-and-column-arguments).

## Functions

| Function | Canonical name | Kind | Returns |
|----------|----------------|------|---------|
| [`profile_table`](#profile_table) | `anofox_tab_profile_table` | table | one row per column, 29 columns |
| [`profile_semantic_types`](#profile_semantic_types) | `anofox_tab_profile_semantic_types` | table | semantic type and evidence per column |
| [`profile_summary`](#profile_summary) | `anofox_tab_profile_summary` | table | one row, 12 columns |
| [`profile_correlations`](#profile_correlations) | `anofox_tab_profile_correlations` | table | one row per pair of numeric columns |

Setup for the examples on this page:

```sql
CREATE TABLE orders AS
SELECT i AS order_id,
       'user' || (i % 7) || '@example.com' AS email,
       CASE WHEN i % 10 = 0 THEN NULL ELSE round(10 + (i % 13) * 2.5, 2) END AS amount,
       (i % 5) + 1 AS quantity,
       ['red', 'red', 'red', 'red', 'red', 'green', 'green', 'green', 'blue', 'blue'][(i % 10) + 1] AS color,
       DATE '2026-01-01' + (i % 30)::INTEGER AS order_date
FROM range(1, 201) t(i);
```

---

## `profile_table`

Canonical name: `anofox_tab_profile_table`. Table function.

Profiles each column of a table and returns one row per column.

```text
profile_table(
    table_name VARCHAR
    [, columns     VARCHAR[]
    [, sample_size BIGINT
    [, exact       BOOLEAN ]]]
) -> TABLE(column_name VARCHAR, column_type VARCHAR, ... 29 columns)
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `table_name` | `VARCHAR` | required | Table or view to profile |
| `columns` | `VARCHAR[]` | all columns | Columns to profile, in table order. Names match case-insensitively; an unknown name is an error. `NULL` keeps the default |
| `sample_size` | `BIGINT` | `1000000` | Profile a sample of this many rows when the table is larger. Must be positive. `NULL` keeps the default |
| `exact` | `BOOLEAN` | `false` | `true` scans every row even when the table is larger than `sample_size` |

Output columns:

| Column | Type | Description |
|--------|------|-------------|
| `column_name` | `VARCHAR` | Column name |
| `column_type` | `VARCHAR` | DuckDB type of the column |
| `row_count` | `BIGINT` | Rows scanned |
| `null_count` | `BIGINT` | `NULL` values |
| `null_rate` | `DOUBLE` | `null_count / row_count` |
| `distinct_count` | `BIGINT` | Distinct non-`NULL` values |
| `distinct_rate` | `DOUBLE` | `distinct_count / row_count` |
| `min_val` | `VARCHAR` | Minimum as text (see [Values shown as text](#values-shown-as-text)); finite values only for numeric columns; `NULL` for `LIST`, `STRUCT`, `MAP` and `UNION` |
| `max_val` | `VARCHAR` | Maximum as text; finite values only for numeric columns; `NULL` for `LIST`, `STRUCT`, `MAP` and `UNION` |
| `mean` | `DOUBLE` | Numeric columns only; finite values only |
| `median` | `DOUBLE` | Numeric columns only; finite values only |
| `stddev` | `DOUBLE` | Numeric columns only; finite values only |
| `p25` | `DOUBLE` | 25th percentile, numeric columns only; finite values only |
| `p75` | `DOUBLE` | 75th percentile, numeric columns only; finite values only |
| `skewness` | `DOUBLE` | Numeric columns only; finite values only |
| `kurtosis` | `DOUBLE` | Numeric columns only; finite values only |
| `top_values` | `STRUCT(value VARCHAR, count BIGINT)[]` | The 5 most frequent values, most frequent first; values with equal counts in ascending order of the column's own type (`9` before `10`, `9.50` before `100.00`), shown as text; finite values only for numeric columns |
| `avg_length` | `DOUBLE` | String length in characters; byte length (`octet_length`) for `BLOB`; element count for lists; cardinality for maps |
| `min_length` | `BIGINT` | As `avg_length` |
| `max_length` | `BIGINT` | As `avg_length` |
| `pattern_summary` | `VARCHAR` | Detected pattern, see below; `NULL` for numeric, boolean, temporal and `BLOB` columns |
| `is_unique` | `BOOLEAN` | All non-`NULL` values are distinct |
| `is_constant` | `BOOLEAN` | All non-`NULL` values are equal |
| `zero_count` | `BIGINT` | Zero values, numeric columns only |
| `negative_count` | `BIGINT` | Negative values, numeric columns only |
| `is_sampled` | `BOOLEAN` | `true` when a sample was profiled |
| `actual_sample_size` | `BIGINT` | Rows actually scanned |
| `nan_count` | `BIGINT` | `NaN` values, numeric columns only |
| `inf_count` | `BIGINT` | `Inf` and `-Inf` values, numeric columns only |

NaN and `±Inf` values (for example `nan` and `inf` in a CSV file) are left out of `min_val`,
`max_val`, `mean`, `median`, `stddev`, `p25`, `p75`, `skewness`, `kurtosis` and `top_values`;
`nan_count` and `inf_count` count them. A column with no finite value has `NULL` there.
`distinct_count`, `is_unique` and `is_constant` still count NaN and `±Inf` as values.

The mean of a `HUGEINT` or `DECIMAL` column wider than 18 digits is computed from its exact
sum. When that sum would leave the column's range (above about 1e38 for `HUGEINT` and
`DECIMAL(38,0)`), `mean` is `NULL` instead of an overflow error failing the profile. For such a
`DECIMAL` column `stddev`, `skewness` and `kurtosis` are `NULL` too when the spread between the
smallest and the largest value is that large. The other statistics and columns are profiled,
and a warning trace names the column.

Integer, `HUGEINT` and `DECIMAL` columns stay exact above 2^53: `mean`, `median`, `p25` and `p75`
are taken on the column itself, and `stddev`, `skewness` and `kurtosis` on the differences to a
reference value computed in the column's own type, so `9007199254740992` and `9007199254740993`
have a non-zero `stddev` (a `DOUBLE` cast would make them equal). The results are `DOUBLE`s.

```sql
CREATE TABLE sensor_readings AS
SELECT * FROM (VALUES (21.5::DOUBLE), ('nan'), (22.0), ('inf'), (19.5)) t(temperature);

SELECT column_name, round(mean, 2) AS mean, round(stddev, 2) AS stddev, nan_count, inf_count,
       min_val, max_val
FROM profile_table('sensor_readings');
```

```text
┌─────────────┬────────┬────────┬───────────┬───────────┬─────────┬─────────┐
│ column_name │  mean  │ stddev │ nan_count │ inf_count │ min_val │ max_val │
│   varchar   │ double │ double │   int64   │   int64   │ varchar │ varchar │
├─────────────┼────────┼────────┼───────────┼───────────┼─────────┼─────────┤
│ temperature │   21.0 │   1.32 │         1 │         1 │ 19.5    │ 22.0    │
└─────────────┴────────┴────────┴───────────┴───────────┴─────────┴─────────┘
```

`pattern_summary` for string columns is the first of `email`, `phone`, `uuid`, `url`,
`ip_address`, `iso_date` and `numeric_string` that at least 80% of the non-`NULL` values match,
else `mixed`. Phone detection uses `phonenumber_is_valid` with region `US`. Complex columns get
`list`, `map`, `struct` or `union`. A `BLOB` column holds bytes, not text, so it gets no pattern
(`NULL`), and its `avg_length`, `min_length` and `max_length` count bytes: `'\xAA'::BLOB` has
length 1, not the 4 characters of its escaped text.

```sql
SELECT column_name, column_type, null_count, distinct_count,
       round(mean, 2) AS mean, pattern_summary
FROM profile_table('orders')
ORDER BY column_name;
```

```text
┌─────────────┬───────────────┬────────────┬────────────────┬────────┬─────────────────┐
│ column_name │  column_type  │ null_count │ distinct_count │  mean  │ pattern_summary │
│   varchar   │    varchar    │   int64    │     int64      │ double │     varchar     │
├─────────────┼───────────────┼────────────┼────────────────┼────────┼─────────────────┤
│ amount      │ DECIMAL(22,1) │         20 │             13 │  24.74 │ NULL            │
│ color       │ VARCHAR       │          0 │              3 │   NULL │ mixed           │
│ email       │ VARCHAR       │          0 │              7 │   NULL │ email           │
│ order_date  │ DATE          │          0 │             30 │   NULL │ NULL            │
│ order_id    │ BIGINT        │          0 │            200 │  100.5 │ NULL            │
│ quantity    │ BIGINT        │          0 │              5 │    3.0 │ NULL            │
└─────────────┴───────────────┴────────────┴────────────────┴────────┴─────────────────┘
```

Profile selected columns. `top_values` lists the most frequent values with their counts:

```sql
SELECT column_name, top_values, is_unique, is_constant
FROM profile_table('orders', ['color']);
```

```text
┌─────────────┬─────────────────────────────────────────────────────────────────────────────────────────────┬───────────┬─────────────┐
│ column_name │                                         top_values                                          │ is_unique │ is_constant │
│   varchar   │                           struct("value" varchar, count bigint)[]                           │  boolean  │   boolean   │
├─────────────┼─────────────────────────────────────────────────────────────────────────────────────────────┼───────────┼─────────────┤
│ color       │ [{'value': red, 'count': 100}, {'value': green, 'count': 60}, {'value': blue, 'count': 40}] │ false     │ false       │
└─────────────┴─────────────────────────────────────────────────────────────────────────────────────────────┴───────────┴─────────────┘
```

With `exact = true` every row is scanned, whatever `sample_size` says:

```sql
SELECT column_name, row_count, is_sampled, actual_sample_size
FROM profile_table('orders', ['amount'], 50, true);
```

```text
┌─────────────┬───────────┬────────────┬────────────────────┐
│ column_name │ row_count │ is_sampled │ actual_sample_size │
│   varchar   │   int64   │  boolean   │       int64        │
├─────────────┼───────────┼────────────┼────────────────────┤
│ amount      │       200 │ false      │                200 │
└─────────────┴───────────┴────────────┴────────────────────┘
```

When the table has more rows than `sample_size` and `exact` is `false`, a fixed-seed reservoir
sample of `sample_size` rows is profiled, so repeated runs see the same rows:

```sql
SELECT column_name, row_count, is_sampled, actual_sample_size
FROM profile_table('orders', ['amount'], 50);
```

```text
┌─────────────┬───────────┬────────────┬────────────────────┐
│ column_name │ row_count │ is_sampled │ actual_sample_size │
│   varchar   │   int64   │  boolean   │       int64        │
├─────────────┼───────────┼────────────┼────────────────────┤
│ amount      │        50 │ true       │                 50 │
└─────────────┴───────────┴────────────┴────────────────────┘
```

### Values shown as text

`min_val`, `max_val` and the values in `top_values` are text, rendered the way DuckDB prints the
column's type, with two exceptions so that one table gives the same profile in every session:

- `TIMESTAMP WITH TIME ZONE` values are shown in UTC (`2026-03-02 08:15:00+00`) whatever the
  session `TimeZone`, as `run_checks` and the diff functions report them; `infinity` and
  `-infinity` stay as they are.
- `INTERVAL` values have whole days carried out of the time part: `5 days` instead of
  `120:00:00`, the form a pandas `timedelta` or a difference of epochs arrives in. DuckDB
  compares 24 hours equal to 1 day, so it is the same value. Months are kept, and a negative
  duration stays negative (`-2 days -02:00:00`).

Ordering (`min_val`, `max_val`, ties in `top_values`) always uses the column's own type, not the
text.

```sql
CREATE TABLE support_tickets AS SELECT * FROM (VALUES
    (1, TIMESTAMPTZ '2026-03-02 09:15:00+01', INTERVAL '120 hours', '\xAA'::BLOB),
    (2, TIMESTAMPTZ '2026-03-02 18:40:00-05', INTERVAL '36 hours', '%PDF-1.7'::BLOB),
    (3, TIMESTAMPTZ '2026-03-05 22:30:00+05:30', INTERVAL '45 minutes', NULL)
) t(ticket_id, opened_at, resolution_time, attachment);

SET TimeZone = 'America/New_York';

SELECT column_name, min_val, max_val, max_length, pattern_summary
FROM profile_table('support_tickets', ['opened_at', 'resolution_time', 'attachment']);
```

```text
┌─────────────────┬────────────────────────┬────────────────────────┬────────────┬─────────────────┐
│   column_name   │        min_val         │        max_val         │ max_length │ pattern_summary │
│     varchar     │        varchar         │        varchar         │   int64    │     varchar     │
├─────────────────┼────────────────────────┼────────────────────────┼────────────┼─────────────────┤
│ opened_at       │ 2026-03-02 08:15:00+00 │ 2026-03-05 17:00:00+00 │       NULL │ NULL            │
│ resolution_time │ 00:45:00               │ 5 days                 │       NULL │ NULL            │
│ attachment      │ %PDF-1.7               │ \xAA                   │          8 │ NULL            │
└─────────────────┴────────────────────────┴────────────────────────┴────────────┴─────────────────┘
```

---

## `profile_semantic_types`

Canonical name: `anofox_tab_profile_semantic_types`. Returns one row per selected column
in request order, or table column order when `columns` is omitted or NULL.
The input is read in your transaction: TEMP tables, views and uncommitted rows work.
Requires the `anofox_decide` extension whenever any VARCHAR column is selected unless
you pass `use_decide := false` (validator-only mode); phone validation reads
`anofox_tab_phonenumber_default_region` (default `US`).

```text
profile_semantic_types(table_name VARCHAR,
    columns := NULL::VARCHAR[], labels := NULL::VARCHAR[], sample_size := 200,
    use_decide := true, allow_remote := false, model := NULL::VARCHAR,
    decide_model := NULL::VARCHAR)
```

All options are named and constant. `decide_model` is an alias for `model` (supplying both with
different values raises a `BinderException`). Passing `model`, `decide_model`, or `allow_remote`
when `use_decide := false` raises a `BinderException` rather than silently ignoring them.
`columns` defaults to all columns; names match
case-insensitively; an explicit `columns := []` is an error. `sample_size` must be positive.
NULL options keep their defaults. Labels must be a nonempty list without NULL, blank
(only spaces, tabs or line breaks), or duplicate entries. Duplicate comparison is exact
and case-sensitive; nonblank labels are preserved without trimming. Invalid column
and label lists raise prefixed `BinderException`s, even with `use_decide := false`. Default labels, in order:
`person_name`, `company_name`, `street_address`, `postal_code`, `city`, `country`,
`product_description`, `material_number`, `free_text_note`, `other`.

Each column is cast to VARCHAR with binary collation before sampling at most
`sample_size` distinct non-NULL values, ordered by `hash(value)`, then the value to
break hash collisions. Distinctness and comparison are bytewise: `Alpha` and `alpha`
remain separate even on a `COLLATE NOCASE` column. Repeated rows do not affect shares.
Validators run in precedence order **IBAN, VAT, email, uuid, url, phone**. The first
matching at least 80% wins, with `method = 'validator'` and `confidence = share`.
VAT is reported as `vat_id`. Email uses local regex validation, never DNS/SMTP.
Phone uses `anofox_tab_phonenumber_default_region`; `profile_table` instead uses fixed `US`.
The phone validator excludes values matching `iso_date` (`YYYY-MM-DD`) and 4–5 digit
`numeric_string` values that look like postal codes from both its numerator and denominator.
An entirely excluded sample has phone share 0. Such columns reach decide, or return
`method = 'none'` with `use_decide := false`, while retaining their lexical evidence.
Excluded values still count toward `sampled_count`; phone confidence and share use only
the eligible distinct sampled values.

`numeric_string` and `iso_date` are evidence only, recorded when at least one sampled value matches.
Postal codes and numeric material numbers can therefore reach decide. Remaining VARCHAR
columns use `decide_choice_distribution(value, 'What kind of data value is this?', labels, model)`.
The highest-probability label wins per value; ties use label order. The column's majority
label wins, with ties again using label order. NULL distributions are refusals and are
excluded from both share and confidence. Confidence is the mean probability of the column's
winning label over **all answered sampled values**, including votes for another label.
Runtime errors propagate.

| Output | Type | Meaning |
|---|---|---|
| `column_name` | `VARCHAR` | Selected column |
| `semantic_type` | `VARCHAR` | Validator type or majority label; NULL when undetermined |
| `confidence` | `DOUBLE` | Validator share or mean probability; NULL when undetermined |
| `share` | `DOUBLE` | Matching distinct samples, or majority votes / answered samples; 0 when undetermined |
| `sampled_count` | `BIGINT` | Distinct non-NULL sampled values, including refusals |
| `method` | `VARCHAR` | `validator`, `decide` or `none` |
| `evidence` | `STRUCT(examples VARCHAR[], patterns VARCHAR[], validator_shares MAP(VARCHAR, DOUBLE))` | Up to 3 examples in hash order, lexical patterns, and shares for all six validators |

Empty/all-NULL columns never call decide. Neither do unresolved non-VARCHAR columns,
columns settled by a validator, or any column when `use_decide := false`. They return
`method = 'none'` when no validator wins; all refusals produce the same result.

With `use_decide := true`, selecting any VARCHAR column requires anofox_decide **at bind
time**, even if its current contents are empty or validator-clean. The diagnostic is:

```text
profile_semantic_types needs the anofox_decide extension: INSTALL anofox_decide FROM community; LOAD anofox_decide; Or pass use_decide := false to use tabular's validators only.
```

The model is resolved at bind time from `model`, else `anofox_decide_model`, and checked
against `decide_models()` without loading weights. An explicit empty model string is an
error, not a request for the default. Unknown models and an unset default raise clear
`BinderException`s pointing to `model`, `anofox_decide_model` and `decide_models()`.
If catalog inspection fails, update anofox_decide or pass `use_decide := false`.
Local/test models are allowed by default.
Hosted providers require explicit `allow_remote := true`; otherwise binding raises:

```text
profile_semantic_types: model 'x' runs remotely; pass allow_remote := true to send sampled values to it
```

A materialized runtime guard rechecks the resolved id before inference and rejects a
missing model or unsafe provider metadata. This is defense in depth: the catalog check
is not atomic with decide's model lookup. Do not concurrently replace model registrations
while queries run; an atomic local-only/pinned-model API is still needed in decide.
`allow_remote` controls only this function, not `semantic_check` or `run_checks`.


Validator-only profiling needs no decide installation:

```sql
SELECT column_name, semantic_type, share, evidence
FROM profile_semantic_types('orders', columns := ['email'], use_decide := false);
```

With decide installed, its offline `stub` model demonstrates the API (it always chooses the
first label; this is not a semantic accuracy example):

```sql no-run
LOAD anofox_decide;
SELECT * FROM profile_semantic_types('orders', model := 'stub');
```

---

## `profile_summary`

Canonical name: `anofox_tab_profile_summary`. Table function.

Returns one row that describes the whole table.

```text
profile_summary(table_name VARCHAR) -> TABLE(... 12 columns)
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `table_name` | `VARCHAR` | required | Table or view |

Output columns:

| Column | Type | Description |
|--------|------|-------------|
| `row_count` | `BIGINT` | Rows in the table |
| `column_count` | `BIGINT` | Columns in the table |
| `numeric_columns` | `BIGINT` | Numeric columns |
| `string_columns` | `BIGINT` | String columns (`VARCHAR`, `BLOB`) |
| `temporal_columns` | `BIGINT` | Date, time and `INTERVAL` columns |
| `boolean_columns` | `BIGINT` | Boolean columns |
| `complex_columns` | `BIGINT` | `LIST`, `MAP`, `STRUCT` and `UNION` columns |
| `other_columns` | `BIGINT` | Columns of any other type, such as `UUID`, `BIT`, `ENUM` or `JSON`. The six type counts add up to `column_count` |
| `total_nulls` | `BIGINT` | `NULL` cells over all columns |
| `total_null_rate` | `DOUBLE` | `total_nulls / (row_count * column_count)` |
| `duplicate_row_count` | `BIGINT` | Rows that duplicate another row |
| `estimated_memory_bytes` | `BIGINT` | A rough estimate: `row_count * column_count * 8` |

```sql
SELECT row_count, column_count, numeric_columns, string_columns, temporal_columns,
       total_nulls, round(total_null_rate, 4) AS total_null_rate, duplicate_row_count
FROM profile_summary('orders');
```

```text
┌───────────┬──────────────┬─────────────────┬────────────────┬──────────────────┬─────────────┬─────────────────┬─────────────────────┐
│ row_count │ column_count │ numeric_columns │ string_columns │ temporal_columns │ total_nulls │ total_null_rate │ duplicate_row_count │
│   int64   │    int64     │      int64      │     int64      │      int64       │    int64    │     double      │        int64        │
├───────────┼──────────────┼─────────────────┼────────────────┼──────────────────┼─────────────┼─────────────────┼─────────────────────┤
│       200 │            6 │               3 │              2 │                1 │          20 │          0.0167 │                   0 │
└───────────┴──────────────┴─────────────────┴────────────────┴──────────────────┴─────────────┴─────────────────┴─────────────────────┘
```

---

## `profile_correlations`

Canonical name: `anofox_tab_profile_correlations`. Table function.

Computes the Pearson and Spearman correlation of every pair of numeric columns. Each pair appears
once. Rows where either value is `NULL`, NaN or `±Inf` are left out of the pair. Only numeric
columns take part: `BOOLEAN`, `INTERVAL`, date and string columns are skipped. With fewer than
two numeric columns the result has no rows. Both coefficients are
clamped to [-1, 1], so floating-point rounding never reports `1.0000000000000002`. A
coefficient that is undefined is `NULL`: for fewer than two pairs (`n` 0 or 1) and when one of
the columns is constant over the pairs. Two pairs with varying values give exactly `1.0` or
`-1.0`.

```text
profile_correlations(table_name VARCHAR [, columns VARCHAR[]])
    -> TABLE(column_a VARCHAR, column_b VARCHAR, pearson DOUBLE, spearman DOUBLE, n BIGINT)
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `table_name` | `VARCHAR` | required | Table or view |
| `columns` | `VARCHAR[]` | all numeric columns | Columns to correlate; non-numeric ones are skipped. Names match case-insensitively; an unknown name is an error |

| Column | Type | Description |
|--------|------|-------------|
| `column_a` | `VARCHAR` | First column of the pair |
| `column_b` | `VARCHAR` | Second column of the pair |
| `pearson` | `DOUBLE` | Pearson correlation, -1 to 1; `NULL` when undefined |
| `spearman` | `DOUBLE` | Spearman rank correlation, -1 to 1; `NULL` when undefined |
| `n` | `BIGINT` | Rows where both values are finite (not `NULL`, NaN or `±Inf`) |

Integer, `HUGEINT` and `DECIMAL` columns are correlated on the exact differences to a reference
value in their own type, and Spearman ranks the column values themselves, so values above 2^53
that are equal as `DOUBLE` still count as different.

The function is tagged as a `matrix` producer of the
[integration contract](11-integration-contract.md).

```sql
SELECT column_a, column_b, round(pearson, 3) AS pearson, round(spearman, 3) AS spearman, n
FROM profile_correlations('orders')
ORDER BY column_a, column_b;
```

```text
┌──────────┬──────────┬─────────┬──────────┬───────┐
│ column_a │ column_b │ pearson │ spearman │   n   │
│ varchar  │ varchar  │ double  │  double  │ int64 │
├──────────┼──────────┼─────────┼──────────┼───────┤
│ amount   │ quantity │   0.014 │    0.014 │   180 │
│ order_id │ amount   │    0.01 │     0.01 │   180 │
│ order_id │ quantity │    -0.0 │      0.0 │   200 │
└──────────┴──────────┴─────────┴──────────┴───────┘
```

```sql
SELECT column_a, column_b, round(pearson, 3) AS pearson
FROM profile_correlations('orders', ['amount', 'quantity']);
```

```text
┌──────────┬──────────┬─────────┐
│ column_a │ column_b │ pearson │
│ varchar  │ varchar  │ double  │
├──────────┼──────────┼─────────┤
│ amount   │ quantity │   0.014 │
└──────────┴──────────┴─────────┘
```

## See also

- [Data quality checks](07-data-quality.md)
- [Integration contract](11-integration-contract.md)
- [Conventions](00-conventions.md)
- [Architecture: Anomaly Detection, Diffing & Profiling](../architecture/05-anomaly-detection-and-diffing.md)
- [Architecture: Local Text Models & Deduplication](../architecture/06-local-text-models-and-dedupe.md) (`profile_semantic_types`)
