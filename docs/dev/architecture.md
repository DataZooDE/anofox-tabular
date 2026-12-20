# Architecture (Moved to Track 2)

The architecture, execution-model, and module internals documentation for `anofox-tabular` now lives in **Track 2: [docs/architecture/README.md](../architecture/README.md)**.

## Architecture Chapters

| Chapter | Covers |
|---|---|
| [Architecture Hub](../architecture/README.md) | Two-track map, reading order, complete C++ source map across all 11 modules + PEG dialect, test inventory, glossary |
| [01 — Extension Architecture](../architecture/01-extension-architecture.md) | `LoadInternal` bootstrap order, dual-name aliases, `StatementSettings`, `DATAZOO_GUARD`, tracing, `bind_replace` vs. sibling-connection execution |
| [02 — Master Data & Parsing](../architecture/02-master-data-and-parsing.md) | Email 3-stage pipeline, clean-room Phone port, `libpostal` serialization & bundle lifecycle, 28-country VAT checksums, exact `DECIMAL(18,3)` Money |
| [03 — PII & NER Engine](../architecture/03-pii-and-ner-engine.md) | UTF-8 offset-preserving normalization, anti-false-positive gates, local `ggml` NER pool & windowing, overlap resolution, masking strategies |
| [04 — Data Quality & Integration Contract](../architecture/04-data-quality-and-contract.md) | Bind-time validation, `NaN`/overflow/UTC/SCD2 invariants, rolling windows, `run_checks`/`run_checks_spec`, `ON VIOLATION`, integration contract |
| [05 — Anomaly Detection, Diffing & Profiling](../architecture/05-anomaly-detection-and-diffing.md) | Isolation Forest, DBSCAN, OutlierTree, `diff_joindiff`/`diff_hashdiff`/`diff_schema`, table profiling & `profile_semantic_types` |
| [06 — Local Text Models & Deduplication](../architecture/06-local-text-models-and-dedupe.md) | Shared `ggml` text runtime, tokenizers, embeddings, hybrid catalogue mapping, typed matching, GLiNER2 extraction, tiered ANN deduplication |
| [07 — DuckDB Compatibility & PEG Dialect](../architecture/07-duckdb-compat-and-peg-dialect.md) | Single-source DuckDB v1.5.6/v2.0.1 shims and the DuckDB 2.0 `tabular` Packrat PEG SQL dialect |

## Contributor Runbooks

- [Building](building.md)
- [Testing](testing.md)
- [Updating DuckDB](updating-duckdb.md)
- [Python guide](../guides/06-python.md) (`python/` package wrapping the extension for pandas and polars)
