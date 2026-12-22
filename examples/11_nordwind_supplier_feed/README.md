# Example 11: Nordwind Nightly Supplier Feed — Go / No-Go & Adaptive Remediation

> **Business question:** *"Is today's supplier feed safe to load — and what should we do?"*
>
> **Persona:** Data Platform Engineer on duty at 07:00 before Nordwind's nightly price and stock export loads into the e-commerce product catalogue. Publishing a broken file puts wrong prices or missing stock live within the hour; holding the feed keeps yesterday's snapshot online for another day.

![Dashboard Preview](preview.svg)

Open the interactive offline dashboard in your browser: **[preview.html](preview.html)** (reads precomputed CSVs in `data/` without running native models).

---

## Planted Data Traps (35 Nightly Deliveries, ~123 SKUs / Night)

`data.sql` generates 35 deterministic nightly deliveries (`2026-09-11` to `2026-10-15`, ~4,287 staging rows stacked with `UNION BY NAME` semantics) containing seven realistic supplier-feed incidents:

| Delivery | Incident | Planted Defect | `anofox-tabular` Signal | `anofox-decide` Action & `viz_focus` |
|---|---|---|---|---|
| `2026-09-18` | Cut-off upload | Truncated at 52 SKUs (−57.7% vs 7-day mean) | `volume`, `rel_count_change_events` | `HOLD_USE_YESTERDAY` · `volume_or_freshness` |
| `2026-09-23` | Duplicate SKUs | EDI retry appended 14 duplicate SKU rows | `duplicate_count` | `QUARANTINE_AND_LOAD` · `volume_or_freshness` |
| `2026-09-27..28` | USD leak | 16 Audio SKUs quoted in `USD` instead of `EUR` | `values_in_set` | `QUARANTINE_AND_LOAD` · `price_anomalies` |
| `2026-10-01` | Late arrival | File arrived at `07:35` (SLA `06:00`, warning only) | `freshness` (monitor_only) | `AUTO_LOAD` · `volume_or_freshness` |
| `2026-10-05..06` | Cents bug (×100) | Kitchen prices exported in cents (mean `148.10 €`) | `agg`, `metric_anomaly_iqr_events`, Isolation Forest | `HOLD_USE_YESTERDAY` · `price_anomalies` |
| `2026-10-10` | Stale re-send | Re-sent `2026-10-09` verbatim (`price_valid_from` 32 h old, 0 price changes) | `freshness` (`<= 30h`) | `HOLD_USE_YESTERDAY` · `volume_or_freshness` |
| `2026-10-14` | Healthy baseline | All checks pass, arrived `05:29` | All `pass` | `AUTO_LOAD` · `healthy` |
| **`2026-10-15`** | **Breaking EDI export (today)** | `stock_qty` renamed to `stock_level`, new `promo_flag`, 10 blank EANs (8.1%), 2 truncated EANs, 5 decimal-drop ×100 price spikes, arrived `08:52` | `TABULAR DIFF SCHEMA`, `TABULAR CHECK`, `ON VIOLATION QUARANTINE` (17 rows), `metric_anomaly_iqr_events`, `TABULAR ANOMALIES ... USING ISOLATION FOREST`, `TABULAR PROFILE` | **`ESCALATE_SUPPLIER_EDI` · `schema_drift`** |

---

## The Closed Adaptive Loop (`tabular -> decide -> visualization`)

1. **Measure (`anofox-tabular` in `compute.sql`):**
   - `SET current_dialect = 'tabular';` runs the nightly `TABULAR CHECK` suite (`volume`, `duplicate_count`, `null_rate`, `regex`, `values`, `agg`) plus per-day `freshness` checks.
   - `rel_count_change_events` and `metric_anomaly_iqr_events` emit integration-contract `events` rows.
   - `TABULAR CHECK ON nw_today (...) ON VIOLATION QUARANTINE` isolates the 17 defective rows (10 blank EANs, 2 truncated EANs, 5 ×100 price spikes) with `_failed_checks`.
   - `TABULAR DIFF SCHEMA nw_yesterday TO nw_today` exposes `stock_qty` (`removed`) and `stock_level`, `promo_flag` (`added`).
   - `TABULAR ANOMALIES ... USING ISOLATION FOREST` scores every day-over-day log price move; `TABULAR PROFILE` compares today vs. yesterday column statistics.
2. **Decide (`anofox-decide` with local `laya-multilingual`):**
   - `decide_choice` and `decide_choice_distribution` calibrate the release decision (`AUTO_LOAD`, `QUARANTINE_AND_LOAD`, `HOLD_USE_YESTERDAY`, `ESCALATE_SUPPLIER_EDI`), engineering remediation step, and dashboard `viz_focus` (`schema_drift`, `price_anomalies`, `volume_or_freshness`, `healthy`) strictly offline (`anofox_decide_allow_remote = false`).
   - `decide_plot.sql` invokes `DECIDE PLOT SQL` against today's diagnosed failing dimension (`schema_drift`), verifies `bind_ok = true` (`status = ok`, `BARCHART`), persists `data/decide_plot_sql.csv`, and renders [`charts/decide_plot.svg`](charts/decide_plot.svg).
3. **Visualize (`anofox-visualization`):**
   - Direct contract SVGs exported during `compute.sql`: [`charts/checks.svg`](charts/checks.svg) (`anofox_plot_checks`), [`charts/events.svg`](charts/events.svg) (`anofox_plot_events`), and [`charts/decision_dist.svg`](charts/decision_dist.svg) (`anofox_plot_distribution`).
   - Quality-adaptive `dashboard.sql` (`preview.svg`, `preview.html`) dynamically switches its executive verdict banner, KPI alert thresholds, Lead Diagnostic Spotlight chart, and prioritized improvement queue based on `anofox-decide`'s `release_action` and `viz_focus` for whichever delivery date the engineer selects.

---

## Files

| File | Purpose |
|---|---|
| [`data.sql`](data.sql) | Deterministic synthetic 35-night Nordwind feed generator with 7 planted incidents |
| [`compute.sql`](compute.sql) | Runs `anofox-tabular` + `anofox-decide` + `anofox-visualization`, writing `data/*.csv` and `charts/*.svg` |
| [`decide_plot.sql`](decide_plot.sql) | Runs `DECIDE PLOT SQL` on today's diagnosed `schema_drift` focus, verifying `bind_ok = true` -> `data/decide_plot_sql.csv` |
| [`dashboard.sql`](dashboard.sql) | Offline-capable `::ROLE` adaptive dashboard reading `getvariable('anofox_data')` (default `data/`) |
| `data/*.csv` | Compact precomputed results (~100 KB total) for offline dashboard viewing |
| `charts/*.svg` | Direct contract SVGs (`checks.svg`, `events.svg`, `decision_dist.svg`) + `decide_plot.svg` |
| [`preview.svg`](preview.svg) / [`preview.html`](preview.html) | Static SVG preview and interactive browser dashboard |

---

## Run & Regenerate Commands

Run from `examples/11_nordwind_supplier_feed/`:

```bash
# 1. Compute tables, anofox-decide probabilities, and direct contract SVGs (DuckDB 2.0.1)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  duckdb -unsigned -bail < compute.sql

# 2. Synthesize verified ::ROLE chart SQL via DECIDE PLOT SQL (latest anofox-decide shell)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  /path/to/anofox-decide/build/release/duckdb -unsigned -bail < decide_plot.sql

# 3. Validate and render the quality-adaptive dashboard (works offline from data/*.csv)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  dashboard --check dashboard.sql
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  dashboard --svg dashboard.sql preview.svg
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  dashboard dashboard.sql preview.html
```
