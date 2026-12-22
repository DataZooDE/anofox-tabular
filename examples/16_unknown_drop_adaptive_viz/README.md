# Unknown Data Drop: Auto-Profile, Cleanse & Quality-Adaptive Visual Synthesis

> **Business question:** *"First 5 minutes on an unknown data drop: auto-profile, cleanse, decide fixes & synthesize quality-adaptive visuals."*

- **Persona:** Analytics Engineer receiving an undocumented B2B product & leads drop (`col_a`..`col_i`, 200 rows) from a newly acquired subsidiary ahead of a quarterly revenue review.
- **Interactive Dashboard:** [Open `preview.html`](preview.html) (offline — includes interactive `Before -> After` / `BEFORE (Raw Drop)` / `AFTER (Cleansed)` stage switcher reading committed `data/*.csv`).

![Dashboard Preview](preview.svg)

---

## The Quality-Adaptive Loop (`anofox-tabular` → `anofox-decide` + `DECIDE PLOT SQL` → `anofox-visualization`)

1. **BEFORE Profiling & Triage (`anofox-tabular`, DuckDB 2.0 PEG `'tabular'` dialect)** — `compute.sql` auto-profiles cryptic columns `col_a`..`col_i` (`TABULAR PROFILE`, `TABULAR PROFILE SUMMARY`, `TABULAR PROFILE CORRELATIONS`, `TABULAR PROFILE SEMANTIC TYPES` backed by local `laya-multilingual`), scans structured PII (`TABULAR SCAN PII`), and evaluates an 8-rule dataset check suite (`TABULAR CHECK` → `0/8 pass`) plus row-level tagging (`ON VIOLATION TAG`) to quantify 6 defect classes across 114 broken rows.
2. **Automated Cleansing (`anofox-tabular` + local Granite 278M)** — deduplicates `col_a`, drops corrupt email/phone/outlier rows (`TABULAR CHECK ... ON VIOLATION DROP`), redacts 18 live EU IBAN leaks and partial-masks contact emails (`TABULAR MASK`), imputes 29 missing/`UNKNOWN` product categories from bilingual `col_e` descriptions via `text_embed(..., 'granite-embedding-278m-multilingual')` + DuckDB `array_cosine_similarity` kNN (mean cosine similarity `0.76–0.92`), drops collinear `col_h` (`r = 1.00`), and re-runs the mirrored 8-rule `TABULAR CHECK` suite (`8/8 pass`).
3. **Quality-Adaptive Decisions & Dual `DECIDE PLOT SQL` (`anofox-decide`, `laya-multilingual`)** —
   - Per-column `decide_choice()` assigns tailored remediation actions across all 9 columns (`MASK_PII`, `DROP_COLLINEAR_FEATURE`, `IMPUTE_WITH_EMBEDDINGS`, `FILTER_AND_VALIDATE`, `KEEP_AS_FEATURE`).
   - Stage-level `decide_answers()` flips the dataset gate from **`UNHEALTHY_RAW_DROP` → `QUARANTINE_AND_CLEANSE` (`viz_focus = defect_triage`, conf 99.9%)** to **`READY_FOR_ANALYTICS` → `PUBLISH_EXECUTIVE_KPI` (`viz_focus = revenue_by_category`, conf 99.8%)**.
   - [`decide_plot.sql`](decide_plot.sql) runs `DECIDE PLOT SQL` **twice** (`local_only = true`, both verified `bind_ok = true` in `data/decide_plot_sql.csv`), visibly adapting the synthesized `::ROLE` chart SQL from a data-quality defect triage bar chart (BEFORE) to a clean executive revenue-by-category KPI bar chart (AFTER)!
4. **Visualize (`anofox-visualization`)** — renders direct contract SVGs (`charts/checks.svg` via `anofox_plot_checks`, `charts/correlations.svg` via `anofox_plot_matrix`), standalone `DECIDE PLOT SQL` renders (`charts/decide_plot_before.svg`, `charts/decide_plot_after.svg`), and the offline Before/After adaptive dashboard (`dashboard.sql` → `preview.svg` / `preview.html`).

---

## Proof: `DECIDE PLOT SQL` Adapts from Defect Triage (BEFORE) to Revenue KPIs (AFTER)

Both synthesized queries below were generated live by `DECIDE PLOT SQL` (`laya-multilingual`, `local_only = true`), verified `bind_ok = true` (stored in [`data/decide_plot_sql.csv`](data/decide_plot_sql.csv)), and rendered directly via `dashboard --svg`:

### 1. BEFORE Cleansing (`UNHEALTHY_RAW_DROP` · `viz_focus = defect_triage` · `bind_ok = true`)

```sql
SELECT "defect_type"::XAXIS, "affected_rows"::BARCHART,
       'Compare affected rows by defect type as a bar chart to triage raw drop data quality failures'::TITLE
FROM (SELECT * FROM "defect_summary_before")
```

![DECIDE PLOT Before](charts/decide_plot_before.svg)

### 2. AFTER Cleansing (`READY_FOR_ANALYTICS` · `viz_focus = revenue_by_category` · `bind_ok = true`)

```sql
SELECT "product_category"::XAXIS, "total_revenue_eur"::BARCHART,
       'Compare total revenue in EUR by product category as a bar chart for executive review'::TITLE
FROM (SELECT * FROM "revenue_by_category_after")
```

![DECIDE PLOT After](charts/decide_plot_after.svg)

---

## Planted Enterprise Traps (`data.sql`)

| Planted Trap | Column | Raw Impact | Automated Fix (`anofox-tabular` + `anofox-decide`) |
|---|---|---|---|
| **Cryptic undocumented schema** | `col_a`..`col_i` | Zero column descriptions | `TABULAR PROFILE SEMANTIC TYPES` (validators + `laya-multilingual`) identifies emails, phones, deal notes, and product text. |
| **Unmasked EU IBAN & contact leaks** | `col_d` | 18 live mod-97 IBANs + 18 emails + 11 phones | `TABULAR SCAN PII` + `decide_choice` (`MASK_PII`) → scoped `TABULAR MASK (col_d (IBAN, EMAIL, PHONE) USING redact)`. |
| **Missing / `'UNKNOWN'` product categories** | `col_f` | 36 rows (18%) missing | `decide_choice` (`IMPUTE_WITH_EMBEDDINGS`) → Granite 278M `text_embed` + `array_cosine_similarity` kNN recovers 29 valid rows at `0.76–0.92` cosine similarity. |
| **Malformed / null emails & phones** | `col_b`, `col_c` | 26 bad emails, 20 bad phones | `TABULAR CHECK ... ON VIOLATION DROP` + `TABULAR PARSE PHONE ... FORMAT E164` + partial email masking. |
| **Extreme 40× revenue outliers & negatives** | `col_g` | 22 null/negative/outlier rows | `TABULAR CHECK` (`revenue_in_bounds`) drops corrupt values before executive revenue aggregation (€3.34M verified). |
| **Collinear derived feature (`r = 1.00`)** | `col_h` vs `col_g` | Redundant monthly run-rate | `TABULAR PROFILE CORRELATIONS` + `decide_choice` (`DROP_COLLINEAR_FEATURE`) removes `col_h` from `clean_drop`. |
| **Duplicate account IDs** | `col_a` | 4 duplicate rows | `unique(col_a)` catches duplicates in BEFORE; deduplicated cleanly in `clean_drop`. |

---

## Direct Integration-Contract Charts

| Chart | Producer → Plot Macro | Preview |
|---|---|---|
| [`charts/checks.svg`](charts/checks.svg) | Mirrored `TABULAR CHECK` suites (`BEFORE` vs `AFTER`) → `anofox_plot_checks` | ![Before vs After Checks](charts/checks.svg) |
| [`charts/correlations.svg`](charts/correlations.svg) | `TABULAR PROFILE CORRELATIONS` → `anofox_plot_matrix` (`cluster := true`) | ![Correlations Matrix](charts/correlations.svg) |

---

## Files in This Example

| File | Role |
|---|---|
| [`data.sql`](data.sql) | Deterministic synthetic 200-row unknown B2B drop (`col_a`..`col_i`) + 6-category anchor catalogue |
| [`compute.sql`](compute.sql) | Full Before/After profiling, PII scan/mask, Granite kNN imputation, checks, `anofox-decide` routing, CSVs & contract SVGs |
| [`decide_plot.sql`](decide_plot.sql) | Runs `DECIDE PLOT SQL` on BOTH Before (`defect_summary_before`) and After (`revenue_by_category_after`), verifies `bind_ok = true`, exports `data/decide_plot_sql.csv` |
| [`dashboard.sql`](dashboard.sql) | Offline quality-adaptive `anofox-visualization` `::ROLE` dashboard with stage switcher (`Before -> After`, `BEFORE`, `AFTER`) |
| `data/*.csv` | Compact exported tables (`defect_summary_before`, `revenue_by_category_after`, `checks_before_after`, `column_remediation`, `stage_decisions`, `imputation_audit`, `correlations_before`, `decide_plot_sql`) |
| `charts/*.svg` | Contract & `DECIDE PLOT` SVGs (`checks.svg`, `correlations.svg`, `decide_plot_before.svg`, `decide_plot_after.svg`) |
| [`preview.svg`](preview.svg) / [`preview.html`](preview.html) | Rendered static SVG preview and self-contained interactive HTML dashboard |

---

## Run & Regenerate

```bash
cd examples/16_unknown_drop_adaptive_viz

# 1. Run Before/After profiling, cleansing, Granite kNN imputation, decide routing, CSVs & contract SVGs
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 duckdb -unsigned -bail -c ".read compute.sql"

# 2. Synthesize BEFORE and AFTER ::ROLE chart SQL via DECIDE PLOT SQL (requires DECIDE PLOT-enabled shell)
DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
  /path/to/anofox-decide/duckdb -unsigned -bail -c ".read decide_plot.sql"

# 3. Validate and render the offline adaptive dashboard
dashboard --check --strict dashboard.sql
dashboard --svg dashboard.sql preview.svg
dashboard dashboard.sql preview.html
```
