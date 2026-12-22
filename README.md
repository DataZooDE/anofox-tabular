<p align="center">
  <img src="docs/assets/logo.svg" alt="Anofox Logo" width="72" height="72">
</p>

<h1 align="center">anofox-tabular</h1>
<p align="center"><strong>Data quality, master-data validation, PII masking, anomaly detection &amp; local text SQL for DuckDB</strong></p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-BSL%201.1-blue.svg" alt="License: BSL 1.1"></a>
  <a href="https://duckdb.org"><img src="https://img.shields.io/badge/DuckDB-2.0.1%20%7C%201.5.6-green.svg" alt="DuckDB 2.0.1 and 1.5.6"></a>
  <a href="https://github.com/DataZooDE/anofox-tabular/actions/workflows/MainDistributionPipeline.yml"><img src="https://github.com/DataZooDE/anofox-tabular/actions/workflows/MainDistributionPipeline.yml/badge.svg?branch=main" alt="Build"></a>
  <a href="https://pypi.org/project/anofox-tabular/"><img src="https://img.shields.io/pypi/v/anofox-tabular.svg" alt="PyPI"></a>
  <a href="#claude-code-skills-plugin"><img src="https://img.shields.io/badge/Claude%20Code-skills%20plugin-D97757.svg" alt="Claude Code skills plugin"></a>
</p>

<p align="center">
  <a href="#installation">Install</a> ·
  <a href="#quick-start">Quick Start</a> ·
  <a href="#capabilities">Capabilities</a> ·
  <a href="#5-duckdb-156-portable-surface">1.5.6 Surface</a> ·
  <a href="examples/README.md">Examples</a> ·
  <a href="docs/README.md">Guides (Track 1)</a> ·
  <a href="docs/architecture/README.md">Architecture (Track 2)</a> ·
  <a href="docs/api/00-conventions.md">API Ref</a> ·
  <a href="#claude-code-skills-plugin">Claude Skills</a>
</p>

<p align="center">
  <img src="docs/assets/architecture-overview.svg" alt="anofox-tabular architecture: master data, tables and views, free-text notes, and rules and models flow through the optional DuckDB 2.0 Tabular SQL PEG dialect or standard anofox_tab_* SQL API into five core engine areas producing validated and masked rows, quality and PII audits, anomalies and diffs, and clusters and extracted spans" width="880">
</p>

**anofox-tabular** is an in-process DuckDB C++ extension with ~100 SQL functions across 11 modules
for validating master data, running data quality suites, detecting and masking PII, scoring
anomalies, diffing and profiling tables, and cleansing text with local CPU models. On DuckDB 2.0+,
the opt-in zero-keyword `'tabular'` PEG SQL dialect compiles declarative pipelines straight to
the same portable `anofox_tab_*` functions available on DuckDB 1.5.6.

```sql
INSTALL anofox_tabular FROM community;
LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET current_dialect = 'tabular';   -- DuckDB 2.0+ declarative TABULAR SQL

CREATE OR REPLACE TABLE leads AS
SELECT * FROM (VALUES
    (1, 'anna@example.de', '+49 171 1234567', 'DE136695976', 'Call +49 171 1234567', 120.50),
    (2, 'bad-email',       '030 987654',      'DE000',       'Mail b@example.com',    -5.00),
    (3, 'carl@acme.com',   '+49 89 1234567',  'ATU99999999', 'No contact info',       80.00)
) t(lead_id, email, phone, vat_id, note, amount);

-- 1. Gate rows, mask PII, normalize phone numbers, and verify VAT check digits
WITH valid AS (
    TABULAR CHECK ON leads (
        amount > 0,
        TABULAR VALIDATE EMAIL email
    ) ON VIOLATION DROP
),
masked AS (
    TABULAR MASK ON valid (
        email (EMAIL) USING partial,
        note (PHONE) USING redact
    )
)
SELECT lead_id,
       email,
       note,
       TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164 AS phone_e164,
       TABULAR VALIDATE VAT vat_id AS vat_ok
FROM masked
ORDER BY lead_id;

-- 2. Dataset-level quality gate returning contract rows
SELECT check_name, status, value
FROM (
    TABULAR CHECK ON leads (
        volume >= 1,
        null_rate(email) <= 0.01,
        unique(lead_id)
    )
)
ORDER BY check_name;
```

> **DuckDB 1.5.6?** The `'tabular'` PEG syntax above requires DuckDB 2.0+ and is **off by default**
> until you run `SET active_grammar_extensions = ['tabular'];` (composable with other DuckDB 2.0
> grammar extensions) or `SET current_dialect = 'tabular';`. On DuckDB 1.5.6 — or in parameterized
> apps — use the identical portable `anofox_tab_*` functions and short aliases (`email_is_valid`,
> `pii_mask`, `run_checks_spec`, `text_dedupe_clusters`). See
> [§5, DuckDB 1.5.6 Portable Surface](#5-duckdb-156-portable-surface).

> **Built for AI pair-programming.** Seven [Claude Code skills](#claude-code-skills-plugin) encode
> every function signature, output schema, setting, and gotcha:
> `/plugin marketplace add DataZooDE/anofox-tabular` → `/plugin install anofox-tabular@anofox-tabular`.

---

## Is This for You?

**A good fit if** you need:

- **Master-data hygiene in SQL** — validate and standardize emails (regex/DNS/SMTP), 245-region phone numbers, libpostal addresses, 28-country EU/GB VAT IDs, and exact `DECIMAL(18,3)` money values inside DuckDB.
- **Automated quality &amp; migration gates** — run 18 checks, table-driven suites (`run_checks` / `run_checks_spec`), row-level `ON VIOLATION DROP|TAG|QUARANTINE` filters, and key-based or schema diffs in ETL and CI.
- **Local PII governance &amp; outlier triage** — audit and mask structured identifiers plus multilingual ggml CPU NER entities, and score or explain outliers with Isolation Forest, DBSCAN, and OutlierTree.
- **Local EN/DE text cleansing &amp; deduplication** — compute Granite/E5 embeddings, map messy descriptions to canonical catalogues, extract zero-shot spans (GLiNER2), and cluster duplicate records locally (offline after one-time model provisioning).

**Not a fit / sibling boundaries:** `anofox-tabular` runs in-process on single-node DuckDB tables with no external orchestrators or hosted LLM inference. Use [anofox-decide](https://github.com/DataZooDE/anofox-decide) for natural-language SQL, schema-to-schema ETL mapping, or semantic policy judgment; [anofox-similarity](https://github.com/DataZooDE/anofox-similarity) for MinHash/LSH, graph kernels, or calibrated similarity search; and [anofox-scenario](https://github.com/DataZooDE/anofox-scenario) for Git-like table branching, `WHAT IF` counterfactuals, and dry-run merges.

---

## Installation

```sql no-run
INSTALL anofox_tabular FROM community;
LOAD anofox_tabular;
SET current_dialect = 'tabular';   -- DuckDB 2.0+ only
-- Upgrade to the latest release:
-- FORCE INSTALL anofox_tabular FROM community;
```

Published for **DuckDB v1.5.6 and v2.0.1** on `linux_amd64`, `osx_arm64` (Apple silicon), and
`windows_amd64` (the postal module is unavailable on Windows; Intel Macs were dropped in
v2026.10.31). Releases use date versions such as `v2026.12.21`:

```sql no-run
SELECT extension_version FROM duckdb_extensions() WHERE extension_name = 'anofox_tabular';
```

<details>
<summary>Build from source (Git, CMake, Ninja, C++17, vcpkg)</summary>

```bash
git clone --recurse-submodules https://github.com/DataZooDE/anofox-tabular.git
cd anofox-tabular
GEN=ninja make release
scripts/duckdb-dev.sh   # launches DuckDB 2.0 with the local extension loaded
```

Full prerequisites and libpostal setup: [docs/dev/building.md](docs/dev/building.md).

</details>

---

## Quick Start

Enable the zero-keyword DuckDB 2.0 `'tabular'` dialect per session with
`SET current_dialect = 'tabular';`. For DuckDB 1.5.6, skip straight to
[§5, DuckDB 1.5.6 Portable Surface](#5-duckdb-156-portable-surface).

### 1. Validate, Gate &amp; Mask in One CTE

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

CREATE TABLE raw_leads AS
SELECT * FROM (VALUES
    (1, 'anna@example.de', '+49 171 1234567', 'DE136695976', 'Call +49 171 1234567', 120.50),
    (2, 'bad-email',       '030 987654',      'DE000',       'Mail b@example.com',    -5.00),
    (3, 'carl@acme.com',   '+49 89 1234567',  'ATU99999999', 'No contact info',       80.00)
) t(lead_id, customer_email, phone, vat_id, note, amount);

WITH valid_leads AS (
    TABULAR CHECK ON raw_leads (
        amount > 0,
        TABULAR VALIDATE EMAIL customer_email
    ) ON VIOLATION DROP
),
masked_leads AS (
    TABULAR MASK ON valid_leads (
        customer_email (EMAIL) USING partial,
        note (PHONE) USING redact
    )
)
SELECT lead_id,
       customer_email,
       note,
       TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164 AS phone_e164,
       TABULAR VALIDATE VAT vat_id AS vat_ok
FROM masked_leads
ORDER BY lead_id;
```

```text
┌─────────┬─────────────────┬─────────────────┬───────────────┬─────────┐
│ lead_id │ customer_email  │      note       │  phone_e164   │ vat_ok  │
├─────────┼─────────────────┼─────────────────┼───────────────┼─────────┤
│       1 │ a***@*******.de │ Call [PHONE]    │ +491711234567 │ true    │
│       3 │ c***@****.com   │ No contact info │ +49891234567  │ false   │
└─────────┴─────────────────┴─────────────────┴───────────────┴─────────┘
```

Row `2` (`bad-email`, `-5.00`) is dropped; scoped `(EMAIL)` and `(PHONE)` masks use deterministic
pattern recognizers only, so no NER model download occurs.

### 2. Dataset Check Suites &amp; Row Quarantine

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

CREATE TABLE dq_orders AS
SELECT * FROM (VALUES
    (1, 'anna@example.de', 'paid',  120.50),
    (2, 'bad-email',       'open',   -5.00),
    (3, 'carl@acme.com',   'paid',   80.00),
    (4, 'dora@acme.de',    'paid',   NULL)
) t(order_id, customer_email, status, amount);

-- Dataset-level suite grouped by status (returns the 11-column contract table)
SELECT check_name, identifier, value, status
FROM (
    TABULAR CHECK ON dq_orders WITH (by := 'status') (
        volume >= 1,
        null_rate(customer_email) <= 0.01,
        unique(order_id),
        values(status) IN ('paid', 'open') >= 1.0
    )
)
ORDER BY check_name, identifier;

-- Row-level tagging: NULL fails closed to FALSE
SELECT order_id, _check_passed, _failed_checks
FROM (
    TABULAR CHECK ON dq_orders (
        pos_amt: amount > 0,
        valid_email: TABULAR VALIDATE EMAIL customer_email,
        not_null(order_id)
    ) ON VIOLATION TAG
)
ORDER BY order_id;

-- Quarantine only failing rows
SELECT order_id, _failed_checks
FROM (
    TABULAR CHECK ON dq_orders (
        pos_amt: amount > 0,
        valid_email: TABULAR VALIDATE EMAIL customer_email
    ) ON VIOLATION QUARANTINE
)
ORDER BY order_id;
```

```text
┌──────────┬───────────────┬────────────────────────┐
│ order_id │ _check_passed │     _failed_checks     │
├──────────┼───────────────┼────────────────────────┤
│        1 │ true          │ []                     │
│        2 │ false         │ [pos_amt, valid_email] │
│        3 │ true          │ []                     │
│        4 │ false         │ [pos_amt]              │
└──────────┴───────────────┴────────────────────────┘
```

### 3. Profile, Detect Anomalies, Diff &amp; Deduplicate

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

SELECT * FROM (TABULAR PROFILE SUMMARY ON dq_orders);

SELECT order_id, anomaly_score, is_anomaly
FROM (
    TABULAR ANOMALIES ON dq_orders (amount)
    USING ISOLATION FOREST
    BY order_id
    WITH (contamination := 0.25, output_mode := 'scores')
)
ORDER BY order_id;

SELECT count(*) AS diff_rows
FROM (TABULAR DIFF TABLE dq_orders AGAINST dq_orders ON (order_id));

SELECT column_name, drift
FROM (TABULAR DIFF SCHEMA dq_orders TO dq_orders)
ORDER BY column_name;

-- Single-table deduplication (strict-only offline example — zero model downloads)
CREATE TABLE suppliers (id INT, code VARCHAR, country_code VARCHAR, region VARCHAR);
INSERT INTO suppliers VALUES
    (1, 'ACME-01', 'DE', 'EU'),
    (2, 'ACME-01', 'DE', 'EU'),
    (3, 'ACME-01', 'AT', 'EU'),
    (4, 'ACME-01', 'DE', 'NA');

SELECT id, cluster_id, cluster_size
FROM (
    TABULAR DEDUPE ON suppliers BY id (code AS identifier, country_code AS identifier)
    BLOCK BY (region)
    WITH (threshold := 1.0)
)
ORDER BY id;
```

### 4. Local Text Models, SQL Audit Mode &amp; Status

Insert `SQL` right after any verb to print the exact DuckDB 1.5.6-portable SQL string without
executing it or loading model weights:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

TABULAR CHECK SQL ON dq_orders (volume >= 1);
TABULAR EXTRACT SQL (quantity, unit, product) FROM dq_orders.status;
TABULAR MAP SQL status FROM dq_orders TO CATALOGUE dq_orders (order_id, status);
TABULAR DEDUPE SQL ON suppliers BY id (code AS identifier, country_code AS identifier);

SELECT model, task, status, backend FROM (SHOW TABULAR MODELS) ORDER BY model;
SELECT component, status FROM (SHOW TABULAR STATUS) ORDER BY component;
```

When model weights are downloaded (one-time SHA-256-verified fetch from Hugging Face; see
[Text cleansing workflows](docs/guides/text-cleansing.md)):

```sql no-run
-- DuckDB 2.0+ (downloads GLiNER2 / Granite on first run unless cached)
TABULAR EXTRACT (quantity, unit, product) FROM order_notes.note WITH (threshold := 0.5);

TABULAR MAP description FROM requests
TO CATALOGUE materials (material_id, description)
WITH (min_score := 0.75, numbers := true);
```

### 5. DuckDB 1.5.6 Portable Surface

Every `TABULAR` statement lowers strictly to portable `anofox_tab_*` SQL functions and short
aliases that run identically on **DuckDB 1.5.6 and 2.0.1** (no `SET current_dialect` needed).
Use `TABULAR <VERB> SQL` on DuckDB 2.0 to print the exact 1.5.6-compatible query for any statement.

```sql
-- Portable standard SQL (DuckDB 1.5.6 & 2.0.1)

-- 1. Validate & format master data
SELECT email_is_valid('anna@example.de')                AS email_ok,
       phonenumber_format('030 12345678', 'DE', 'E164') AS phone_e164,
       vat_is_valid('DE136695976')                      AS vat_ok;

-- 2. Mask PII with deterministic pattern recognizers (no NER download)
SELECT pii_mask('Reach jane@corp.com, card 4111 1111 1111 1111', 'redact', ['EMAIL', 'CREDIT_CARD']) AS masked;

-- 3. Single check & inline JSON check suite
CREATE TABLE p_orders AS
SELECT i AS id,
       CASE WHEN i % 50 = 0 THEN NULL ELSE i % 7 END AS customer_id
FROM range(1, 501) t(i);

SELECT status, message FROM null_rate('p_orders', 'customer_id', 0.01);

SELECT check_name, status, value
FROM run_checks_spec('[{"check_name":"volume","check_type":"volume","table_name":"p_orders","lower_threshold":1.0}]');

-- 4. Single-table deduplication (strict-only offline example)
CREATE TABLE p_suppliers (id INT, code VARCHAR, country_code VARCHAR, region VARCHAR);
INSERT INTO p_suppliers VALUES
    (1, 'ACME-01', 'DE', 'EU'),
    (2, 'ACME-01', 'DE', 'EU'),
    (3, 'ACME-01', 'AT', 'EU'),
    (4, 'ACME-01', 'DE', 'NA');

SELECT id, cluster_id, cluster_size
FROM text_dedupe_clusters('p_suppliers', 'id', ['code', 'country_code'],
                          kinds := MAP {'code': 'identifier', 'country_code': 'identifier'},
                          block_by := ['region'],
                          threshold := 1.0)
ORDER BY id;
```

```text
-- 1. Validate & format:  true | +493012345678 | true
-- 2. Mask PII:           Reach [EMAIL], card [CREDIT_CARD]
-- 3. null_rate check:    fail | Null rate 0.02 (10/500) exceeds maximum 0.01
-- 3. run_checks_spec:    volume | pass | 500.0
-- 4. Dedupe clusters:    1 -> (1, 2), 2 -> (1, 2), 3 -> (3, 1), 4 -> (4, 1)
```

| Area | DuckDB 2.0 PEG (`'tabular'`) | Portable SQL Functions (1.5.6 &amp; 2.0.1) |
|---|---|---|
| **Quality suites &amp; events** | `TABULAR CHECK [EVENTS] ON ...` | `run_checks`, `run_checks_spec`, `null_rate`, `volume`, `rel_count_change_events`, … |
| **Row-level gating** | `TABULAR CHECK ... ON VIOLATION TAG\|DROP\|QUARANTINE` | `WHERE` / `CASE` with `COALESCE(..., FALSE)` |
| **PII &amp; NER** | `TABULAR MASK`, `TABULAR SCAN PII`, `TABULAR AUDIT PII` | `pii_mask` (2- &amp; 3-arg), `pii_mask_value`, `pii_scan_table`, `pii_scan_query`, `pii_audit_table`, `pii_audit_query` |
| **Span extraction** | `TABULAR EXTRACT` | `text_extract` |
| **Catalogue mapping** | `TABULAR MAP ... TO CATALOGUE` | `text_map_to_catalogue` |
| **Record matching** | `TABULAR MATCH [TYPES\|SCORE]` | `text_match_records`, `text_match_types`, `text_match_score` |
| **Deduplication** | `TABULAR DEDUPE` | `text_dedupe_clusters` |
| **Profiling** | `TABULAR PROFILE [SUMMARY\|CORRELATIONS\|SEMANTIC TYPES]` | `profile_table`, `profile_summary`, `profile_correlations`, `profile_semantic_types` |
| **Anomaly detection** | `TABULAR ANOMALIES ... USING ...` | `isolation_forest`, `isolation_forest_mv`, `dbscan`, `dbscan_mv`, `outlier_tree` (plus `*_query` subquery variants) |
| **Table &amp; schema diff** | `TABULAR DIFF [TABLE\|SCHEMA]` | `diff_joindiff`, `diff_hashdiff`, `diff_schema` |
| **Master data** | `TABULAR VALIDATE`, `TABULAR PARSE` | `email_is_valid`, `phonenumber_format`, `vat_is_valid`, `postal_parse_address`, `pii_is_valid_iban`, … |
| **Status** | `SHOW TABULAR MODELS`, `SHOW TABULAR STATUS` | `text_model_status`, `anofox_ner_status`, `anofox_contract_version` |
| **Embeddings &amp; money** | *(standard SQL on both versions)* | `text_embed`, `money`, `money_add`, `money_format`, … |

> **Conventions to know upfront:** Every function has a canonical `anofox_tab_*` name and a short
> alias (`vat_is_valid` = `anofox_tab_vat_is_valid`). Email defaults to `'regex'` (format only;
> pass `'dns'`/`'smtp'` to query servers). NER PII types (`NAME`, `ORGANIZATION`, `LOCATION`) are
> **enabled by default**, so unscoped `pii_mask` / `pii_scan_table` downloads `bert-multi`
> (161 MiB) unless scoped to pattern types (as above) or `SET anofox_tab_text_auto_download = false;`
> is set first. See [API conventions](docs/api/00-conventions.md) for `TEMP`-table and `NULL`/error rules.

---

## Capabilities

| Module | DuckDB 2.0 PEG | What it does | Guide &amp; API (Track 1) | Internals (Track 2) |
|---|---|---|---|---|
| **Text models** | `TABULAR EXTRACT`, `MAP`, `MATCH`, `DEDUPE`, `SHOW TABULAR MODELS` | Local Granite/E5 embeddings, catalogue mapping, typed matching, zero-shot GLiNER2 extraction, and tiered ANN dedupe | [Guide](docs/guides/text-cleansing.md) · [API](docs/api/12-text.md) | [Ch. 06](docs/architecture/06-local-text-models-and-dedupe.md) |
| **Email** | `TABULAR VALIDATE EMAIL` | Regex syntax check, async `c-ares` DNS MX lookup, and socket SMTP handshake validation | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/01-email.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **Phone** | `TABULAR VALIDATE/PARSE PHONE` | 245-region libphonenumber parsing, validation, formatting (`E164`/international/national/RFC3966), and matching | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/03-phone.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **Postal** | `TABULAR PARSE ADDRESS` | libpostal address parsing and expansion (Linux/macOS, unavailable on Windows; ~500 MiB bundle, ~3 GB RSS, serialized) | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/02-postal.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **Money** | *(standard SQL)* | Exact `DECIMAL(18,3)` currency-tagged money values, currency-safe arithmetic, and 38-currency formatting | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/04-money.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **VAT** | `TABULAR VALIDATE/PARSE VAT` | 28-country EU/GB VAT syntax validation, 16 national check-digit algorithms, and offline `VIA prefix` | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/05-vat.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **PII &amp; NER** | `TABULAR MASK`, `SCAN PII`, `AUDIT PII` | Pattern/checksum recognizers, local ggml CPU NER, table scans/audits, and 4 masking strategies (`redact`, `partial`, `asterisk`, `hash`) | [Guide](docs/guides/04-pii.md) · [API](docs/api/06-pii.md) | [Ch. 03](docs/architecture/03-pii-and-ner-engine.md) |
| **Data quality** | `TABULAR CHECK [EVENTS]` | 18 checks, time-aware `_events` outputs, `run_checks` / `run_checks_spec` suites, row-level `ON VIOLATION`, and integration contract | [Guide](docs/guides/02-data-quality-checks.md) · [API](docs/api/07-data-quality.md) | [Ch. 04](docs/architecture/04-data-quality-and-contract.md) |
| **Anomaly detection** | `TABULAR ANOMALIES` | Isolation Forest (IF/EIF/SCiForest), DBSCAN, and OutlierTree with human-readable explanations | [Guide](docs/guides/03-anomaly-detection.md) · [API](docs/api/08-anomaly-detection.md) | [Ch. 05](docs/architecture/05-anomaly-detection-and-diffing.md) |
| **Diffing** | `TABULAR DIFF [TABLE\|SCHEMA]` | Row-level key diffs (`diff_joindiff`, `diff_hashdiff`) and column-level schema drift (`diff_schema`) | [Guide](docs/guides/05-diffing-and-migration.md) · [API](docs/api/09-diffing.md) | [Ch. 05](docs/architecture/05-anomaly-detection-and-diffing.md) |
| **Profiling** | `TABULAR PROFILE` | Per-column statistics, table summaries, Pearson/Spearman correlations, and semantic type inference | [API](docs/api/10-profiling.md) | [Ch. 05](docs/architecture/05-anomaly-detection-and-diffing.md) |

---

## Examples

Explore 16 runnable SQL examples across all 11 modules plus a modernized DuckDB 2.0 Python
pipeline in **[examples/README.md](examples/README.md)**:

- **Tier 1 — Offline Core SQL (`01`–`08`):** zero network, zero model downloads, zero libpostal
  (including `08_portable_duckdb_1_5_surface.sql` for DuckDB 1.5.6 &amp; 2.0.1). Run the full
  offline suite with `make check-examples` or `scripts/run_examples.sh`.
- **Tier 2 — Local CPU Models (`09`–`10`):** local Granite 278M / GLiNER2 text cleansing and
  multilingual `bert-multi` NER PII masking (`scripts/run_examples.sh --with-models`).
- **Tier 3 — Enterprise Cross-Extension (`11`–`16`):** six realistic workflows combining
  `anofox-tabular`, `anofox-decide`, and `anofox-visualization` with committed CSVs, SVGs, and
  adaptive dashboards (`scripts/run_examples.sh --all`).
- **Python Pipeline:** [`examples/python/tabular_pipeline.py`](examples/python/tabular_pipeline.py)
  pairing DuckDB 2.0 `TABULAR` PEG SQL with portable pandas DataFrame helpers and optional SVG
  check rendering.

---

## Two Documentation Tracks

All documentation is indexed from the **[Two-Track Hub (`docs/README.md`)](docs/README.md)** with bidirectional `Under the hood` ↔ `See in practice` cross-links:

| Track 1 — Onboarding, Guides &amp; API Reference | Track 2 — Architecture, Algorithms &amp; Internals |
|---|---|
| Task-oriented walkthroughs ([01 Getting started](docs/guides/01-getting-started.md) through [09 TABULAR SQL dialect](docs/guides/tabular-sql-dialect.md)), complete signatures &amp; return schemas ([00 Conventions](docs/api/00-conventions.md) + 12 API pages), and operational reference ([Configuration](docs/reference/configuration.md), [Troubleshooting](docs/reference/troubleshooting.md)). | Seven source-grounded engineering chapters in [docs/architecture/README.md](docs/architecture/README.md): dual table-function execution, master-data parsers, PII/NER pipeline, DQ &amp; integration contract, anomaly/diff engines, local text ML/dedupe, and DuckDB 1.5.6/2.0 PEG lowering. |

---

## Multi-Language Support (Python)

Install via `uv add anofox-tabular` or `pip install anofox-tabular` (imported as `anofox`; add
`[pandas]` or `[polars]` for DataFrames). Every SQL function also works from R, Node.js, Go, Rust,
or Java via `INSTALL anofox_tabular FROM community`.

```python
import anofox, pandas as pd
from anofox import validate

conn = anofox.connect()  # installs/loads anofox_tabular into DuckDB

# DuckDB 2.0+ PEG dialect
conn.execute("SET current_dialect = 'tabular';")
print(conn.execute("TABULAR CHECK ON (SELECT 1 AS id) (id > 0) ON VIOLATION TAG").df())

# Portable DataFrame API (DuckDB 1.5.6 & 2.0.1)
df = pd.DataFrame({"email": ["ana@example.com", "bob(at)example.com"]})
print(validate.email_is_valid(conn, df, column="email"))
```

See the [Python guide](docs/guides/06-python.md), [python/README.md](python/README.md),
[examples/python/tabular_pipeline.py](examples/python/tabular_pipeline.py), and
[examples/README.md](examples/README.md).

---

## Claude Code Skills Plugin

This repository ships an installable [Claude Code](https://claude.com/claude-code) plugin with 7
source-verified skills encoding exact function signatures, output schemas, settings, and pitfalls
(every SQL example is executed against the build in CI via `make check-docs`):

```text
/plugin marketplace add DataZooDE/anofox-tabular
/plugin install anofox-tabular@anofox-tabular
```

Included skills: `anofox-tabular-data-quality`, `anofox-tabular-anomaly`, `anofox-tabular-pii`,
`anofox-tabular-text`, `anofox-tabular-master-data`, `anofox-tabular-diff`, and
`anofox-tabular-profiling`. See the full catalog in
[docs/README.md#ai-assistants-claude-code-plugin](docs/README.md#ai-assistants-claude-code-plugin),
or test locally with `claude --plugin-dir ./plugins/anofox-tabular`.

---

## Network, Privacy &amp; Offline Use

Core validation (email `regex`, phone, VAT), money, non-semantic checks, anomaly detection,
diffing, statistical profiling, and pattern-based PII process data locally without sending table
values. Network access occurs for:

- **Local model downloads** — first-use SHA-256-verified Hugging Face fetches of NER/text models (supports local `file://` mirrors via `anofox_tab_text_model_base_url`; for air-gapped runs, provision once with `enable_external_access = true` or pre-populate caches, then run with `anofox_tab_text_auto_download = false` and `enable_external_access = false`).
- **libpostal data** — honors `enable_external_access`; disable auto-download with `anofox_tab_postal_auto_download = false`.
- **Explicit `dns`/`smtp` email modes** — honors `enable_external_access` and blocks non-public/private IP targets by default (`anofox_tab_email_allow_private_ips = false`); cleartext `RCPT TO` on port 25 (default `'regex'` is offline).
- **Hosted `anofox-decide` models** — gated by `allow_remote := true` across `profile_semantic_types`, `text_match_*`, `text_dedupe_clusters`, `semantic_check`, `run_checks`, and `run_checks_spec` (local/stub models only by default).
- **Usage telemetry** — pseudonymous load/event telemetry to PostHog EU (no table data or SQL; honors `enable_external_access = false`, `DATAZOO_DISABLE_TELEMETRY=1` before `LOAD`, or `SET anofox_telemetry_enabled = false` for later events).

See [Network and privacy](docs/reference/network-and-privacy.md),
[Configuration](docs/reference/configuration.md), and [TELEMETRY.md](TELEMETRY.md) for full
egress boundaries and air-gapped provisioning.

---

## License, Citation &amp; Acknowledgments

**License:** [Business Source License 1.1](LICENSE). Internal production, development, and
evaluation use is permitted; offering the extension to third parties on a hosted or embedded basis
requires a commercial license from [DataZoo GmbH](https://www.datazoo.de). Each version converts
to MPL 2.0 five years after first publication. Bundled licenses:
[THIRD_PARTY_NOTICE](THIRD_PARTY_NOTICE).

```bibtex
@software{anofox_tabular,
  title  = {Anofox Tabular: Data Quality and Validation for DuckDB},
  author = {Joachim Rosskopf and DataZoo GmbH},
  year   = {2026},
  url    = {https://github.com/DataZooDE/anofox-tabular}
}
```

**Acknowledgments:** Built on [DuckDB](https://duckdb.org),
[libpostal](https://github.com/openvenues/libpostal),
[anofox-ggml-adapter](https://github.com/DataZooDE/anofox-ggml-adapter) / ggml and Hugging Face
models (IBM Granite, Multilingual E5, GLiNER2, Davlan NER-HRL),
[c-ares](https://github.com/c-ares/c-ares),
[curl](https://curl.se/), [OpenSSL](https://www.openssl.org/),
[isotree](https://github.com/david-cortes/isotree), and Google's
[libphonenumber](https://github.com/google/libphonenumber).

Support &amp; contributions: [GitHub Issues](https://github.com/DataZooDE/anofox-tabular/issues) ·
[GitHub Discussions](https://github.com/DataZooDE/anofox-tabular/discussions) ·
[Contributing](CONTRIBUTING.md).

<p align="center">
  <sub>Built with care by <a href="https://www.datazoo.de">DataZoo GmbH</a></sub>
</p>
