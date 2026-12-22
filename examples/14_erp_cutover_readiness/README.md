# Example 14 — ERP Cutover Readiness (`anofox-tabular` + `anofox-decide` + `anofox-visualization`)

![Dashboard Preview](preview.svg)

Open the interactive offline report: [`preview.html`](preview.html)

---

## Business Question & Persona

- **Persona:** ERP Migration & Release Manager (*AlpenWerk Industrial AG*, DACH/EU B2B manufacturing)
- **Question:** *"Can we switch over to the new S/4HANA ERP & CRM this weekend — and which defects block go-live?"*

A synthetic, deterministic cutover rehearsal comparing **Legacy SAP R/3** (`erp_customers_legacy`, 180 rows; `erp_orders_legacy`, 450 rows across DE/AT/CH/NL/FR) against the **Target S/4HANA + CRM** staging extract (`erp_customers_target`, 174 rows; `erp_orders_target`, 450 rows).

---

## Planted Cutover Traps

| # | Trap | Caught By | Blast Radius |
|---|------|-----------|--------------|
| 1 | **Breaking customer schema drift** (`account_manager` dropped, `credit_limit_eur` → `credit_cap_eur`, `payment_terms_days` retyped `INTEGER` → `VARCHAR`) | `TABULAR DIFF SCHEMA`, `TABULAR CHECK ... schema HAS (...)` | 5 schema differences (2 missing legacy columns) |
| 2 | **Silent 1% EUR rounding drift** in batch `MIG-02` (DE/AT net/gross conversion bug shaving 1.0% off `net_amount`, alongside 28 harmless `1e-6` IEEE-754 float-dust rows) | `TABULAR DIFF TABLE ... WITH (float_tolerance := 0.001)` & `USING HASH WITH (float_precision := 2)` | 97 orders, €1,668 silent under-billing (28 float-dust rows cleanly filtered out) |
| 3 | **Orphan customer foreign keys** (6 dropped legacy customers `CUST-1041`..`CUST-1046`) | `TABULAR CHECK ... match_rate(customer_id) IN erp_customers_target(customer_id) >= 1.0` | 29 orders (€49,864 exposure), 93.6% match rate |
| 4 | **Currency mix-up** (Swiss `CHF` orders relabeled `EUR` without FX conversion + 3 invalid `'EURO'` strings) | Exact `DECIMAL(18,3)` `money()` / `is_valid_currency()` reconciliation + `values(currency)` check | 17 orders (€30,704 exposure), EUR/CHF ledgers out of balance |
| 5 | **Multivariate quantity × price spikes** (ETL unit-of-measure / ×45 decimal shift on `fasteners` & `valves`) | `TABULAR ANOMALIES ... USING OUTLIER TREE BY order_id` | 8 flagged orders (€280,935 exposure) with human-readable group z-score explanations |

---

## The Adaptive Loop: `tabular` → `decide` → `visualization`

1. **Diagnose (`anofox-tabular`, DuckDB 2.0 PEG dialect):** `compute.sql` runs `TABULAR DIFF SCHEMA`, `TABULAR DIFF TABLE` (`diff_joindiff` with `float_tolerance := 0.001` vs. `USING HASH` with `float_precision := 2`), `TABULAR CHECK`, exact `money()` currency reconciliation, `TABULAR PROFILE CORRELATIONS`, and `TABULAR ANOMALIES ... USING OUTLIER TREE BY order_id`.
2. **Decide & Synthesize (`anofox-decide`, local `laya-multilingual`):**
   - Scores calibrated release verdict probabilities (`GO`, `GO_WITH_HOTFIX`, `NO_GO_BLOCKING_DRIFT`) via `decide_choice_distribution` → **96.5% `NO_GO_BLOCKING_DRIFT`** on Friday's candidate.
   - Ranks the 6 remediation tickets by blast radius and `decide_score` severity, setting `viz_focus = 'financial_drift_and_outliers'`.
   - `decide_plot.sql` runs `DECIDE PLOT SQL` (`local_only = true`) against `erp_defect_totals`, verifying `bind_ok = true` (`status = ok`, `confidence = 0.7889`, `chart_type = BARCHART`) and saving `data/decide_plot_sql.csv` + `charts/decide_plot.svg`.
3. **Adapt & Communicate (`anofox-visualization`):**
   - Direct contract SVGs written natively in SQL: [`charts/checks.svg`](charts/checks.svg) (`anofox_plot_checks`) and [`charts/correlations.svg`](charts/correlations.svg) (`anofox_plot_matrix`), plus the AI-synthesized [`charts/decide_plot.svg`](charts/decide_plot.svg).
   - Quality-adaptive `::ROLE` dashboard (`dashboard.sql` → `preview.svg`, `preview.html`) reads offline CSVs via `coalesce(nullif(getvariable('anofox_data'), ''), 'data') || '/<file>.csv'`, dynamically adjusting its verdict callout severity, KPI alert thresholds, lead spotlight panel, and checklist sort order from `cutover_verdict` and `viz_focus`.

---

## Direct Contract & Synthesized Charts

| Artifact | Producer | Purpose |
|----------|----------|---------|
| [`charts/checks.svg`](charts/checks.svg) | `anofox_plot_checks` | Acceptance-band view of all 9 ERP cutover gate checks |
| [`charts/correlations.svg`](charts/correlations.svg) | `anofox_plot_matrix(..., cluster := true)` | Clustered Pearson correlation matrix of target order numerics |
| [`charts/decide_plot.svg`](charts/decide_plot.svg) | `DECIDE PLOT SQL` → `dashboard --svg` | Verified (`bind_ok = true`) synthesized EUR exposure bar chart |

---

## Files in This Example

- [`data.sql`](data.sql) — Deterministic Legacy vs. Target ERP customer & order tables
- [`compute.sql`](compute.sql) — End-to-end `anofox-tabular` + `anofox-decide` + `anofox-visualization` pipeline exporting `data/*.csv` and `charts/checks.svg`, `charts/correlations.svg`
- [`decide_plot.sql`](decide_plot.sql) — `DECIDE PLOT SQL` synthesis & `bind_ok = true` verification exporting `data/decide_plot_sql.csv`
- [`dashboard.sql`](dashboard.sql) — Offline quality-adaptive `::ROLE` Go/No-Go dashboard
- [`data/`](data/) — Compact committed CSV outputs (60 KB total)
- [`charts/`](charts/) — Direct contract & synthesized SVGs
- [`preview.svg`](preview.svg), [`preview.html`](preview.html) — Static SVG preview and standalone interactive HTML dashboard

---

## Run & Regenerate

Run from `examples/14_erp_cutover_readiness/`:

```bash
mkdir -p data charts

# 1. Run tabular + decide + contract SVG generation (DuckDB 2.0.1)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  duckdb -unsigned -bail -c ".read compute.sql"

# 2. Synthesize and verify DECIDE PLOT SQL (latest anofox-decide shell)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  /path/to/anofox-decide/build/release/duckdb -unsigned -bail -c ".read decide_plot.sql"

# 3. Validate and render the offline adaptive dashboard (zero model runtime needed)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 dashboard --check dashboard.sql
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 dashboard --svg dashboard.sql preview.svg
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 dashboard dashboard.sql preview.html
```

To point the dashboard at an alternate CSV directory without editing SQL, pass `--data <dir>` (which populates `getvariable('anofox_data')`).
