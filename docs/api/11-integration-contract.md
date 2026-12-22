# Integration Contract

> The shared output schemas that let other anofox extensions read tabular results without adapter SQL.

**Use this page to:**
- Find the 21 functions (42 primary + alias names) whose output follows a contract schema across 9 output kinds
- Read the `check`, `matrix`, `events`, `profile`, `diff`, `scores`, `findings`, `clusters`, and `mapping` schemas
- Get one contract-shaped result for the one-row checks through `run_checks` (with optional `category` and `severity` via `include_metadata := true`)

anofox-tabular takes part in the anofox integration contract (described in anofox-visualization,
`docs/plans/integration-contract.md`). A function whose output follows a contract schema carries
two tags in `duckdb_functions().tags`: `anofox.output` names the schema and `anofox.contract`
the contract version. Consumers such as `anofox_plot` in anofox-visualization find producers by
these tags.

## Functions

| Function | Canonical name | Kind | Returns |
|----------|----------------|------|---------|
| [`anofox_contract_version`](#anofox_contract_version) | `anofox_contract_version` (no alias) | scalar | `VARCHAR`, the contract version |

## `anofox_contract_version`

Canonical name: `anofox_contract_version`. Scalar function. It has no `anofox_tab_` prefix and no
alias, because every anofox extension shares it: the extension that loads first registers it, and
the others leave it in place.

```text
anofox_contract_version() -> VARCHAR
```

```sql
SELECT anofox_contract_version() AS contract_version;
```

```text
┌──────────────────┐
│ contract_version │
│     varchar      │
├──────────────────┤
│ 1                │
└──────────────────┘
```

## Tagged producers

Both the canonical name and the alias carry the tags:

```sql
SELECT DISTINCT function_name, tags['anofox.output'] AS output, tags['anofox.contract'] AS contract
FROM duckdb_functions()
WHERE tags['anofox.contract'] IS NOT NULL
ORDER BY function_name;
```

```text
┌─────────────────────────────────────────┬──────────┬──────────┐
│              function_name              │  output  │ contract │
│                 varchar                 │ varchar  │ varchar  │
├─────────────────────────────────────────┼──────────┼──────────┤
│ anofox_tab_dbscan                       │ scores   │ 1        │
│ anofox_tab_dbscan_mv                    │ scores   │ 1        │
│ anofox_tab_diff_hashdiff                │ diff     │ 1        │
│ anofox_tab_diff_joindiff                │ diff     │ 1        │
│ anofox_tab_diff_schema                  │ diff     │ 1        │
│ anofox_tab_isolation_forest             │ scores   │ 1        │
│ anofox_tab_isolation_forest_mv          │ scores   │ 1        │
│ anofox_tab_metric_anomaly_iqr_events    │ events   │ 1        │
│ anofox_tab_outlier_tree                 │ scores   │ 1        │
│ anofox_tab_pii_audit_table              │ findings │ 1        │
│ anofox_tab_pii_scan_table               │ findings │ 1        │
│ anofox_tab_profile_correlations         │ matrix   │ 1        │
│ anofox_tab_profile_semantic_types       │ profile  │ 1        │
│ anofox_tab_profile_summary              │ profile  │ 1        │
│ anofox_tab_profile_table                │ profile  │ 1        │
│ anofox_tab_rel_count_change_events      │ events   │ 1        │
│ anofox_tab_rolling_values_in_set_events │ events   │ 1        │
│ anofox_tab_run_checks                   │ check    │ 1        │
│ anofox_tab_run_checks_spec              │ check    │ 1        │
│ anofox_tab_text_dedupe_clusters         │ clusters │ 1        │
│ anofox_tab_text_map_to_catalogue        │ mapping  │ 1        │
│ dbscan                                  │ scores   │ 1        │
│ dbscan_mv                               │ scores   │ 1        │
│ diff_hashdiff                           │ diff     │ 1        │
│ diff_joindiff                           │ diff     │ 1        │
│ diff_schema                             │ diff     │ 1        │
│ isolation_forest                        │ scores   │ 1        │
│ isolation_forest_mv                     │ scores   │ 1        │
│ metric_anomaly_iqr_events               │ events   │ 1        │
│ outlier_tree                            │ scores   │ 1        │
│ pii_audit_table                         │ findings │ 1        │
│ pii_scan_table                          │ findings │ 1        │
│ profile_correlations                    │ matrix   │ 1        │
│ profile_semantic_types                  │ profile  │ 1        │
│ profile_summary                         │ profile  │ 1        │
│ profile_table                           │ profile  │ 1        │
│ rel_count_change_events                 │ events   │ 1        │
│ rolling_values_in_set_events            │ events   │ 1        │
│ run_checks                              │ check    │ 1        │
│ run_checks_spec                         │ check    │ 1        │
│ text_dedupe_clusters                    │ clusters │ 1        │
│ text_map_to_catalogue                   │ mapping  │ 1        │
└─────────────────────────────────────────┴──────────┴──────────┘
  42 rows                                             3 columns
```

| Producer | Canonical name | Schema | Columns |
|----------|----------------|--------|---------|
| [`run_checks`](07-data-quality.md#run_checks) | `anofox_tab_run_checks` | `check` | `run_ts, check_name, check_type, table_name, column_name, identifier, value, lower_threshold, upper_threshold, status, message` (+ optional `category, severity` with `include_metadata := true`) |
| [`run_checks_spec`](07-data-quality.md#run_checks_spec) | `anofox_tab_run_checks_spec` | `check` | same |
| [`profile_correlations`](10-profiling.md#profile_correlations) | `anofox_tab_profile_correlations` | `matrix` | `column_a, column_b, pearson, spearman, n` |
| [`rel_count_change_events`](07-data-quality.md#events-companions) | `anofox_tab_rel_count_change_events` | `events` | `ds, kind, label, severity, value, threshold, series` |
| [`metric_anomaly_iqr_events`](07-data-quality.md#events-companions) | `anofox_tab_metric_anomaly_iqr_events` | `events` | same |
| [`rolling_values_in_set_events`](07-data-quality.md#events-companions) | `anofox_tab_rolling_values_in_set_events` | `events` | same |
| [`profile_table`](10-profiling.md#profile_table), [`profile_summary`](10-profiling.md#profile_summary), [`profile_semantic_types`](10-profiling.md#profile_semantic_types) | `anofox_tab_profile_*` | `profile` | per-column statistics, table overview, and semantic types |
| [`diff_joindiff`](09-diffing.md#diff_joindiff), [`diff_hashdiff`](09-diffing.md#diff_hashdiff), [`diff_schema`](09-diffing.md#diff_schema) | `anofox_tab_diff_*` | `diff` | row-level differences (`diff_type`, keys, payload, `changed_columns`) and column-level schema drift |
| [`isolation_forest`](08-anomaly-detection.md#isolation_forest), [`isolation_forest_mv`](08-anomaly-detection.md#isolation_forest_mv), [`dbscan`](08-anomaly-detection.md#dbscan), [`dbscan_mv`](08-anomaly-detection.md#dbscan_mv), [`outlier_tree`](08-anomaly-detection.md#outlier_tree) | `anofox_tab_{isolation_forest,dbscan,outlier_tree}*` | `scores` | anomaly summaries and row-level scores/clusters/outliers |
| [`pii_scan_table`](06-pii.md#pii_scan_table), [`pii_audit_table`](06-pii.md#pii_audit_table) | `anofox_tab_pii_{scan,audit}_table` | `findings` | column-level PII summaries and row-level PII findings |
| [`text_dedupe_clusters`](12-text.md#typed-record-deduplication) | `anofox_tab_text_dedupe_clusters` | `clusters` | duplicate record clusters (`id`, `cluster_id`, `cluster_size`, ...) |
| [`text_map_to_catalogue`](12-text.md#text_map_to_catalogue) | `anofox_tab_text_map_to_catalogue` | `mapping` | source-to-catalogue matches and scores |

## Schemas

### `check`

One row per check (and per identifier value when the check is partitioned).

| Column | Type | Description |
|--------|------|-------------|
| `run_ts` | `TIMESTAMP` | When the suite ran |
| `check_name` | `VARCHAR` | The label from the checks table |
| `check_type` | `VARCHAR` | `volume`, `null_rate`, ... |
| `table_name` | `VARCHAR` | The checked table |
| `column_name` | `VARCHAR` | The checked column, `NULL` where not applicable |
| `identifier` | `VARCHAR` | The partition value, `NULL` without `identifier_column` |
| `value` | `DOUBLE` | The measured value |
| `lower_threshold` | `DOUBLE` | Lower bound, `NULL` = unbounded |
| `upper_threshold` | `DOUBLE` | Upper bound, `NULL` = unbounded |
| `status` | `VARCHAR` | `pass`, `warn` or `fail`; `run_checks` adds `error` for a check that cannot run |
| `message` | `VARCHAR` | Human-readable result |

### `matrix`

A pair list: each pair of columns appears once, and the reader mirrors it into a matrix.

| Column | Type | Description |
|--------|------|-------------|
| `column_a` | `VARCHAR` | First column |
| `column_b` | `VARCHAR` | Second column |
| `pearson` | `DOUBLE` | Pearson correlation |
| `spearman` | `DOUBLE` | Spearman rank correlation |
| `n` | `BIGINT` | Rows used |

### `events`

One row per date on which a time-aware check fails or warns. Passing dates are not events.

| Column | Type | Description |
|--------|------|-------------|
| `ds` | `DATE` | The reference date |
| `kind` | `VARCHAR` | The check: `rel_count_change`, `metric_anomaly_iqr` or `rolling_values_in_set` |
| `label` | `VARCHAR` | The check's `message` |
| `severity` | `VARCHAR` | `alarm` for `fail`, `warning` for `warn` |
| `value` | `DOUBLE` | The measure: `rel_change`, `metric_value` or `in_set_rate` |
| `threshold` | `DOUBLE` | The bound the measure crossed |
| `series` | `VARCHAR` | The table, or `table.column` when the check measures a column |

## The one-row checks and `run_checks`

The one-row checks (`volume`, `null_rate`, `regex_match`, `agg_check`, ...) keep their own result
columns and are not tagged. To get them in the `check` schema, put them in a checks table and run
it with [`run_checks`](07-data-quality.md#run_checks). It supports 16 check types: `volume`,
`null_rate`, `distinct_count`, `regex_match`, `values_in_set`, `agg`, `duplicate_count`,
`occurrence`, `match_rate`, `compliance`, `semantic_check`, `freshness`, `rel_count_change`,
`metric_anomaly_iqr`, `rolling_values_in_set` and `schema_check`. `semantic_check` needs the
`anofox_decide` extension. `zscore` and `iqr` are not available in a suite.

A checks table (TEMP tables work too):

```sql
CREATE TABLE orders AS
SELECT i AS order_id,
       CASE WHEN i % 20 = 0 THEN NULL ELSE 'user' || i || '@example.com' END AS email
FROM range(1, 101) t(i);

CREATE TABLE dq_checks (
    check_name VARCHAR, check_type VARCHAR, table_name VARCHAR, column_name VARCHAR,
    params VARCHAR, lower_threshold DOUBLE, upper_threshold DOUBLE,
    monitor_only BOOLEAN, identifier_column VARCHAR, filter_expr VARCHAR
);
INSERT INTO dq_checks VALUES
    ('orders_volume', 'volume',    'orders', NULL,    NULL, 50,   NULL, false, NULL, NULL),
    ('email_nulls',   'null_rate', 'orders', 'email', NULL, NULL, 0.01, true,  NULL, NULL);

SELECT check_name, check_type, value, status
FROM run_checks('dq_checks')
ORDER BY check_name;
```

```text
┌───────────────┬────────────┬────────┬─────────┐
│  check_name   │ check_type │ value  │ status  │
│    varchar    │  varchar   │ double │ varchar │
├───────────────┼────────────┼────────┼─────────┤
│ email_nulls   │ null_rate  │   0.05 │ warn    │
│ orders_volume │ volume     │  100.0 │ pass    │
└───────────────┴────────────┴────────┴─────────┘
```

`email_nulls` reports `warn` instead of `fail` because `monitor_only` is `true`.

The `_events` companions return the `events` schema:

```sql
CREATE TABLE daily_orders AS
SELECT DATE '2026-01-01' + (i % 10)::INTEGER AS order_date
FROM range(0, 100) t(i)
UNION ALL
SELECT DATE '2026-01-10' FROM range(0, 40);

SELECT ds, kind, severity, round(value, 2) AS value, threshold, series
FROM rel_count_change_events('daily_orders', 'order_date');
```

```text
┌────────────┬──────────────────┬──────────┬────────┬───────────┬──────────────┐
│     ds     │       kind       │ severity │ value  │ threshold │    series    │
│    date    │     varchar      │ varchar  │ double │  double   │   varchar    │
├────────────┼──────────────────┼──────────┼────────┼───────────┼──────────────┤
│ 2026-01-10 │ rel_count_change │ alarm    │    4.0 │       0.5 │ daily_orders │
└────────────┴──────────────────┴──────────┴────────┴───────────┴──────────────┘
```

## See also

- [Data quality checks](07-data-quality.md)
- [Architecture: data quality engine and integration contract](../architecture/04-data-quality-and-contract.md)
- [Profiling](10-profiling.md)
- [Guide: data quality checks](../guides/02-data-quality-checks.md)
