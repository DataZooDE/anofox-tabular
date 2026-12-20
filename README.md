<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/logo-dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/logo-light.svg">
    <img alt="anofox-tabular — Data quality, validation, PII masking, anomaly detection and local text SQL for DuckDB" src="docs/assets/logo-light.svg" width="460">
  </picture>
</p>

<h3 align="center">Data Quality, Validation, PII Masking, Anomaly Detection &amp; Local Text SQL for DuckDB</h3>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-BSL%201.1-blue.svg" alt="License: BSL 1.1"></a>
  <a href="https://duckdb.org"><img src="https://img.shields.io/badge/DuckDB-1.5.6%20%7C%202.0.1-green.svg" alt="DuckDB 1.5.6 | 2.0.1"></a>
  <a href="https://pypi.org/project/anofox-tabular/"><img src="https://img.shields.io/pypi/v/anofox-tabular.svg" alt="PyPI"></a>
  <img src="https://img.shields.io/badge/modules-11-blue.svg" alt="11 Modules">
  <a href="#claude-code-skills-plugin"><img src="https://img.shields.io/badge/Claude_Code-skills_plugin-8A2BE2.svg" alt="Claude Code Skills Plugin"></a>
</p>

---

**anofox-tabular** is a DuckDB C++ extension with ~100 in-process SQL functions across 11 modules for validating master data, running data quality suites, detecting and masking PII, scoring anomalies, diffing and profiling tables, and cleansing text with local CPU models. Everything runs inside DuckDB on **v1.5.6** and **v2.0** through portable SQL (`anofox_tab_*` and short aliases), with an opt-in DuckDB 2.0+ `'tabular'` PEG SQL dialect.

### Is This for You?

**A good fit if** you need:

- **Master-data hygiene in SQL** — validate and standardise emails (regex/DNS/SMTP), 245-region phone numbers, libpostal addresses, 28-country EU/GB VAT IDs, and exact `DECIMAL(18,3)` money values inside DuckDB.
- **Automated quality & migration gates** — run 18 checks, table-driven suites (`run_checks` / `run_checks_spec`), row-level `ON VIOLATION DROP|TAG|QUARANTINE` filters, and key-based or schema diffs in ETL and CI.
- **Local PII governance & outlier triage** — audit and mask structured identifiers plus multilingual ggml CPU NER entities, and score or explain outliers with Isolation Forest, DBSCAN, and OutlierTree.
- **Local EN/DE text cleansing & deduplication** — compute Granite/E5 embeddings, map messy descriptions to canonical catalogues, extract zero-shot spans (GLiNER2), and cluster duplicate records locally (offline after one-time model provisioning).

**Not a fit / sibling boundaries:** `anofox-tabular` runs in-process on single-node DuckDB tables with no external orchestrators or hosted LLM inference. Use [anofox-decide](https://github.com/DataZooDE/anofox-decide) for natural-language SQL, schema-to-schema ETL mapping, or semantic policy judgment; [anofox-similarity](https://github.com/DataZooDE/anofox-similarity) for MinHash/LSH, graph kernels, or calibrated similarity search; and [anofox-scenario](https://github.com/DataZooDE/anofox-scenario) for Git-like table branching, `WHAT IF` counterfactuals, and dry-run merges.

---

## Install & 60-Second Quick Start

```sql no-run
INSTALL anofox_tabular FROM community;
LOAD anofox_tabular;
-- Upgrade to the latest release:
-- FORCE INSTALL anofox_tabular FROM community;
```

Published for **DuckDB v1.5.6 and v2.0** on `linux_amd64`, `osx_arm64` (Apple silicon), and `windows_amd64` (the postal module is unavailable on Windows; Intel Macs were dropped in v2026.10.31). Releases use date versions such as `v2026.12.10` (check with `SELECT extension_version FROM duckdb_extensions() WHERE extension_name = 'anofox_tabular';`). Building from source: [docs/dev/building.md](docs/dev/building.md).

### Portable Standard SQL (DuckDB 1.5.6 & 2.0)

Self-contained example — validates contact and tax fields, masks email and credit card PII with deterministic pattern recognizers (scoped so no NER download occurs), and runs a table-level null-rate check:

```sql
LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';   -- hide [info] trace lines on stderr

-- 1. Validate & format master data
SELECT email_is_valid('anna@example.de')                AS email_ok,
       phonenumber_format('030 12345678', 'DE', 'E164') AS phone_e164,
       vat_is_valid('DE136695976')                      AS vat_ok;

-- 2. Mask PII in free text (3-arg type list uses offline pattern recognizers only)
SELECT pii_mask('Reach jane@corp.com, card 4111 1111 1111 1111', 'redact', ['EMAIL', 'CREDIT_CARD']) AS masked;

-- 3. Data quality check: returns a contract row with status and message
CREATE TABLE orders AS
SELECT i AS id,
       CASE WHEN i % 50 = 0 THEN NULL ELSE i % 7 END AS customer_id
FROM range(1, 501) t(i);

SELECT status, message FROM null_rate('orders', 'customer_id', 0.01);
```

```text
-- 1. Validate & format master data
┌──────────┬───────────────┬─────────┐
│ email_ok │  phone_e164   │ vat_ok  │
├──────────┼───────────────┼─────────┤
│ true     │ +493012345678 │ true    │
└──────────┴───────────────┴─────────┘
-- 2. Mask PII:  Reach [EMAIL], card [CREDIT_CARD]
-- 3. Check:     fail | Null rate 0.02 (10/500) exceeds maximum 0.01
```

> **Conventions to know upfront:** Every function has a canonical `anofox_tab_*` name and a short alias (`vat_is_valid` = `anofox_tab_vat_is_valid`). Email defaults to `'regex'` (format only; pass `'dns'`/`'smtp'` to query servers). NER PII types (`NAME`, `ORGANIZATION`, `LOCATION`) are **enabled by default**, so unscoped `pii_mask` / `pii_scan_table` downloads `bert-multi` (161 MiB) unless scoped to pattern types (as above) or `SET anofox_tab_text_auto_download = false;` is set first. See [API conventions](docs/api/00-conventions.md) for `TEMP`-table and `NULL`/error rules.

### DuckDB 2.0+ `'tabular'` PEG Dialect

On DuckDB 2.0+, activate the zero-keyword `tabular` dialect to compose row-level quality filters (`ON VIOLATION DROP|TAG|QUARANTINE`) and multi-column masking directly inside CTEs — every statement lowers to the standard `anofox_tab_*` functions:

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

CREATE TABLE raw_leads AS
SELECT * FROM (VALUES
    (1, 'anna@example.de', 'Call +49 171 1234567', 120.50),
    (2, 'bad-email',       'Mail b@example.com',    -5.00),
    (3, 'carl@acme.com',   'No contact info',       80.00)
) t(lead_id, customer_email, note, amount);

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
SELECT lead_id, customer_email, note, amount
FROM masked_leads
ORDER BY lead_id;
```

```text
┌─────────┬─────────────────┬─────────────────┬──────────────┐
│ lead_id │ customer_email  │      note       │    amount    │
├─────────┼─────────────────┼─────────────────┼──────────────┤
│       1 │ a***@*******.de │ Call [PHONE]    │       120.50 │
│       3 │ c***@****.com   │ No contact info │        80.00 │
└─────────┴─────────────────┴─────────────────┴──────────────┘
```

Row `2` (`bad-email`, `-5.00`) is dropped; rows `1` and `3` pass with partial email masking and phone-only redaction in `note`. See the full grammar, `SQL` audit mode, and DuckDB 1.5.6 equivalents in [docs/guides/tabular-sql-dialect.md](docs/guides/tabular-sql-dialect.md).

---

## Architecture

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/overview-architecture-dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/overview-architecture-light.svg">
    <img alt="anofox-tabular architecture: standard SQL and DuckDB 2.0 TABULAR dialect over 11 modules, dual execution engines, and shared native runtimes" src="docs/assets/overview-architecture-light.svg" width="880">
  </picture>
</p>

---

## Capabilities at a Glance

| Module | What it does | Guide &amp; API (Track 1) | Internals (Track 2) |
|---|---|---|---|
| **Text models** | Local Granite/E5 embeddings (`text_embed`), catalogue mapping (`text_map_to_catalogue`), typed matching (`text_match_score`, `text_match_records`), zero-shot GLiNER2 extraction (`text_extract`), and tiered ANN dedupe (`text_dedupe_clusters`) | [Guide](docs/guides/text-cleansing.md) · [API](docs/api/12-text.md) | [Ch. 06](docs/architecture/06-local-text-models-and-dedupe.md) |
| **Email** | Regex syntax check, async `c-ares` DNS MX lookup, and socket SMTP handshake validation | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/01-email.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **Phone** | 245-region libphonenumber parsing, validation, formatting (`E164`/international/national/RFC3966), and matching | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/03-phone.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **Postal** | libpostal address parsing and expansion (Linux/macOS, unavailable on Windows; ~500 MiB data bundle, ~3 GB RSS when loaded, serialized) | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/02-postal.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **Money** | Exact `DECIMAL(18,3)` currency-tagged money values, currency-safe arithmetic, and 38-currency formatting | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/04-money.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **VAT** | 28-country EU/GB VAT syntax validation and 16 national check-digit algorithms | [Guide](docs/guides/07-customer-master-data.md) · [API](docs/api/05-vat.md) | [Ch. 02](docs/architecture/02-master-data-and-parsing.md) |
| **PII &amp; NER** | Pattern/checksum recognizers, local ggml CPU NER, table scans/audits, and masking (`redact`, `partial`, `asterisk`, `hash`) | [Guide](docs/guides/04-pii.md) · [API](docs/api/06-pii.md) | [Ch. 03](docs/architecture/03-pii-and-ner-engine.md) |
| **Data quality** | 18 checks, time-aware `_events` outputs, `run_checks` / `run_checks_spec` suites, and integration contract | [Guide](docs/guides/02-data-quality-checks.md) · [API](docs/api/07-data-quality.md) | [Ch. 04](docs/architecture/04-data-quality-and-contract.md) |
| **Anomaly detection** | Isolation Forest (IF/EIF/SCiForest), DBSCAN, and OutlierTree with human-readable explanations | [Guide](docs/guides/03-anomaly-detection.md) · [API](docs/api/08-anomaly-detection.md) | [Ch. 05](docs/architecture/05-anomaly-detection-and-diffing.md) |
| **Diffing** | Row-level key diffs (`diff_joindiff`, `diff_hashdiff`) and column-level schema drift (`diff_schema`) | [Guide](docs/guides/05-diffing-and-migration.md) · [API](docs/api/09-diffing.md) | [Ch. 05](docs/architecture/05-anomaly-detection-and-diffing.md) |
| **Profiling** | Per-column statistics, table summaries, Pearson/Spearman correlations, and semantic type inference | [API](docs/api/10-profiling.md) | [Ch. 05](docs/architecture/05-anomaly-detection-and-diffing.md) |

On DuckDB 2.0+, `SET current_dialect = 'tabular';` adds the zero-keyword `'tabular'` PEG SQL dialect lowering to the same SQL functions — see the [TABULAR SQL dialect guide](docs/guides/tabular-sql-dialect.md) and [Ch. 07: DuckDB Compat &amp; PEG Dialect](docs/architecture/07-duckdb-compat-and-peg-dialect.md).

---

## Two Documentation Tracks

All documentation is indexed from the **[Two-Track Hub (`docs/README.md`)](docs/README.md)** with bidirectional `Under the hood` ↔ `See in practice` cross-links:

| Track 1 — Onboarding, Guides &amp; API Reference | Track 2 — Architecture, Algorithms &amp; Internals |
|---|---|
| Task-oriented walkthroughs ([01 Getting started](docs/guides/01-getting-started.md) through [09 TABULAR SQL dialect](docs/guides/tabular-sql-dialect.md)), complete signatures &amp; return schemas ([00 Conventions](docs/api/00-conventions.md) + 12 API pages), and operational reference ([Configuration](docs/reference/configuration.md), [Troubleshooting](docs/reference/troubleshooting.md)). | Seven source-grounded engineering chapters in [docs/architecture/README.md](docs/architecture/README.md): dual table-function execution, master-data parsers, PII/NER pipeline, DQ &amp; integration contract, anomaly/diff engines, local text ML/dedupe, and DuckDB 1.5.6/2.0 PEG lowering. |

---

## Claude Code Skills Plugin

This repository ships an installable [Claude Code](https://claude.com/claude-code) plugin with 7 source-verified skills encoding exact function signatures, output schemas, settings, and pitfalls (every SQL example is executed against the build in CI via `make check-docs`):

```text
/plugin marketplace add DataZooDE/anofox-tabular
/plugin install anofox-tabular@anofox-tabular
```

Included skills: `anofox-tabular-data-quality`, `anofox-tabular-anomaly`, `anofox-tabular-pii`, `anofox-tabular-text`, `anofox-tabular-master-data`, `anofox-tabular-diff`, and `anofox-tabular-profiling`. See the full catalog in [docs/README.md#ai-assistants-claude-code-plugin](docs/README.md#ai-assistants-claude-code-plugin), or test locally with `claude --plugin-dir ./plugins/anofox-tabular`.

---

## Python

Install via `uv add anofox-tabular` or `pip install anofox-tabular` (imported as `anofox`; add `[pandas]` or `[polars]` for DataFrames):

```python
import anofox, pandas as pd
from anofox import validate

conn = anofox.connect()  # installs/loads anofox_tabular into DuckDB
df = pd.DataFrame({"email": ["ana@example.com", "bob(at)example.com"]})
print(validate.email_is_valid(conn, df, column="email"))
```

Every SQL function also works from R, Node.js, Go, Rust, or Java via `INSTALL anofox_tabular FROM community`. See the [Python guide](docs/guides/06-python.md), [python/README.md](python/README.md), and [examples/README.md](examples/README.md).

---

## Network, Privacy & Offline Use

Core validation (email `regex`, phone, VAT), money, non-semantic checks, anomaly detection, diffing, statistical profiling, and pattern-based PII process data locally without sending table values.
Network access occurs for: first-use SHA-256-verified Hugging Face downloads of local NER/text models (supports local `file://` mirrors via `anofox_tab_text_model_base_url`; for air-gapped runs, provision once with `enable_external_access = true` or pre-populate caches, then run locked-down jobs with `anofox_tab_text_auto_download = false` and `enable_external_access = false`), libpostal data (`anofox_tab_postal_auto_download = false`), explicit `dns`/`smtp` email modes (cleartext `RCPT TO` on port 25), hosted `anofox-decide` models (gated by `allow_remote := true` in `profile_semantic_types` / `text_match_*` / `text_dedupe_clusters`, whereas `semantic_check` / `run_checks` / `run_checks_spec` follow `anofox-decide`'s configured model without `allow_remote`), and pseudonymous usage telemetry to PostHog EU (no table data or SQL; set `DATAZOO_DISABLE_TELEMETRY=1` before `LOAD` to also suppress the load event, or `SET anofox_telemetry_enabled = false` for later events).
See [Network and privacy](docs/reference/network-and-privacy.md), [Configuration](docs/reference/configuration.md), and [TELEMETRY.md](TELEMETRY.md) for full egress boundaries and air-gapped provisioning.

---

## License, Citation & Acknowledgments

**License:** [Business Source License 1.1](LICENSE). Internal production, development, and evaluation use is permitted; offering the extension to third parties on a hosted or embedded basis requires a commercial license from [DataZoo GmbH](https://www.datazoo.de). Each version converts to MPL 2.0 five years after first publication. Bundled licenses: [THIRD_PARTY_NOTICE](THIRD_PARTY_NOTICE).

```bibtex
@software{anofox_tabular,
  title  = {Anofox Tabular: Data Quality and Validation for DuckDB},
  author = {Joachim Rosskopf and DataZoo GmbH},
  year   = {2026},
  url    = {https://github.com/DataZooDE/anofox-tabular}
}
```

**Acknowledgments:** Built on [DuckDB](https://duckdb.org), [libpostal](https://github.com/openvenues/libpostal), [anofox-ggml-adapter](https://github.com/DataZooDE/anofox-ggml-adapter) / ggml and Hugging Face models (IBM Granite, Multilingual E5, GLiNER2, Davlan NER-HRL), [c-ares](https://github.com/c-ares/c-ares), [spdlog](https://github.com/gabime/spdlog), [curl](https://curl.se/), [OpenSSL](https://www.openssl.org/), [isotree](https://github.com/david-cortes/isotree), and Google's [libphonenumber](https://github.com/google/libphonenumber).

Support &amp; contributions: [GitHub Issues](https://github.com/DataZooDE/anofox-tabular/issues) · [GitHub Discussions](https://github.com/DataZooDE/anofox-tabular/discussions) · [Contributing](CONTRIBUTING.md).
