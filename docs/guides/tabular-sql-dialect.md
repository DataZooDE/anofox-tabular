# Guide: The TABULAR SQL Dialect (DuckDB 2.0+)

> Declarative data-quality, PII, profiling, anomaly, diff, and text-cleansing statements that compile directly to `anofox-tabular`'s portable SQL functions.

On DuckDB 2.0+, `anofox-tabular` registers a contextual Packrat PEG grammar extension and SQL
dialect named `'tabular'`. It is **off by default** until you opt in per session:

- **Recommended:** `SET active_grammar_extensions = ['tabular'];`. The setting is a list, so the
  dialect combines with other DuckDB 2.0 grammar extensions
  (`['tabular', 'scenario']`). Every example in this guide uses it.
- **Legacy:** `SET current_dialect = 'tabular';`. This setting holds one dialect only and takes
  precedence over `active_grammar_extensions`; `RESET current_dialect;` before you switch to the
  list.

## Conceptual model: syntactic sugar with zero hidden semantics

Complex data-quality pipelines in plain SQL require nested table-function calls, JSON check
specifications, and boilerplate `SELECT * REPLACE (...)` wrappers. The `'tabular'` dialect
compresses those patterns into declarative statements without introducing a second execution engine:

1. **Zero new reserved keywords.** Every statement and inline expression begins with the mandatory
   `TABULAR` prefix (or `SHOW TABULAR`). Standard SQL — `EXTRACT(YEAR FROM ...)`, `MAP {...}`,
   `CREATE TABLE ... CHECK (...)`, and identifiers named `tabular`, `mask`, `profile`, `diff`,
   `match`, `extract`, or `map` — parses identically with the dialect active.
2. **Pure AST lowering.** Every `TABULAR` clause compiles directly to the existing `anofox_tab_*`
   SQL functions (`run_checks_spec`, 3-arg `pii_mask`, `text_extract`, `text_map_to_catalogue`,
   `text_match_records`, `profile_*`, `isolation_forest*`, `dbscan*`, `outlier_tree`, `diff_*`) or
   standard DuckDB SQL (`SELECT * REPLACE`, fail-closed `COALESCE` filters). There is no dialect-only
   runtime behavior.
3. **Execute vs. `SQL` audit symmetry.** Inserting `SQL` immediately after any verb
   (`TABULAR CHECK SQL ...`, `TABULAR MASK SQL ...`, `TABULAR EXTRACT SQL ...`) returns a single
   `sql` column with the exact lowered query instead of executing it — letting you inspect, version,
   or run the lowered SQL offline (and without triggering GLiNER2/Granite model loads).
4. **Unified surface across DuckDB 1.5.6 and 2.0+.** Because every dialect form lowers to portable
   SQL functions, DuckDB 1.5.6 users (and parameterized application code) have the exact same
   capabilities — including `run_checks_spec(spec_json)`, the 3-argument
   `pii_mask(text, strategy, types)` overload and `text_dedupe_clusters()`, the function behind
   `TABULAR DEDUPE`. Functions without a dialect form (`text_embed()`, `money()` / `money_*()`)
   compose directly inside the same CTEs and queries alongside `TABULAR` statements.

<picture><source media="(prefers-color-scheme: dark)" srcset="../assets/peg-dialect-lowering-dark.svg"><source media="(prefers-color-scheme: light)" srcset="../assets/peg-dialect-lowering-light.svg"><img alt="DuckDB 2.0 Packrat PEG lowering for the tabular SQL dialect into Execute and SQL audit modes, with DuckDB 1.5.6 standard SQL portability" src="../assets/peg-dialect-lowering-light.svg" width="880"></picture>

> [!NOTE]
> The `tabular` dialect requires **DuckDB 2.0+**. On DuckDB 1.5.6, the extension exposes the
> complete standard SQL surface — including `run_checks_spec(spec_json)`, 3-arg
> `pii_mask(text, strategy, types)`, and `text_dedupe_clusters(...)`.

---

## Activation & Sample Data

```sql
-- DuckDB 2.0+
LOAD anofox_tabular;
SET active_grammar_extensions = ['tabular'];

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

Verify that the grammar extension is registered and active:

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];
SELECT name, active FROM duckdb_grammar_extensions() WHERE name = 'tabular';
```

---

## 1. Data Quality Suites & Row Filtering (`TABULAR CHECK`)

`TABULAR CHECK` unifies two distinct operational questions under one grammar — dataset-level
gate reporting vs. row-level data routing — plus time-aware event streams:

1. **Dataset check suite** (`TABULAR CHECK ON <table> [WITH (...)] (...)`): compiles to
   [`run_checks_spec(spec_json)`](../api/07-data-quality.md#run_checks_spec) and returns the
   standard 11-column `run_checks` contract table (`pass` / `warn` / `fail` / `error`).
2. **Row-level filtering** (`... ON VIOLATION TAG | DROP | QUARANTINE`): Databricks DLT-style
   row evaluation. Every rule predicate fails closed on `NULL` via
   `COALESCE(CAST(pred AS BOOLEAN), FALSE)` so missing values cannot sneak past a `DROP` gate:
   - `DROP`: keeps only passing rows.
   - `TAG`: keeps all rows and appends `_check_passed` (`BOOLEAN`) and `_failed_checks` (`VARCHAR[]`).
   - `QUARANTINE`: returns only failing rows with `_failed_checks`.
3. **Time-aware events** (`TABULAR CHECK EVENTS ON <table> (<single_rule>)`): lowers to
   `rel_count_change_events`, `metric_anomaly_iqr_events`, or `rolling_values_in_set_events`.

<picture><source media="(prefers-color-scheme: dark)" srcset="../assets/dq-pipeline-flow-dark.svg"><source media="(prefers-color-scheme: light)" srcset="../assets/dq-pipeline-flow-light.svg"><img alt="Dual data quality paths: dataset check suites producing the 11-column contract and events vs. row-level ON VIOLATION TAG, DROP, and QUARANTINE" src="../assets/dq-pipeline-flow-light.svg" width="880"></picture>

### Dataset Check Suite

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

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

#### Name rules with inline labels (`label: rule`)

Put a label and a colon in front of any rule. The label becomes `check_name` in the suite result
(and the entry of `_failed_checks` under `ON VIOLATION`), so reports, dashboards and alerts read it
directly and need no `CASE` relabeling afterwards:

```text
<label>: <rule> [<bound>] [(<rule options>)] [WARN]
```

- A label is a plain identifier (`has_rows`) or a double-quoted identifier when it holds spaces or
  punctuation (`"Amount is positive"`).
- Without a label the name is generated from the check type and column (`null_rate_amount`,
  `compliance`), or is `rule_<n>` under `ON VIOLATION`.
- Keep labels stable and unique within a suite: stored check history joins on `check_name`, and a
  repeated name gets a `_2` suffix.

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

SELECT check_name, check_type, value, status
FROM (
    TABULAR CHECK ON raw_orders (
        has_rows:              volume > 0,
        "Order id is unique":  unique(order_id),
        "Status is known":     values(status) IN ('paid', 'open') >= 1.0,
        "Amount is positive":  EXPECT(amount > 0) >= 1.0,
        "Amount is present":   null_rate(amount) <= 0.1 WARN
    )
)
ORDER BY check_name;
```

```text
┌────────────────────┬─────────────────┬────────┬─────────┐
│     check_name     │   check_type    │ value  │ status  │
│      varchar       │     varchar     │ double │ varchar │
├────────────────────┼─────────────────┼────────┼─────────┤
│ Amount is positive │ compliance      │    0.5 │ fail    │
│ Amount is present  │ null_rate       │   0.25 │ warn    │
│ Order id is unique │ duplicate_count │    0.0 │ pass    │
│ Status is known    │ values_in_set   │    1.0 │ pass    │
│ has_rows           │ volume          │    4.0 │ pass    │
└────────────────────┴─────────────────┴────────┴─────────┘
```

On DuckDB 1.5.6, call `run_checks_spec(spec_json)` directly with a JSON array of check objects
(or create a checks table and call `run_checks('checks_table')`).

#### Rule clauses and bounds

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
- `SEMANTIC(<col>, '<question>') [(threshold := ..., model := '...', allow_remote := true|false)] <bound>` (uses `anofox-decide`; `allow_remote` defaults to `false`, blocking hosted models unless opted in)
- `REL_COUNT_CHANGE(<date_col>) <bound>`
- `METRIC_ANOMALY_IQR(<date_col>, <metric_col>) [<bound>]`
- `ROLLING_VALUES(<date_col>, <col>) [<bound>]`
- Arbitrary boolean SQL expression (row-level when paired with `ON VIOLATION`)

Bounds accept `>=`, `<=`, `>`, `<`, `=`, or `BETWEEN <low> AND <high>` (including negative bounds
such as `BETWEEN -0.3 AND 0.5` and underscore digit separators such as `1_000_000`). Strict `>`
and `<` preserve strict inequality through `lower_exclusive` / `upper_exclusive` (for example,
`VOLUME > 0` fails on an empty table and `NULL_RATE(x) < 0.05` fails at `0.05`). Append `WARN` to
mark a suite rule as `monitor_only`. In suite mode (without `ON VIOLATION`), unbounded row-level
rules (`amount > 0`, `EXPECT(...)`, `VALUES ... IN (...)`, `REGEX ... MATCHES ...`) require either
an explicit bound (e.g. `>= 1.0`) or `WARN` — omitting both raises a `ParserException` so rules
cannot silently pass. `WARN` and bounds are rejected under `ON VIOLATION`.

### Row-Level `ON VIOLATION TAG | DROP | QUARANTINE`

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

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
```

```text
┌──────────┬───────────────┬────────────────────────┐
│ order_id │ _check_passed │     _failed_checks     │
│  int32   │    boolean    │       varchar[]        │
├──────────┼───────────────┼────────────────────────┤
│        1 │ true          │ []                     │
│        2 │ false         │ [pos_amt, valid_email] │
│        3 │ true          │ []                     │
│        4 │ false         │ [pos_amt]              │
└──────────┴───────────────┴────────────────────────┘
```

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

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

> [!NOTE]
> **Under the hood:** For bind-time validation, `NaN`/`±Inf` and UTC rules, `run_checks_spec`
> JSON execution, fail-closed `COALESCE` lowering, and the cross-extension integration contract,
> see [Architecture: Data Quality & Contract](../architecture/04-data-quality-and-contract.md).

---

## 2. PII Detection, Auditing & Masking (`TABULAR MASK`, `SCAN PII`, `AUDIT PII`)

`TABULAR MASK` replaces one or more columns via DuckDB's `SELECT * REPLACE (...)`:
- `<col> USING <strategy>` → `pii_mask(col, strategy)` (runs all enabled PII types, including NER)
- `<col> (<TYPE1>, <TYPE2>) USING <strategy>` → 3-arg `pii_mask(col, strategy, ['TYPE1', 'TYPE2'])` (scopes types per call without mutating process-wide `anofox_pii_enabled_types`)
- `<col> AS <TYPE> USING <strategy>` → `pii_mask_value(col, 'TYPE', strategy)` (whole-cell masking, no detection)

> [!NOTE]
> Unscoped `<col> USING <strategy>`, `TABULAR SCAN PII`, and `TABULAR AUDIT PII` include NER
> types (`NAME`, `ORGANIZATION`, `LOCATION`) by default and trigger a one-time 161 MiB
> `bert-multi` download on first use unless you scope types (`(EMAIL)` / `AS EMAIL`), set
> `anofox_tab_text_auto_download = false`, or restrict `anofox_pii_enabled_types`.

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

SELECT order_id, customer_email, note
FROM (
    TABULAR MASK ON raw_orders (
        customer_email AS EMAIL USING partial,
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

`TABULAR EXTRACT` lowers to `text_extract` over `<table>.<column>` or `(SELECT ...).<column>`:
- Default **`AS COLUMNS`**: appends one column per label containing the highest-confidence span
  text (breaking ties by earliest `start_pos`), excluding the intermediate span list.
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

Use `TABULAR EXTRACT SQL` to inspect the lowered query offline without loading model weights:

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];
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
SET active_grammar_extensions = ['tabular'];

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
SET active_grammar_extensions = ['tabular'];

SELECT (TABULAR MATCH SCORE 'a@example.com' AGAINST 'a@EXAMPLE.COM' AS email).score AS domain_case_score,
       (TABULAR MATCH SCORE 'a@example.com' AGAINST 'A@EXAMPLE.COM' AS email).score AS local_case_score;
```

For single-table candidate generation and clustering, use `TABULAR DEDUPE` (or call
[`text_dedupe_clusters`](../api/12-text.md#typed-record-deduplication) directly in standard SQL):

```sql
-- DuckDB 2.0+ (strict-only offline example — zero model downloads)
SET active_grammar_extensions = ['tabular'];

CREATE TEMP TABLE dedupe_suppliers (id INT, code VARCHAR, second VARCHAR, country VARCHAR);
INSERT INTO dedupe_suppliers VALUES
    (1, 'ACME-01', 'OK', 'DE'),
    (2, 'ACME-01', 'OK', 'DE'),
    (3, 'ACME-01', 'OTHER', 'DE'),
    (4, 'ACME-01', 'OK', 'AT');

SELECT id, cluster_id, cluster_size
FROM (
    TABULAR DEDUPE ON dedupe_suppliers BY id (code AS identifier, second AS identifier)
    BLOCK BY (country)
    WITH (threshold := 1.0)
)
ORDER BY id;
```

```text
┌───────┬────────────┬──────────────┐
│  id   │ cluster_id │ cluster_size │
│ int32 │   int32    │    int64     │
├───────┼────────────┼──────────────┤
│     1 │          1 │            2 │
│     2 │          1 │            2 │
│     3 │          3 │            1 │
│     4 │          4 │            1 │
└───────┴────────────┴──────────────┘
```

Inspect the exact lowered SQL without executing via `TABULAR DEDUPE SQL ON ...` (see
[Text cleansing workflows](text-cleansing.md#5-deduplicate-ende-suppliers-vendors-and-materials)).

---

## 6. Profiling (`TABULAR PROFILE`)

Covers `profile_table`, `profile_summary`, `profile_correlations`, and `profile_semantic_types`:

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

SELECT column_name, column_type, null_count
FROM (TABULAR PROFILE ON raw_orders (amount, status) WITH (exact := true))
ORDER BY column_name;

SELECT * FROM (TABULAR PROFILE SUMMARY ON raw_orders);

SELECT * FROM (TABULAR PROFILE CORRELATIONS ON raw_orders (order_id, amount));
```

For semantic types (requires `anofox-decide` unless `use_decide := false`):

```sql no-run
-- DuckDB 2.0+
TABULAR PROFILE SEMANTIC TYPES ON raw_orders WITH (sample_size := 50, use_decide := false);
```

---

## 7. Anomaly Detection (`TABULAR ANOMALIES`)

Supports `ISOLATION FOREST`, `DBSCAN`, and `OUTLIER TREE`. Single-column queries automatically
route to univariate functions; multi-column lists route to `_mv` variants (`isolation_forest_mv`,
`dbscan_mv`) or `outlier_tree`. When `BY <id_col>` is supplied without an explicit `output_mode`,
the dialect automatically selects the algorithm's row-level mode (`'scores'` for Isolation Forest,
`'clusters'` for DBSCAN, `'outliers'` for Outlier Tree). Unknown `WITH (...)` options are rejected
with a `ParserException`:

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

SELECT order_id, anomaly_score, is_anomaly
FROM (
    TABULAR ANOMALIES ON raw_orders (amount)
    USING ISOLATION FOREST
    BY order_id
    WITH (contamination := 0.25)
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

Supports `AGAINST`, `TO`, and `VS` as synonyms (matching `anofox-scenario`), both named tables
and parenthesized subqueries `(SELECT ...)` (which require `COMPARE (...)`), and `COMPARE (...)`
with both default join diff and `USING HASH`. Unknown `WITH (...)` keys raise a `ParserException`:

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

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
SET active_grammar_extensions = ['tabular'];

SELECT order_id,
       TABULAR VALIDATE EMAIL customer_email          AS email_ok,
       TABULAR VALIDATE PHONE phone REGION 'DE'       AS phone_ok,
       TABULAR VALIDATE VAT vat_id VIA syntax         AS vat_syntax_ok,
       TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164 AS phone_e164,
       TABULAR PARSE VAT vat_id                       AS vat_parts,
       TABULAR MASK customer_email (EMAIL) USING partial AS email_masked,
       TABULAR MASK note (PHONE) USING redact         AS note_masked
FROM raw_orders
ORDER BY order_id;
```

Supported `TABULAR VALIDATE` domains:
- `EMAIL <expr> [VIA regex|dns|smtp]`
- `PHONE <expr> [REGION '<iso>']`
- `VAT <expr> [VIA syntax|checksum|prefix]` — **strictly offline** (never queries the live EU VIES
  service). `VIA checksum` (the default) lowers to `vat_is_valid` (prefix + format + check
  digits); `VIA syntax` lowers to `vat_is_valid_syntax` (prefix + format); `VIA prefix` lowers to
  offline `vat_exists` (known country prefix + ≥1 digit only — **weaker** than `syntax` and
  `checksum`). Passing `VIA vies` raises a `ParserException` because VAT validation is strictly
  offline. Prefer `VIA checksum` (or omit `VIA`) for validation.
- `IBAN`, `SSN`, `CREDIT_CARD`, `DE_TAX_ID`, `NINO`, `CRYPTO`

Supported `TABULAR PARSE` domains:
- `PHONE <expr> [REGION '<iso>'] [FORMAT E164|INTERNATIONAL|NATIONAL|RFC3966]`
- `VAT <expr>`
- `ADDRESS <expr>` (when built with libpostal)

---

## 10. Status Inspection (`SHOW TABULAR`)

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

SELECT model, task, status, backend FROM (SHOW TABULAR MODELS) ORDER BY model;
SELECT component, status FROM (SHOW TABULAR STATUS) ORDER BY component;
```

---

## 11. `SQL` Inspection Mode

Insert `SQL` right after the verb to return a single `sql` column containing the exact lowered
DuckDB SQL without executing the query (useful for auditing, CI gates, and debugging):

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

TABULAR CHECK SQL ON raw_orders (volume >= 1);
```

```text
┌──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│                                                         sql                                                          │
│                                                       varchar                                                        │
├──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┤
│ SELECT * FROM anofox_tab_run_checks_spec('[{"check_name":"volume","check_type":"volume","table_name":"raw_orders","l │
│ ower_threshold":1.0}]')                                                                                              │
└──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

TABULAR MASK SQL ON raw_orders (customer_email (EMAIL) USING partial);
```

```text
┌──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│                                                         sql                                                          │
│                                                       varchar                                                        │
├──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┤
│ SELECT * REPLACE (anofox_tab_pii_mask(customer_email, 'partial', list_value('EMAIL')) AS customer_email) FROM raw_or │
│ ders                                                                                                                 │
└──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

TABULAR PROFILE SQL ON raw_orders (amount);
TABULAR ANOMALIES SQL ON raw_orders (amount) USING ISOLATION FOREST;
TABULAR DIFF SQL raw_orders AGAINST raw_orders ON (order_id);
TABULAR MAP SQL note FROM raw_orders TO CATALOGUE raw_orders (order_id, note);
TABULAR MATCH SQL ON raw_orders BY order_id (customer_email = customer_email AS email);
TABULAR DEDUPE SQL ON raw_orders BY order_id (customer_email AS email, phone AS phone);
```

---

## 12. End-to-End Cleansing Pipeline

Chain `TABULAR CHECK`, `TABULAR MASK`, and inline `TABULAR PARSE` directly in CTEs — and compose
standard SQL functions like `money()`, `text_embed()`, or `text_dedupe_clusters()` in the same
query:

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];

WITH valid_orders AS (
    TABULAR CHECK ON raw_orders (
        amount > 0,
        TABULAR VALIDATE EMAIL customer_email
    ) ON VIOLATION DROP
),
masked AS (
    TABULAR MASK ON valid_orders (
        customer_email (EMAIL) USING partial,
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

```text
┌──────────┬─────────────────┬──────────────┬───────────────┐
│ order_id │ customer_email  │     note     │  phone_e164   │
│  int32   │     varchar     │   varchar    │    varchar    │
├──────────┼─────────────────┼──────────────┼───────────────┤
│        1 │ a***@*******.de │ Call [PHONE] │ +491711234567 │
│        3 │ c***@****.com   │ No PII here  │ +49891234567  │
└──────────┴─────────────────┴──────────────┴───────────────┘
```

---

## Unified Surface: Dialect Verbs vs. Standard SQL

Every capability in `anofox-tabular` is callable through standard SQL on both DuckDB 1.5.6 and
2.0+. The `'tabular'` dialect adds declarative syntax on DuckDB 2.0+ for the statement-heavy
workflows, including single-table clustering with `TABULAR DEDUPE`. Only the scalar constructors
(`text_embed`, `money`) stay on standard SQL:

| Capability | `'tabular'` Dialect (DuckDB 2.0+) | Portable Standard SQL (1.5.6+ & 2.0) |
|---|---|---|
| Quality suites & events | `TABULAR CHECK [EVENTS] ON ...` | `run_checks`, `run_checks_spec`, `*_events` |
| Row-level gating | `TABULAR CHECK ON ... ON VIOLATION TAG\|DROP\|QUARANTINE` | `WHERE` / `CASE` with `COALESCE(..., FALSE)` |
| PII masking & scans | `TABULAR MASK`, `TABULAR SCAN PII`, `TABULAR AUDIT PII` | `pii_mask` (2- & 3-arg), `pii_mask_value`, `pii_scan_table`, `pii_audit_table` |
| Span extraction | `TABULAR EXTRACT ...` | `text_extract` |
| Catalogue mapping | `TABULAR MAP ... TO CATALOGUE` | `text_map_to_catalogue` |
| Pair & record matching | `TABULAR MATCH [TYPES\|SCORE]` | `text_match_records`, `text_match_types`, `text_match_score` |
| Profiling | `TABULAR PROFILE [SUMMARY\|CORRELATIONS\|SEMANTIC TYPES]` | `profile_table`, `profile_summary`, `profile_correlations`, `profile_semantic_types` |
| Anomaly detection | `TABULAR ANOMALIES ... USING ...` | `isolation_forest(_mv)`, `dbscan(_mv)`, `outlier_tree` |
| Table & schema diffing | `TABULAR DIFF [TABLE\|SCHEMA]` | `diff_joindiff`, `diff_hashdiff`, `diff_schema` |
| Master-data validate/parse | `TABULAR VALIDATE ...`, `TABULAR PARSE ...` | `email_*`, `phonenumber_*`, `vat_*`, `postal_*`, `pii_is_valid_*` |
| Single-table deduplication | `TABULAR DEDUPE [SQL] ON ... BY ... (...) [BLOCK BY (...)] [WITH (...)]` | `text_dedupe_clusters(...)` |
| Embeddings & money | *(standard SQL by design)* | `text_embed(...)`, `money(...)`, `money_*` |

## Cross-Extension Dialect Boundaries

| Extension | Dialect | Verbs / Prefix | Purpose |
|-----------|---------|----------------|---------|
| `anofox-tabular` | `'tabular'` | `TABULAR CHECK/MASK/SCAN/AUDIT/EXTRACT/MAP ... TO CATALOGUE/MATCH/DEDUPE/PROFILE/ANOMALIES/DIFF`, `SHOW TABULAR MODELS\|STATUS` | Data quality, PII masking, span extraction, value→catalogue mapping, matching, dedupe, profiling, anomalies, table diff |
| `anofox-decide` | `'decide'` | `DECIDE`, `DECIDE CHECK`, `DECIDE MAP ... INTO`, `DECIDE JOIN`, `DECIDE PLOT` | Natural-language SQL, semantic policy checks, schema/column ETL mapping, semantic joins, chart synthesis |
| `anofox-scenario` | `'scenario'` | `DIFF SCENARIO <s1> (AGAINST\|TO\|VS) <s2>`, `SHOW SCENARIOS`, `AT (SCENARIO => ...)`, `WHAT IF` | Scenario/branch comparison and what-if evaluation |

> [!NOTE]
> **Under the hood:** For how `BuildTabularGrammarChanges` registers zero-keyword Packrat PEG
> rules on DuckDB 2.0+, how `UnwrapTabularNode` and `FinalizeTransformProcess` lower Execute vs.
> `SQL` ASTs, and how `duckdb-compat` keeps a single source tree building cleanly on DuckDB 1.5.6
> and 2.0.1, see
> [Architecture: DuckDB Compatibility & PEG Dialect](../architecture/07-duckdb-compat-and-peg-dialect.md)
> and [Architecture: Data Quality & Contract](../architecture/04-data-quality-and-contract.md).
