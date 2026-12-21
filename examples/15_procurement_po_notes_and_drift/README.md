# Procurement Lead-Time Drift & Bilingual PO Notes Audit

> **Business question:** *"Which suppliers are drifting — and what do their PO notes hide?"*

- **Persona:** Procurement & Supply Chain Lead at a DACH industrial manufacturer preparing Q3 supplier business reviews across 6 suppliers and 180 purchase-order (PO) lines (Jan–Jun 2026).
- **Interactive Dashboard:** [Open `preview.html`](preview.html) (offline — reads committed `data/*.csv` with zero native models required).

![Dashboard Preview](preview.svg)

---

## The Quality-Adaptive Loop (`anofox-tabular` → `anofox-decide` → `anofox-visualization`)

1. **Detect & Enrich (`anofox-tabular`, DuckDB 2.0 PEG `'tabular'` dialect)** — `compute.sql` runs offline VAT check-digit validation (`TABULAR VALIDATE VAT`), time-aware drift and status-contract event monitoring (`TABULAR CHECK EVENTS` with `METRIC_ANOMALY_IQR` and `ROLLING_VALUES`), multivariate anomaly detection (`TABULAR ANOMALIES ... USING DBSCAN` and `OUTLIER TREE`), local Granite 278M catalogue mapping with numeric-dimension guarding (`TABULAR MAP ... TO CATALOGUE ... WITH (numbers := true)`), auditable span extraction lowering (`TABULAR EXTRACT SQL`), and exact `DECIMAL(18,3)` overcharge accounting (`money()` / `money_multiply()` / `money_subtract()`).
2. **Diagnose & Route (`anofox-decide`, local `laya-multilingual`)** — every flagged PO exception is classified directly from its bilingual (EN/DE) free-text PO remark into calibrated root-cause probabilities (`CAPACITY_SHORTAGE`, `PRICE_DISPUTE`, `FORCE_MAJEURE`, `DATA_ENTRY_ERROR`), routed through company procurement policy (`QUALIFY_SECOND_SOURCE`, `DISPUTE_INVOICE`, `RAISE_SAFETY_STOCK`, `AUTO_APPROVE`), and aggregated into supplier- and portfolio-level `viz_focus` directives (`lead_time_drift`, `price_outlier`, `spec_mismatch`).
3. **Adapt & Visualize (`anofox-visualization`)** — exports direct integration-contract SVGs (`charts/events.svg` via `anofox_plot_events` and `charts/decision_dist.svg` via `anofox_plot_distribution`) and feeds the offline `::ROLE` adaptive dashboard (`dashboard.sql` → `preview.svg` / `preview.html`), where the executive verdict callout (`QUALIFY_SECOND_SOURCE`), red KPI alert thresholds, lead-time drift spotlight boxplot, DBSCAN/OutlierTree scatter, and prioritized remediation queue adapt automatically to `anofox-decide`'s verdict and `viz_focus`.

---

## Planted Enterprise Traps (`data.sql`)

| Planted Trap | Where | How the Pipeline Catches & Routes It |
|---|---|---|
| **Furnace relining lead-time drift** (`13.0d` Q1 → `18.9d` Q2, tail `22.1d`) | `SUP-02` (`RheinGuss Metallbau GmbH`, Apr–Jun) | `TABULAR CHECK EVENTS (METRIC_ANOMALY_IQR)` raises upper IQR alarms + `ROLLING_VALUES` catches `backorder_hold` status drift + `DBSCAN` / `OutlierTree` flag extreme lines → `anofox-decide` reads DE/EN furnace remarks as `CAPACITY_SHORTAGE` and recommends `QUALIFY_SECOND_SOURCE` (`viz_focus = lead_time_drift`). |
| **Unapproved +250% alloy surcharges** (€16,031 disputed exposure) | `SUP-05` (`AlpenHydraulik AG`, 6 May–Jun lines) | `DBSCAN` noise + `OutlierTree` explanations (`z = 5.59`) + exact `money()` overcharge → `anofox-decide` classifies `PRICE_DISPUTE` (90.5%) and routes `DISPUTE_INVOICE` (`viz_focus = price_outlier`). |
| **Isolated 10× ERP decimal-shift typos** (`142.00` vs `14.20` EUR) | `SUP-01` (`NordStahl Precision GmbH`, 2 lines) | Flagged by `OutlierTree + DBSCAN`, but bilingual remark notes honest typing error with credit note issued → `anofox-decide` separates `DATA_ENTRY_ERROR` (99.2%) from commercial disputes and recommends `AUTO_APPROVE`. |
| **External weather & rail freight strikes** | `SUP-03` (`Benelux`) & `SUP-06` (`Atelier Lyon`) | Late deliveries flagged by `OutlierTree` / drift rule → `anofox-decide` identifies `FORCE_MAJEURE` and prescribes `RAISE_SAFETY_STOCK`. |
| **Invalid supplier EU VAT IDs** | `SUP-04` (`DE123456789`) & `SUP-06` (`FR00999999999`) | Caught deterministically offline by `TABULAR VALIDATE VAT vat_id VIA checksum` without any external VIES call. |
| **Off-spec metric sizing traps** (`M24x160` vs `M10x40`, `940 mm PN100`) | `SUP-04` (`SuedAlu Komponenten GmbH`, 4 lines) | `TABULAR MAP ... TO CATALOGUE` with Granite 278M + `numbers := true` prevents false cross-sizing matches (`86.7%` supplier match vs `100%` on compliant lines) → `viz_focus = spec_mismatch`. |

---

## Direct Integration-Contract Charts

| Chart | Producer → Plot Macro | Preview |
|---|---|---|
| [`charts/events.svg`](charts/events.svg) | `TABULAR CHECK EVENTS` (`metric_anomaly_iqr_events` + `rolling_values_in_set_events`) → `anofox_plot_events` | ![Drift Events](charts/events.svg) |
| [`charts/decision_dist.svg`](charts/decision_dist.svg) | `decide_answers` root-cause `distribution` map → `anofox_plot_distribution` | ![Decision Distribution](charts/decision_dist.svg) |

---

## Files in This Example

| File | Role |
|---|---|
| [`data.sql`](data.sql) | Deterministic synthetic data generator (6 suppliers, 10 canonical catalogue SKUs, 180 bilingual PO lines) |
| [`compute.sql`](compute.sql) | Full `anofox-tabular` + `anofox-decide` + `anofox-visualization` computation exporting `data/*.csv` and `charts/*.svg` |
| [`dashboard.sql`](dashboard.sql) | Offline quality-adaptive `anofox-visualization` `::ROLE` dashboard (reads `coalesce(nullif(getvariable('anofox_data'), ''), 'data')`) |
| `data/*.csv` | Compact exported tables (`po_lines_enriched`, `supplier_summary`, `po_events`, `po_decisions`, `decision_distribution`, `extract_sql`, `portfolio_verdict`) |
| `charts/*.svg` | Direct contract SVGs (`events.svg`, `decision_dist.svg`) |
| [`preview.svg`](preview.svg) / [`preview.html`](preview.html) | Rendered static SVG preview and self-contained interactive HTML dashboard |

---

## Run & Regenerate

```bash
cd examples/15_procurement_po_notes_and_drift

# 1. Recompute tabular checks, anomalies, Granite catalogue map, decide routing, CSVs & contract SVGs
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 duckdb -unsigned -bail -c ".read compute.sql"

# 2. Validate and render the offline adaptive dashboard
dashboard --check --strict dashboard.sql
dashboard --svg dashboard.sql preview.svg
dashboard dashboard.sql preview.html
```

> **Note on `TABULAR EXTRACT SQL`:** `compute.sql` exports the exact DuckDB 1.5.6-portable span-extraction SQL (`data/extract_sql.csv`) without downloading `gliner2-multi-v1`. Remove the `SQL` keyword in `compute.sql` once `gliner2-multi-v1` is cached locally to extract live spans (`quantity`, `unit`, `item_spec`, `lead_time_days`, `unit_price`) from `po_lines.po_note`.
