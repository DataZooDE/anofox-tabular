# anofox-tabular Documentation

**anofox-tabular** documentation is organized into **two interlinked tracks**: **Track 1** gives
you task-oriented guides, complete SQL API references, and operational checklists; **Track 2**
explains the C++ architecture, algorithms, invariants, and trade-offs behind each module.

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/two-track-map-dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="assets/two-track-map-light.svg">
    <img alt="Two-track documentation map linking Track 1 guides and API reference with Track 2 architecture chapters" src="assets/two-track-map-light.svg" width="880">
  </picture>
</p>

- Every **Track 1** guide links straight to its matching **Track 2** internals chapter via
  **`Under the hood`** callouts.
- Every **Track 2** chapter links back to the corresponding **Track 1** guide, API page, and
  tests via **`See in practice`** callouts.

---

## Pick Your Reading Path

| You are… | Start here | Next |
|---|---|---|
| **First-time DuckDB analyst** | [01 Getting started](guides/01-getting-started.md) | [00 API conventions](api/00-conventions.md) · [09 TABULAR SQL dialect (DuckDB 2.0+)](guides/tabular-sql-dialect.md) |
| **Data Platform / CI engineer** | [02 Data quality checks](guides/02-data-quality-checks.md) | [05 Diffing and migration](guides/05-diffing-and-migration.md) · [11 Integration contract](api/11-integration-contract.md) |
| **Privacy &amp; GDPR lead** | [04 PII](guides/04-pii.md) | [Network and privacy](reference/network-and-privacy.md) · [Ch. 03 PII &amp; NER Engine](architecture/03-pii-and-ner-engine.md) |
| **Master-data &amp; text cleansing engineer** | [07 Customer master data](guides/07-customer-master-data.md) | [08 Text cleansing workflows](guides/text-cleansing.md) · [12 Local text models](api/12-text.md) |
| **Python / Pandas / Polars user** | [06 Python](guides/06-python.md) | [python/README.md](../python/README.md) · [examples/python/tabular_pipeline.py](../examples/python/tabular_pipeline.py) |
| **Hands-on / end-to-end examples** | [Examples Suite](../examples/README.md) | Tier 1 offline SQL (`01`–`08`) · Tier 2 local models (`09`–`10`) · Tier 3 cross-extension (`11`–`16`) |
| **Extension contributor / algorithm auditor** | [Architecture Hub](architecture/README.md) | [Ch. 01 Extension Architecture](architecture/01-extension-architecture.md) · [Building](dev/building.md) · [Testing](dev/testing.md) |

---

## Track 1 — Onboarding, Guides &amp; API Reference

### Guides

Task-oriented walkthroughs. Every SQL example creates its own sample data and runs against the
extension in CI (`make check-docs`).

| Guide | What you do |
|---|---|
| [01 Getting started](guides/01-getting-started.md) | Install, load, verify release version, and run your first check, PII mask, anomaly score, and table profile |
| [02 Data quality checks](guides/02-data-quality-checks.md) | Run single checks, build a table-driven suite (`run_checks` / `run_checks_spec`), store check history, and gate CI |
| [03 Anomaly detection](guides/03-anomaly-detection.md) | Score rows with Isolation Forest and DBSCAN, explain group outliers with OutlierTree, and gate pipelines |
| [04 PII](guides/04-pii.md) | Detect, audit, and mask structured identifiers and local ggml NER entities across free text and tables |
| [05 Diffing and migration](guides/05-diffing-and-migration.md) | Compare two table versions row-by-row and schema-by-schema to sign off a migration |
| [06 Python](guides/06-python.md) | Use the `anofox` Python package with pandas, polars, or pyarrow DataFrames |
| [07 Customer master data](guides/07-customer-master-data.md) | Validate and standardise emails, 245-region phones, libpostal addresses, EU/GB VAT numbers, and exact money values |
| [08 Text cleansing workflows](guides/text-cleansing.md) | Map messy descriptions to catalogues, extract order-note spans, profile unknown extracts, impute categories, and deduplicate records (`text_dedupe_clusters`) |
| [09 TABULAR SQL dialect (DuckDB 2.0+)](guides/tabular-sql-dialect.md) | Use the DuckDB 2.0+ `SET current_dialect = 'tabular'` syntax (`TABULAR CHECK`, `MASK`, `EXTRACT`, `MAP`, `MATCH`, `PROFILE`, `ANOMALIES`, `DIFF`, `SQL` audit mode) and 1.5.6 equivalents |

### API Reference

One page per module with exact signatures, parameter order, named arguments, return schemas,
`NULL`/error rules, and runnable examples.

| Page | Covers |
|---|---|
| [00 Conventions](api/00-conventions.md) | Canonical `anofox_tab_*` names vs. short aliases, positional/named parameters, `TEMP` table rules, `TRY()`, tracing |
| [01 Email](api/01-email.md) | `email_is_valid`, `email_validate`, `email_config` (regex, async `c-ares` DNS MX, socket SMTP) |
| [02 Postal](api/02-postal.md) | `postal_parse_address`, `postal_expand_address`, `postal_load_data` (libpostal, Linux/macOS) |
| [03 Phone](api/03-phone.md) | `phonenumber_parse`, `phonenumber_is_valid`, `phonenumber_format`, `phonenumber_region`, `phonenumber_match` (245 regions) |
| [04 Money](api/04-money.md) | Exact `DECIMAL(18,3)` money constructors, currency-safe arithmetic, and 38-currency formatting |
| [05 VAT](api/05-vat.md) | 28-country EU/GB VAT syntax validation, 16 check-digit algorithms, normalization, and formatting |
| [06 PII](api/06-pii.md) | `pii_detect`, `pii_mask` (2-arg &amp; 3-arg type filter), `pii_scan_table`, `pii_audit_table`, deterministic validators, `anofox_ner_status` |
| [07 Data quality](api/07-data-quality.md) | 18 checks, time-aware `_events` companions, `run_checks` table suites, and inline JSON `run_checks_spec` |
| [08 Anomaly detection](api/08-anomaly-detection.md) | `isolation_forest` / `isolation_forest_mv`, `dbscan` / `dbscan_mv`, `outlier_tree`, `id_column`, output modes |
| [09 Diffing](api/09-diffing.md) | `diff_joindiff` (`float_tolerance`, `changed_columns`), `diff_hashdiff`, `diff_schema` |
| [10 Profiling](api/10-profiling.md) | `profile_table`, `profile_summary`, `profile_correlations`, `profile_semantic_types` |
| [11 Integration contract](api/11-integration-contract.md) | `anofox_contract_version`, output tags, and schemas shared with sibling anofox extensions |
| [12 Local text models](api/12-text.md) | `text_embed`, `text_extract`, `text_map_to_catalogue`, `text_match_score`, `text_match_records`, `text_match_types`, `text_dedupe_clusters`, `text_model_status`, `text_download_model` |

### Reference

| Page | Covers |
|---|---|
| [Configuration](reference/configuration.md) | Every SQL setting with type, scope, default, and deprecated alias mapping |
| [Network and privacy](reference/network-and-privacy.md) | Every network surface, SHA-256 artifact pinning, offline `file://` mirrors, and telemetry opt-outs |
| [Troubleshooting](reference/troubleshooting.md) | Common binder/runtime errors, `TEMP` table diagnostics, and exact fixes |

---

## Track 2 — Architecture, Algorithms &amp; Internals

Engineering deep dives grounded directly in `src/` — design trade-offs, data structures,
failure modes, complexity, and C++ Source Maps.

| Chapter | Focus |
|---|---|
| [Architecture Hub &amp; Source Map](architecture/README.md) | Two-track model, recommended reading order, full C++ Source Map across all 11 modules + PEG dialect, Chapter ↔ Guide matrix |
| [01 Extension Architecture](architecture/01-extension-architecture.md) | `LoadInternal` init order, dual-name registration, `DATAZOO_GUARD`, atomic-gated stderr tracing, `bind_replace` SQL rewrites vs. native secondary-connection scans |
| [02 Master Data &amp; Parsing](architecture/02-master-data-and-parsing.md) | 3-stage email (`c-ares`/SMTP state machine), clean-room libphonenumber + generated metadata, libpostal mutex serialization, VAT check digits, `DECIMAL(18,3)` money |
| [03 PII &amp; NER Engine](architecture/03-pii-and-ner-engine.md) | Byte-offset-preserving UTF-8 normalization, deterministic anti-false-positive gates, local ggml CPU NER executor pool, overlap resolution, and masking |
| [04 Data Quality &amp; Integration Contract](architecture/04-data-quality-and-contract.md) | Bind-time validation, `NaN`/`±Inf`/SCD2 timestamp semantics, rolling time windows &amp; `_events`, `run_checks` / `run_checks_spec`, fail-closed `ON VIOLATION`, contract tags |
| [05 Anomaly Detection, Diffing &amp; Profiling](architecture/05-anomaly-detection-and-diffing.md) | IF / EIF / SCiForest splits, 1D vs. multivariate DBSCAN, OutlierTree mixed-type splits, `diff_joindiff` vs. `diff_hashdiff`, semantic profiling short-circuiting |
| [06 Local Text Models &amp; Deduplication](architecture/06-local-text-models-and-dedupe.md) | Shared runtime (`src/anofox_text_runtime.cpp`: atomic SHA-256 store, mmap safetensors, ggml pool), Unigram/WordPiece tokenizers, Granite/E5, `cosine + 0.75 * Tversky` catalogue mapping, GLiNER2, tiered AVX2 ANN dedupe &amp; blind-gate limits |
| [07 DuckDB Compatibility &amp; PEG Dialect](architecture/07-duckdb-compat-and-peg-dialect.md) | Single-source DuckDB v1.5.6 + v2.0.1 build via `duckdb-compat`/SFINAE, Packrat PEG `DialectExtension`, zero-keyword `TABULAR` lowering, Execute vs. `SQL` audit symmetry |

---

## AI Assistants (Claude Code Plugin)

The repository ships an installable [Claude Code](https://claude.com/claude-code) plugin under
[`plugins/anofox-tabular/`](../plugins/anofox-tabular/) with seven source-verified skills. Each
skill gives your assistant exact signatures, return columns, settings, and pitfalls (including
`TEMP` table rules, positional vs. named parameters, and offline/network switches).

Install in any Claude Code session:

```text
/plugin marketplace add DataZooDE/anofox-tabular
/plugin install anofox-tabular@anofox-tabular
```

| Skill | Covers |
|---|---|
| [`anofox-tabular-data-quality`](../plugins/anofox-tabular/skills/anofox-tabular-data-quality/SKILL.md) | 18 checks, `_events` outputs, `run_checks` / `run_checks_spec` suites with result history, integration contract |
| [`anofox-tabular-anomaly`](../plugins/anofox-tabular/skills/anofox-tabular-anomaly/SKILL.md) | Isolation Forest, DBSCAN, and OutlierTree: output modes, `id_column`, explanations, pipeline gating |
| [`anofox-tabular-pii`](../plugins/anofox-tabular/skills/anofox-tabular-pii/SKILL.md) | PII detection and masking (2-arg &amp; 3-arg), table scans and audits, local ggml NER settings |
| [`anofox-tabular-text`](../plugins/anofox-tabular/skills/anofox-tabular-text/SKILL.md) | Embeddings, GLiNER2 extraction, catalogue mapping, typed matching, `text_dedupe_clusters`, verified downloads, and shared text settings |
| [`anofox-tabular-master-data`](../plugins/anofox-tabular/skills/anofox-tabular-master-data/SKILL.md) | Email, 245-region phone, EU/GB VAT, libpostal address, and exact money validation and standardisation |
| [`anofox-tabular-diff`](../plugins/anofox-tabular/skills/anofox-tabular-diff/SKILL.md) | `diff_joindiff`, `diff_hashdiff`, `diff_schema`, and migration sign-off checklists |
| [`anofox-tabular-profiling`](../plugins/anofox-tabular/skills/anofox-tabular-profiling/SKILL.md) | `profile_table`, `profile_summary`, `profile_correlations`, and `profile_semantic_types` |

Every SQL fence in the skills is verified against the release build by `make check-docs`;
`make check-plugin` validates manifests and frontmatter, and `make eval-plugin` runs the on-demand
skill-selection eval suite (see [Testing](dev/testing.md)). Test local edits with
`claude --plugin-dir ./plugins/anofox-tabular`.

---

## Developer Runbooks

| Page | Covers |
|---|---|
| [Building](dev/building.md) | Source builds with CMake, Ninja, vcpkg, git submodules, and optional libpostal |
| [Testing](dev/testing.md) | SQLLogicTests, NER matrix, docs coverage test, `check_doc_snippets.py`, Python tests, plugin evals |
| [Updating DuckDB](dev/updating-duckdb.md) | Single-source DuckDB v1.5.6 and v2.0.1 maintenance, `duckdb-compat`, and local version checks |

Elsewhere: [../README.md](../README.md) (project overview &amp; 60-second quick start) ·
[../examples/README.md](../examples/README.md) (16 SQL examples + Python pipeline) ·
[../TELEMETRY.md](../TELEMETRY.md) (telemetry envelope &amp; opt-out) ·
[dev/architecture.md](dev/architecture.md) (contributor pointer to Track 2) ·
[API_REFERENCE.md](API_REFERENCE.md) (legacy anchor map to `api/`).
