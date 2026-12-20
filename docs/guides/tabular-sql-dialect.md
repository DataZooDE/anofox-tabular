# Guide: The TABULAR SQL Dialect (DuckDB 2.0+)

`anofox-tabular` registers a standalone contextual PEG SQL dialect (`tabular`) on DuckDB 2.0+.
Every statement and inline expression uses the explicit `TABULAR` prefix, adds zero new reserved
keywords, and compiles directly to the existing `anofox_tab_*` SQL functions—so standard SQL
(`EXTRACT(YEAR FROM ...)`, `MAP {...}`, `CREATE TABLE ... CHECK (...)`, and columns named
`tabular`, `mask`, `profile`, `diff`, `match`, `extract`, or `map`) keeps working unchanged.

This guide covers:
- **DuckDB 2.0+ PEG Dialect** (`SET current_dialect = 'tabular';`)
- **DuckDB 1.5.6+ Standard SQL equivalents** (`anofox_tab_*` / short aliases)
- **Execute vs. Inspect (`SQL`)** symmetry across verbs
- **Cross-extension boundaries** with `anofox-decide` and `anofox-scenario`

> [!NOTE]
> The `tabular` dialect requires **DuckDB 2.0+**. On DuckDB 1.5.6, the extension still exposes the
> full standard SQL API—including `run_checks_spec(spec_json)` and the 3-arg
> `pii_mask(text, strategy, types)` overload.

---

## Activation & Sample Data

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

CREATE TABLE raw_orders AS
SELECT * FROM (VALUES
    (1, 'anna@example.de', '+49 171 1234567', 'DE123456789', 'Call +49 171 1234567', 'paid',  120.50, DATE '2026-01-01', TIMESTAMP '2026-01-01 09:00:00'),
    (2, 'bad-email',       '030 987654',      'DE000',       'Mail b@example.com',   'open',   -5.00, DATE '2026-01-02', TIMESTAMP '2026-01-02 10:00:00'),
    (3, 'carl@acme.com',   '+49 89 1234567',  'ATU99999999', 'No PII here',          'paid',   80.00, DATE '2026-01-03', TIMESTAMP '2026-01-03 11:00:00'),
    (4, 'dora@acme.de',    '+49 40 555666',   'DE987654321', 'Ship 5 kg bolts',      'paid',   NULL,  DATE '2026-01-04', TIMESTAMP '2026-01-04 12:00:00')
) t(order_id, customer_email, phone, vat_id, note, status, amount, order_date, updated_at);

CREATE TABLE customers AS
SELECT * FROM (VALUES
    (1, 'Anna'),
    (2, 'Bob'),
    (3, 'Carl'),
    (4, 'Dora')
) t(id, name);
```

Verify the dialect is registered:

```sql
-- DuckDB 2.0+
SELECT dialect_name FROM duckdb_dialects() WHERE dialect_name = 'tabular';
```

---

## 1. Data Quality Suites & Row Filtering (`TABULAR CHECK`)

`TABULAR CHECK` supports three modes:

1. **Dataset check suite** (`TABULAR CHECK ON <table> [WITH (...)] (...)`): compiles to
   [`run_checks_spec(spec_json)`](../api/07-data-quality.md#run_checks_spec) and returns the
   standard 11-column `run_checks` report table.
2. **Row-level filtering** (`... ON VIOLATION TAG | DROP | QUARANTINE`): Databricks DLT-style
   row evaluation. `NULL` predicates fail closed (`COALESCE(CAST(pred AS BOOLEAN), FALSE)`).
   - `DROP`: keeps only passing rows.
   - `TAG`: keeps all rows and appends `_check_passed` (`BOOLEAN`) and `_failed_checks` (`VARCHAR[]`).
   - `QUARANTINE`: returns only failing rows with `_failed_checks`.
3. **Time-aware events** (`TABULAR CHECK EVENTS ON <table> (<single_rule>)`): lowers to
   `rel_count_change_events`, `metric_anomaly_iqr_events`, or `rolling_values_in_set_events`.

### Dataset Check Suite

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT check_name, check_type, value, status
FROM (
    TABULAR CHECK ON raw_orders WITH (by := 'status') (
        volume >= 1,
        null_rate(customer_email) <= 0.01,
        unique(order_id),
        values(status) IN ('paid', 'open') >= 1.0,
        schema HAS (order_id, customer_email, amount)
    )
)
ORDER BY check_name, identifier;
```

On DuckDB 1.5.6, call `run_checks_spec(spec_json)` directly with a JSON array of check objects
(or create a checks table and call `run_checks('checks_table')`).

Supported check rule clauses inside `TABULAR CHECK (...)`:

- `VOLUME <bound>`
- `NULL_RATE(<col>) <bound>`
- `DISTINCT_COUNT(<col>) <bound>`
- `UNIQUE(<col1>, ...)`
- `DUPLICATE_COUNT(<col1>, ...) <bound>`
- `VALUES(<col>) IN (<v1>, ...) [<bound>]`
- `REGEX(<col>) MATCHES '<pattern>' [<bound>]`
- `NOT_NULL(<col>)` (row-level; use with `ON VIOLATION`)
- `EXPECT(<expr>) [<bound>]`
- `AGG(<agg>(<col>)) <bound>`
- `FRESHNESS(<col>) <bound>`
- `SCHEMA HAS (<col1>, ...)`
- `OCCURRENCE(<col>) <bound>`
- `MATCH_RATE(<k1>, ...) IN <table>(<rk1>, ...) <bound>`
- `SEMANTIC(<col>, '<question>') <bound>` (uses `anofox_decide`)
- `REL_COUNT_CHANGE(<date_col>) <bound>`
- `METRIC_ANOMALY_IQR(<date_col>, <metric_col>) [<bound>]`
- `ROLLING_VALUES(<date_col>, <col>) [<bound>]`
- Arbitrary boolean SQL expression (row-level when paired with `ON VIOLATION`)

Bounds accept `>=`, `<=`, `>`, `<`, `=`, or `BETWEEN <low> AND <high>` (including negative bounds
such as `BETWEEN -0.3 AND 0.5`). Append `WARN` to mark a suite rule as `monitor_only`.

### Row-Level `ON VIOLATION TAG | DROP | QUARANTINE`

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

-- Tag every row (NULL amount fails pos_amt)
SELECT order_id, _check_passed, _failed_checks
FROM (
    TABULAR CHECK ON raw_orders (
        pos_amt: amount > 0,
        valid_email: TABULAR VALIDATE EMAIL customer_email,
        not_null(order_id)
    ) ON VIOLATION TAG
)
ORDER BY order_id;

-- Quarantine only failing rows from a subquery
SELECT order_id, _failed_checks
FROM (
    TABULAR CHECK ON (SELECT order_id, customer_email, amount FROM raw_orders) (
        pos_amt: amount > 0,
        valid_email: TABULAR VALIDATE EMAIL customer_email
    ) ON VIOLATION QUARANTINE
)
ORDER BY order_id;

-- Drop failing rows cleanly in a pipeline
SELECT order_id, amount
FROM (
    TABULAR CHECK ON raw_orders (
        pos_amt: amount > 0,
        valid_email: TABULAR VALIDATE EMAIL customer_email
    ) ON VIOLATION DROP
)
ORDER BY order_id;
```

### Time-Aware Events

```sql no-run
-- DuckDB 2.0+ (requires a multi-day date column)
TABULAR CHECK EVENTS ON orders (
    REL_COUNT_CHANGE(order_date) (window_days := 14, start_date := DATE '2026-01-01', end_date := DATE '2026-01-31')
);
```

---

## 2. PII Detection, Auditing & Masking (`TABULAR MASK`, `SCAN PII`, `AUDIT PII`)

`TABULAR MASK` replaces one or more columns using DuckDB's `SELECT * REPLACE (...)`:
- `<col> USING <strategy>` → `pii_mask(col, strategy)`
- `<col> (<TYPE1>, <TYPE2>) USING <strategy>` → 3-arg `pii_mask(col, strategy, ['TYPE1', 'TYPE2'])`
- `<col> AS <TYPE> USING <strategy>` → `pii_mask_value(col, 'TYPE', strategy)` (no detection)

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT order_id, customer_email, note
FROM (
    TABULAR MASK ON raw_orders (
        customer_email USING partial,
        note (PHONE) USING redact
    )
)
ORDER BY order_id;

SELECT column_name, pii_type, match_count
FROM (TABULAR SCAN PII ON raw_orders (customer_email))
ORDER BY column_name, pii_type;

SELECT order_id, column_name, pii_type, masked_value
FROM (TABULAR AUDIT PII ON raw_orders (customer_email) BY order_id)
ORDER BY order_id;
```

DuckDB 1.5.6 equivalents: `pii_mask(col, strategy)`, `pii_mask(col, strategy, ['PHONE'])`,
`pii_mask_value(col, 'NAME', strategy)`, `pii_scan_table('raw_orders', columns := 'customer_email')`,
and `pii_audit_table('raw_orders', 'customer_email', id_column := 'order_id')`.

---

## 3. Zero-Shot Span Extraction (`TABULAR EXTRACT`)

`TABULAR EXTRACT` runs `text_extract` over a `<table>.<column>` or `(SELECT ...).<column>`.
- Default **`AS COLUMNS`**: appends one column per label containing the highest-confidence span
  text (breaking ties by earliest `start_pos`), excluding the temporary span list.
- Opt-in **`AS SPANS`**: unnests spans into one row per match with `type`, `text`, `start_pos`,
  `end_pos`, and `confidence`.

```sql no-run
-- DuckDB 2.0+ (downloads GLiNER2 on first run unless cached)
TABULAR EXTRACT (quantity, unit, product) FROM order_notes.note WITH (threshold := 0.5);

TABULAR EXTRACT (quantity, unit, product)
FROM (SELECT id, note FROM order_notes).note
AS SPANS
WITH (threshold := 0.4);
```

Inline expression form:

```sql no-run
-- DuckDB 2.0+
SELECT id, TABULAR EXTRACT (quantity, unit) FROM note WITH (threshold := 0.5) AS spans
FROM order_notes;
```

Use `EXPLAIN` or `TABULAR EXTRACT SQL` to inspect the lowered query offline without loading any
model:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';
TABULAR EXTRACT SQL (quantity, unit) FROM raw_orders.note;
```

---

## 4. Catalogue Mapping (`TABULAR MAP ... TO CATALOGUE`)

Maps free-text values onto a canonical catalogue table via `text_map_to_catalogue`:

```sql no-run
-- DuckDB 2.0+ (downloads the Granite embedder on first run unless cached)
TABULAR MAP description FROM requests
TO CATALOGUE materials (material_id, description)
WITH (min_score := 0.75, numbers := true);
```

Notice the grammatical separation from `anofox-decide`:
- `TABULAR MAP <col> FROM <src> TO CATALOGUE <cat> (<id>, <desc>)` maps **row values** onto a
  canonical catalogue.
- `DECIDE MAP FROM <src> INTO <target>` maps **table schemas/columns** for ETL.

---

## 5. Record & Typed Field Matching (`TABULAR MATCH`, `TABULAR MATCH TYPES`)

Compares paired columns via `text_match_records` and `text_match_types`. Strict columns such as
`email` run completely offline with zero model downloads:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

CREATE TEMP TABLE email_pairs AS
SELECT * FROM (VALUES
    (1, 'a@example.com', 'a@EXAMPLE.COM'),
    (2, 'a@example.com', 'b@example.com')
) t(pair_id, email_a, email_b);

SELECT record_pair_id, record_strict_conflicts
FROM (
    TABULAR MATCH ON email_pairs BY pair_id (
        email_a = email_b AS email
    )
)
ORDER BY record_pair_id;

SELECT column_name, right_column, kind, type_confidence
FROM (
    TABULAR MATCH TYPES ON email_pairs (
        email_a = email_b AS email
    )
);
```

Inline `TABULAR MATCH SCORE`:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT (TABULAR MATCH SCORE 'a@example.com' AGAINST 'a@EXAMPLE.COM' AS email).score AS domain_case_score,
       (TABULAR MATCH SCORE 'a@example.com' AGAINST 'A@EXAMPLE.COM' AS email).score AS local_case_score;
```

---

## 6. Profiling (`TABULAR PROFILE`)

Covers `profile_table`, `profile_summary`, `profile_correlations`, and `profile_semantic_types`:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT column_name, column_type, null_count
FROM (TABULAR PROFILE ON raw_orders (amount, status) WITH (exact := true))
ORDER BY column_name;

SELECT * FROM (TABULAR PROFILE SUMMARY ON raw_orders);

SELECT * FROM (TABULAR PROFILE CORRELATIONS ON raw_orders (order_id, amount));
```

For semantic types (requires `anofox_decide` unless `use_decide := false`):

```sql no-run
-- DuckDB 2.0+
TABULAR PROFILE SEMANTIC TYPES ON raw_orders WITH (sample_size := 50, use_decide := false);
```

---

## 7. Anomaly Detection (`TABULAR ANOMALIES`)

Supports `ISOLATION FOREST`, `DBSCAN`, and `OUTLIER TREE`. Single-column queries automatically
route to univariate functions; multi-column lists route to `_mv` variants (`isolation_forest_mv`,
`dbscan_mv`) or `outlier_tree`:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT order_id, anomaly_score, is_anomaly
FROM (
    TABULAR ANOMALIES ON raw_orders (amount)
    USING ISOLATION FOREST
    BY order_id
    WITH (contamination := 0.25, output_mode := 'scores')
)
ORDER BY order_id;

SELECT status
FROM (
    TABULAR ANOMALIES ON raw_orders (amount)
    USING DBSCAN
    WITH (eps := 5.0, min_pts := 2)
);
```

```sql no-run
-- DuckDB 2.0+ (needs enough rows for OutlierTree splits)
TABULAR ANOMALIES ON staff (level, salary) USING OUTLIER TREE BY staff_id;
```

---

## 8. Table & Schema Diffing (`TABULAR DIFF`)

Supports `AGAINST`, `TO`, and `VS` as synonyms (matching `anofox-scenario`):

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT count(*) AS diff_rows
FROM (TABULAR DIFF TABLE raw_orders AGAINST raw_orders ON (order_id));

SELECT count(*) AS hash_diff_rows
FROM (TABULAR DIFF raw_orders VS raw_orders ON (order_id) USING HASH);

SELECT column_name, drift
FROM (TABULAR DIFF SCHEMA raw_orders TO raw_orders)
ORDER BY column_name;
```

---

## 9. Inline Expressions (`VALIDATE`, `PARSE`, `MASK`, `EXTRACT`, `MATCH SCORE`)

All inline forms are `TABULAR`-prefixed and work inside `SELECT`, `WHERE`, `CASE`, and CTEs:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT order_id,
       TABULAR VALIDATE EMAIL customer_email          AS email_ok,
       TABULAR VALIDATE PHONE phone REGION 'DE'       AS phone_ok,
       TABULAR VALIDATE VAT vat_id VIA syntax         AS vat_syntax_ok,
       TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164 AS phone_e164,
       TABULAR PARSE VAT vat_id                       AS vat_parts,
       TABULAR MASK customer_email USING partial      AS email_masked,
       TABULAR MASK note (PHONE) USING redact         AS note_masked
FROM raw_orders
ORDER BY order_id;
```

Supported `TABULAR VALIDATE` domains:
- `EMAIL <expr> [VIA regex|dns|smtp]`
- `PHONE <expr> [REGION '<iso>']`
- `VAT <expr> [VIA syntax|checksum|vies]`
- `IBAN`, `SSN`, `CREDIT_CARD`, `DE_TAX_ID`, `NINO`, `CRYPTO`

Supported `TABULAR PARSE` domains:
- `PHONE <expr> [REGION '<iso>'] [FORMAT E164|INTERNATIONAL|NATIONAL|RFC3966]`
- `VAT <expr>`
- `ADDRESS <expr>` (when built with libpostal)

`text_embed()` and `money()` remain standard SQL functions.

---

## 10. Status Inspection (`SHOW TABULAR`)

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT model, task, status, backend FROM (SHOW TABULAR MODELS) ORDER BY model;
SELECT component, status FROM (SHOW TABULAR STATUS) ORDER BY component;
```

---

## 11. `SQL` Inspection Mode

Insert `SQL` right after the verb to return a single `sql` column containing the exact lowered
DuckDB SQL without executing the query (useful for auditing, CI gates, and debugging):

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

TABULAR CHECK SQL ON raw_orders (volume >= 1);
TABULAR MASK SQL ON raw_orders (customer_email USING partial);
TABULAR PROFILE SQL ON raw_orders (amount);
TABULAR ANOMALIES SQL ON raw_orders (amount) USING ISOLATION FOREST;
TABULAR DIFF SQL raw_orders AGAINST raw_orders ON (order_id);
TABULAR MAP SQL note FROM raw_orders TO CATALOGUE raw_orders (order_id, note);
TABULAR MATCH SQL ON raw_orders BY order_id (customer_email = customer_email AS email);
```

---

## 12. End-to-End Cleansing Pipeline

Chain `TABULAR CHECK`, `TABULAR MASK`, and inline `TABULAR PARSE` directly in CTEs:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

WITH valid_orders AS (
    TABULAR CHECK ON raw_orders (
        amount > 0,
        TABULAR VALIDATE EMAIL customer_email
    ) ON VIOLATION DROP
),
masked AS (
    TABULAR MASK ON valid_orders (
        customer_email USING partial,
        note (PHONE) USING redact
    )
)
SELECT order_id,
       customer_email,
       note,
       TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164 AS phone_e164
FROM masked
ORDER BY order_id;
```

---

## Cross-Extension Dialect Boundaries

| Extension | Dialect | Verbs / Prefix | Purpose |
|-----------|---------|----------------|---------|
| `anofox-tabular` | `'tabular'` | `TABULAR CHECK/MASK/SCAN/AUDIT/EXTRACT/MAP ... TO CATALOGUE/MATCH/PROFILE/ANOMALIES/DIFF`, `SHOW TABULAR MODELS\|STATUS` | Data quality, PII masking, span extraction, value→catalogue mapping, matching, profiling, anomalies, table diff |
| `anofox-decide` | `'decide'` | `DECIDE`, `DECIDE CHECK`, `DECIDE MAP ... INTO`, `DECIDE JOIN`, `DECIDE PLOT` | Natural-language SQL, semantic policy checks, schema/column ETL mapping, semantic joins, chart synthesis |
| `anofox-scenario` | `'scenario'` | `DIFF SCENARIO <s1> (AGAINST\|TO\|VS) <s2>`, `SHOW SCENARIOS`, `AT (SCENARIO => ...)`, `WHAT IF` | Scenario/branch comparison and what-if evaluation |

`TABULAR DEDUPE` is planned separately and is not yet part of the `tabular` dialect.
