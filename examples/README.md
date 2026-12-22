# anofox-tabular Examples

Self-contained, runnable SQL and Python examples covering all 11 modules of `anofox-tabular`,
DuckDB 2.0's declarative `TABULAR` PEG dialect, DuckDB 1.5.6 portability, local CPU ggml models,
and enterprise cross-extension pipelines with `anofox-decide` and `anofox-visualization`.

## Quick Start

### Run the Offline Suite (`make check-examples`)

From the repository root:

```bash
# Run Tier 1 offline SQL examples (01..08; zero network, zero model downloads)
make check-examples

# Equivalent direct invocation with an explicit extension binary
DATAZOO_DISABLE_TELEMETRY=1 \
  ANOFOX_EXT_PATH=build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension \
  scripts/run_examples.sh
```

On DuckDB 1.5.x, `scripts/run_examples.sh` automatically skips the DuckDB 2.0-only PEG scripts
(`01`–`07`) and runs `08_portable_duckdb_1_5_surface.sql`.

### Run a Single SQL Example

```bash
# Using a community-installed extension:
DATAZOO_DISABLE_TELEMETRY=1 duckdb < examples/01_quickstart.sql

# Using a local build of the extension:
DATAZOO_DISABLE_TELEMETRY=1 scripts/duckdb-dev.sh < examples/01_quickstart.sql

# Or via the runner (handles local extension preload and isolated HOME):
scripts/run_examples.sh -v examples/01_quickstart.sql
```

### Runner Modes (`scripts/run_examples.sh`)

| Command | What it runs | Network / Models |
|---|---|---|
| `scripts/run_examples.sh` (or `make check-examples`) | Tier 1 offline core SQL (`01`–`08`) with an isolated empty `HOME` | Zero network, zero models, zero libpostal |
| `scripts/run_examples.sh --with-models` | Tier 1 + Tier 2 (`09`–`10`) using your real `HOME` | Cached local CPU ggml models |
| `scripts/run_examples.sh --all` | Tier 1 + Tier 2 + Tier 3 (`11`–`16` `compute.sql`) | Local ggml models + `anofox-decide` + `anofox-visualization` |
| `DASHBOARD_BIN=/path/to/dashboard scripts/run_examples.sh --render` | Tier 3 `dashboard --check --strict`, `--svg`, and `preview.html` (plus `decide_plot.sql` in `11`, `14`, `16` when `DECIDE_DUCKDB` is set) | Offline from committed `data/*.csv` (`DECIDE_DUCKDB` uses local `laya-multilingual`) |

Supported environment variables:

- `DUCKDB` — DuckDB CLI binary (auto-detects `build/${ANOFOX_BUILD:-release}/duckdb`, then `duckdb` on `PATH`)
- `ANOFOX_EXT_PATH` — path to `anofox_tabular.duckdb_extension` (auto-detects `build/${ANOFOX_BUILD:-release}/...` or installed community extension)
- `ANOFOX_DECIDE_EXT_PATH` / `ANOFOX_VIZ_EXT_PATH` — optional local paths for `anofox_decide` and `anofox_visualization` in Tier 3 (`--all`)
- `DASHBOARD_BIN` — path to the `anofox-visualization` `dashboard` CLI (`--render`)
- `DECIDE_DUCKDB` — optional DuckDB shell with `DECIDE PLOT` support (`--render` for `11`, `14`, `16`)

---

## Tier 1 — Offline Core SQL Examples (`01`–`08`)

Every Tier 1 script runs 100% offline with zero network calls, zero model downloads, and zero
libpostal dependency (`SET anofox_tab_text_auto_download = false;`).

| # | Example | Modules &amp; Dialect | What it demonstrates | DuckDB |
|---:|---|---|---|---|
| 1 | [`01_quickstart.sql`](01_quickstart.sql) | All core modules (`TABULAR` PEG) | 2-minute tour: `VALIDATE`/`PARSE`, `CHECK ON VIOLATION DROP\|TAG\|QUARANTINE`, scoped `MASK`, dataset `CHECK`, `PROFILE SUMMARY`, `ANOMALIES`, `DIFF`, strict `DEDUPE`, `SQL` audit mode, `SHOW TABULAR STATUS` | 2.0+ |
| 2 | [`02_master_data_hygiene.sql`](02_master_data_hygiene.sql) | Email, Phone, VAT, Money (`TABULAR` PEG) | Regex `email_validate`, 245-region phone `VALIDATE`/`PARSE` (`E164`, `INTERNATIONAL`, `NATIONAL`, `RFC3966`) + `phonenumber_match`, 28-country EU/GB VAT (`checksum`/`syntax`/`prefix` + `vat_normalize`/`vat_parse`), exact `DECIMAL(18,3)` `money()` arithmetic &amp; formatting | 2.0+ |
| 3 | [`03_data_quality_gates_and_events.sql`](03_data_quality_gates_and_events.sql) | Data quality, Events, Contract (`TABULAR` PEG) | Nightly supplier feed over 30 days: partitioned `TABULAR CHECK WITH (by := ...)`, `WARN` monitor-only rules, `run_checks_spec`, `TABULAR CHECK EVENTS` (`rel_count_change_events`, `metric_anomaly_iqr_events`, `rolling_values_in_set_events`), `ON VIOLATION TAG\|DROP\|QUARANTINE`, integration contract tags | 2.0+ |
| 4 | [`04_pii_audit_and_masking.sql`](04_pii_audit_and_masking.sql) | PII (pattern-only, `TABULAR` PEG) | Offline deterministic PII governance: `TABULAR VALIDATE IBAN\|DE_TAX_ID\|CREDIT_CARD`, scoped `TABULAR SCAN PII` &amp; `AUDIT PII`, `TABULAR MASK` comparing `redact`, `partial`, `asterisk`, and joinable `hash` pseudonymization | 2.0+ |
| 5 | [`05_anomaly_triage_and_explanations.sql`](05_anomaly_triage_and_explanations.sql) | Anomaly detection (`TABULAR` PEG) | Univariate &amp; multivariate `ISOLATION FOREST`, `DBSCAN`, and `OUTLIER TREE` (`BY id`, `output_mode := 'scores'\|'outliers'\|'summary'`) with human-readable rule explanations on order and shipment data | 2.0+ |
| 6 | [`06_migration_diff_and_profiling.sql`](06_migration_diff_and_profiling.sql) | Diffing &amp; Profiling (`TABULAR` PEG) | Legacy vs. target ERP cutover: `TABULAR DIFF SCHEMA`, `TABULAR DIFF TABLE` (join diff with `float_tolerance` and `USING HASH`), `TABULAR PROFILE`, `PROFILE SUMMARY`, and `PROFILE CORRELATIONS` | 2.0+ |
| 7 | [`07_strict_record_matching_and_dedupe.sql`](07_strict_record_matching_and_dedupe.sql) | Typed Matching &amp; Dedupe (`TABULAR` PEG) | Offline strict-field CRM resolution: `TABULAR MATCH`, `MATCH TYPES`, `MATCH SCORE`, strict conflict protection against household/VAT false merges, and `TABULAR DEDUPE ... BLOCK BY (...)` | 2.0+ |
| 8 | [`08_portable_duckdb_1_5_surface.sql`](08_portable_duckdb_1_5_surface.sql) | Full portable SQL API (zero PEG) | Complete zero-PEG tour running identically on DuckDB 1.5.6 and 2.0.1: `email_is_valid`, `phonenumber_format`, `vat_is_valid`, `money`, 3-arg `pii_mask`, `run_checks_spec`, `rel_count_change_events`, `isolation_forest_mv`, `outlier_tree`, `diff_joindiff`, `diff_schema`, `profile_table`, `profile_correlations`, and `text_dedupe_clusters` | 1.5.6 &amp; 2.0+ |

---

## Tier 2 — Local CPU Model SQL Examples (`09`–`10`)

Tier 2 exercises in-process quantized ggml CPU models (one-time SHA-256-verified download from
Hugging Face, or pre-provisioned offline mirror — see
[Network and privacy](../docs/reference/network-and-privacy.md)). Run with
`scripts/run_examples.sh --with-models`.

| # | Example | Local CPU Model(s) | What it demonstrates | DuckDB |
|---:|---|---|---|---|
| 9 | [`09_local_text_cleansing_and_dedupe.sql`](09_local_text_cleansing_and_dedupe.sql) | `granite-embedding-278m-multilingual` + `gliner2-multi-v1` | EN/DE ERP material &amp; vendor cleansing: `text_embed` + `array_cosine_similarity` kNN category imputation, `TABULAR MAP ... TO CATALOGUE` (`numbers := true`), fuzzy `TABULAR DEDUPE` with strict conflict guards, and `TABULAR EXTRACT` span extraction | 2.0+ |
| 10 | [`10_multilingual_ner_pii_pipeline.sql`](10_multilingual_ner_pii_pipeline.sql) | `bert-multi` NER | EN/DE customer support notes comparing pattern-only `TABULAR MASK` against full local ggml `bert-multi` NER masking with `pii_detect` residual PII counts | 2.0+ |

---

## Tier 3 — Enterprise Cross-Extension Examples (`11`–`16`)

Six end-to-end enterprise workflows demonstrating the closed adaptive loop across three sibling
DuckDB extensions:

1. **`anofox-tabular`** — validates master data, runs quality suites &amp; time-aware events, scans
   and masks PII/NER, detects anomalies, diffs migrations, profiles correlations/semantic types,
   and deduplicates records.
2. **`anofox-decide`** — evaluates the tabular diagnostics locally (`laya-multilingual`,
   `local_only := true`) to emit calibrated remediation decisions (`recommended_action`), select
   the dashboard's `viz_focus`, and (in `11`, `14`, `16`) synthesize verified `::ROLE` chart SQL
   via `DECIDE PLOT SQL`.
3. **`anofox-visualization`** — renders direct integration-contract SVGs (`anofox_plot_*`) and
   quality-adaptive `::ROLE` dashboards (`preview.svg`, `preview.html`) that read the committed
   `data/*.csv` snapshots offline via `getvariable('anofox_data')`.

| # | Example | Persona &amp; Decision | Adaptive Highlights | Preview |
|---:|---|---|---|---|
| 11 | [`11_nordwind_supplier_feed/`](11_nordwind_supplier_feed/README.md) | **Data Platform Engineer** — nightly supplier feed Go/No-Go | Check suites, `_events`, schema diff, Isolation Forest, `decide_choice` release gating, **`decide_plot.sql`** | [SVG](11_nordwind_supplier_feed/preview.svg) · [HTML](11_nordwind_supplier_feed/preview.html) |
| 12 | [`12_gruenwerk_crm_and_catalogue/`](12_gruenwerk_crm_and_catalogue/README.md) | **MDM / Data Steward** — CRM dedupe &amp; C-parts catalogue | Phone/VAT/email hygiene, `TABULAR DEDUPE` &amp; `MATCH`, Granite `TABULAR MAP TO CATALOGUE`, household chaining adjudication | [SVG](12_gruenwerk_crm_and_catalogue/preview.svg) · [HTML](12_gruenwerk_crm_and_catalogue/preview.html) |
| 13 | [`13_claims_gdpr_pii_audit/`](13_claims_gdpr_pii_audit/README.md) | **GDPR / Privacy Officer** — claims PII/NER &amp; Art. 9 audit | `TABULAR PROFILE SEMANTIC TYPES`, `SCAN`/`AUDIT PII`, pattern vs. `bert-multi` NER vs. `hash` masking, GDPR Art. 9 gating | [SVG](13_claims_gdpr_pii_audit/preview.svg) · [HTML](13_claims_gdpr_pii_audit/preview.html) |
| 14 | [`14_erp_cutover_readiness/`](14_erp_cutover_readiness/README.md) | **ERP Migration Lead** — SAP/CRM cutover gate | `TABULAR DIFF SCHEMA` &amp; `TABLE`, `money()` reconciliation, `PROFILE CORRELATIONS`, `OUTLIER TREE` explanations, **`decide_plot.sql`** | [SVG](14_erp_cutover_readiness/preview.svg) · [HTML](14_erp_cutover_readiness/preview.html) |
| 15 | [`15_procurement_po_notes_and_drift/`](15_procurement_po_notes_and_drift/README.md) | **Procurement Lead** — PO notes &amp; supplier lead-time drift | `TABULAR CHECK EVENTS`, `DBSCAN` &amp; `OUTLIER TREE`, VAT &amp; `money()`, Granite catalogue mapping, PO exception classification | [SVG](15_procurement_po_notes_and_drift/preview.svg) · [HTML](15_procurement_po_notes_and_drift/preview.html) |
| 16 | [`16_unknown_drop_adaptive_viz/`](16_unknown_drop_adaptive_viz/README.md) | **Analytics Engineer** — unknown drop Before/After cleansing | Auto-profiling, semantic types, `ON VIOLATION` gating, scoped masking, Granite kNN imputation, dual Before/After **`decide_plot.sql`** | [SVG](16_unknown_drop_adaptive_viz/preview.svg) · [HTML](16_unknown_drop_adaptive_viz/preview.html) |

### Tier 3 Folder Structure

Each Tier 3 folder follows a consistent layout:

```text
examples/11_nordwind_supplier_feed/
├── README.md          # Business question, persona, planted traps, adaptive loop & run commands
├── data.sql           # Deterministic synthetic enterprise data generator
├── compute.sql        # Native tabular -> decide -> visualization computation (writes data/*.csv & charts/*.svg)
├── decide_plot.sql    # DECIDE PLOT SQL synthesis (present in 11, 14, and 16)
├── dashboard.sql      # Quality-adaptive ::ROLE dashboard reading data/*.csv offline
├── data/*.csv         # Compact committed snapshots for offline dashboard opening
├── charts/*.svg       # Direct anofox_plot_* (and DECIDE PLOT) contract SVGs
├── preview.svg        # Headless rendered dashboard SVG (embedded in each README)
└── preview.html       # Standalone interactive HTML dashboard
```

---

## Python Pipeline Example (`examples/python/`)

[`examples/python/tabular_pipeline.py`](python/tabular_pipeline.py) (with
[`examples/python/pyproject.toml`](python/pyproject.toml)) demonstrates the modernized DuckDB
2.0.1 Python workflow using `anofox.connect()` (automatically honoring `ANOFOX_EXT_PATH` or a
local release build):

1. **DuckDB 2.0 PEG SQL** — dataset-level `TABULAR CHECK`, row-level `ON VIOLATION QUARANTINE`
   and `DROP`, offline pattern-scoped `TABULAR MASK`, strict `TABULAR DEDUPE ... BLOCK BY (...)`,
   and `TABULAR CHECK SQL` audit lowering.
2. **Portable DataFrame Helpers (DuckDB 1.5.6 &amp; 2.0.1)** — `conn.validate`, `validate.phone_format`,
   `vat.vat_is_valid`, `pii.pii_mask(..., types=..., replace=True)`, `conn.quality_check`,
   `conn.profile`, `diff.joindiff`, and `anomaly.isolation_forest` on pandas DataFrames.
3. **Optional SVG Export** — when `anofox-visualization` is installed locally or passed via
   `--viz-extension` / `ANOFOX_VIZ_EXT_PATH`, renders the dataset check contract directly to SVG
   via `anofox_plot_checks`.

Run with `uv`:

```bash
cd examples/python

# Using a locally built extension (offline, zero downloads):
DATAZOO_DISABLE_TELEMETRY=1 \
  ANOFOX_EXT_PATH=../../build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension \
  uv run python tabular_pipeline.py

# Optional: write the rendered check-contract SVG when anofox-visualization is available:
DATAZOO_DISABLE_TELEMETRY=1 \
  ANOFOX_EXT_PATH=../../build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension \
  uv run python tabular_pipeline.py --svg-out /tmp/supplier_checks.svg
```

---

## Further Reading

- [Project Overview &amp; Quick Start](../README.md)
- [Documentation Hub (Track 1 Guides &amp; Track 2 Architecture)](../docs/README.md)
- [Guide: TABULAR SQL Dialect (DuckDB 2.0+)](../docs/guides/tabular-sql-dialect.md)
- [Guide: Python Integration](../docs/guides/06-python.md)
- [API Conventions](../docs/api/00-conventions.md)
- [Network, Privacy &amp; Offline Provisioning](../docs/reference/network-and-privacy.md)
