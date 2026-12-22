-- @title First 5 minutes on an unknown data drop: profile, cleanse, decide & adapt visuals
-- @group Data quality & analytics engineering
-- @tags  tabular, decide, decide-plot, profiling, cleansing, adaptive-viz
-- @description Adaptive Before/After dashboard showing anofox-tabular cleansing flip anofox-decide from defect_triage to revenue_by_category.
--
-- Offline dashboard: reads compact CSVs exported by compute.sql & decide_plot.sql from
-- coalesce(nullif(getvariable('anofox_data'), ''), 'data') so zero native ML models
-- are needed at render time.
--
-- Check & render from examples/16_unknown_drop_adaptive_viz/:
--   dashboard --check --strict dashboard.sql
--   dashboard --svg dashboard.sql preview.svg
--   dashboard dashboard.sql preview.html

SELECT 'anofox-tabular · anofox-decide · DECIDE PLOT · anofox-visualization'::BRAND;
SELECT 'First 5 minutes on an unknown data drop: auto-profile, cleanse & adapt visuals'::DASHBOARD_TITLE;
SELECT 'en-IE'::LOCALE;
SELECT '{"extends": "light", "palette": ["#2563eb", "#dc2626", "#059669", "#d97706", "#7c3aed", "#64748b"]}'::THEME;

-- ── Offline data loading ─────────────────────────────────────────────────────
CREATE OR REPLACE MACRO ex16_data() AS coalesce(nullif(getvariable('anofox_data'), ''), 'data');

CREATE OR REPLACE TABLE defects_before AS FROM read_csv(ex16_data() || '/defect_summary_before.csv');
CREATE OR REPLACE TABLE rev_after AS FROM read_csv(ex16_data() || '/revenue_by_category_after.csv');
CREATE OR REPLACE TABLE checks_ba AS FROM read_csv(ex16_data() || '/checks_before_after.csv');
CREATE OR REPLACE TABLE col_fixes AS FROM read_csv(ex16_data() || '/column_remediation.csv');
CREATE OR REPLACE TABLE stage_dec AS FROM read_csv(ex16_data() || '/stage_decisions.csv');
CREATE OR REPLACE TABLE decide_plots AS FROM read_csv(ex16_data() || '/decide_plot_sql.csv');

-- Interactive stage switcher (default shows full Before -> After contrast)
CREATE OR REPLACE MACRO sel_stage() AS coalesce(nullif(getvariable('stage_view'), ''), 'Before -> After');
CREATE OR REPLACE MACRO active_stage() AS
    CASE sel_stage() WHEN 'BEFORE (Raw Drop)' THEN 'BEFORE' ELSE 'AFTER' END;

-- ── Slim stage switcher ──────────────────────────────────────────────────────
SELECT stage_view ::BUTTONS, 'Dataset stage'::LABEL
FROM (VALUES
    (1, 'Before -> After'),
    (2, 'BEFORE (Raw Drop)'),
    (3, 'AFTER (Cleansed)')
) t(ord, stage_view)
ORDER BY ord;

-- ── Adaptive Executive Verdict Banner (switches tone & focus on stage) ───────
SELECT 12::COL;
SELECT
    CASE
        WHEN sel_stage() = 'BEFORE (Raw Drop)' THEN 'warning'
        WHEN sel_stage() = 'AFTER (Cleansed)'  THEN 'success'
        ELSE 'note'
    END ::CALLOUT,
    CASE sel_stage()
        WHEN 'BEFORE (Raw Drop)' THEN
            '**`anofox-decide` Gate: `' || b.readiness_state || '`** (confidence ' || round(100 * b.readiness_confidence)::INTEGER ||
            '%) · **Action:** `' || b.recommended_action || '` · **Adaptive `viz_focus`:** `' || b.viz_focus ||
            '` — **0 of 8 checks passed**; **' || b.defective_rows || ' of 200 rows** have defects including **' ||
            b.iban_leaks || ' unmasked IBAN leaks** and `col_g`/`col_h` collinearity (`r = 1.00`). BI KPI publishing is blocked; `DECIDE PLOT SQL` synthesizes a **defect triage bar chart** (`bind_ok = true`).'
        WHEN 'AFTER (Cleansed)' THEN
            '**`anofox-decide` Gate: `' || a.readiness_state || '`** (confidence ' || round(100 * a.readiness_confidence)::INTEGER ||
            '%) · **Action:** `' || a.recommended_action || '` · **Adaptive `viz_focus`:** `' || a.viz_focus ||
            '` — **8 of 8 checks passed** across **' || a.row_count || ' verified B2B accounts** with **0 IBAN leaks**, **' ||
            a.imputed_categories || ' categories imputed** via Granite 278M kNN, and collinear `col_h` dropped. `DECIDE PLOT SQL` automatically shifts to an **executive revenue-by-category chart** (`bind_ok = true`).'
        ELSE
            '**Quality-Adaptive Loop (`anofox-tabular` → `anofox-decide` → `DECIDE PLOT SQL`):** ' ||
            'BEFORE cleansing: **`' || b.readiness_state || '`** (`0/8` checks passed, `' || b.iban_leaks || '` IBAN leaks) → `viz_focus = ' || b.viz_focus || '`. ' ||
            'AFTER cleansing: **`' || a.readiness_state || '`** (`8/8` checks passed, `' || a.imputed_categories || '` Granite kNN categories imputed, collinear `col_h` dropped) → **`' ||
            a.recommended_action || '`** (`viz_focus = ' || a.viz_focus || '`). Both `DECIDE PLOT SQL` queries verified `bind_ok = true`.'
    END ::MARKDOWN
FROM (SELECT * FROM stage_dec WHERE stage = 'BEFORE') b,
     (SELECT * FROM stage_dec WHERE stage = 'AFTER') a;

-- ── Adaptive KPI Strip (thresholds respond to selected stage) ────────────────
SELECT ('Data Quality & Readiness Telemetry (' || sel_stage() || ')')::GROUP;

SELECT
    cur.passed_checks ::METRIC,
    b.passed_checks ::DELTA,
    'abs' ::DELTA_FORMAT,
    'vs BEFORE (0 / 8)' ::DELTA_LABEL,
    'Blocking checks passed (of 8)' ::LABEL,
    '<8:bad; good' ::THRESHOLDS,
    'Exact mirrored TABULAR CHECK suite run on raw_drop (0/8) vs clean_drop (8/8).' ::INFO
FROM (SELECT * FROM stage_dec WHERE stage = active_stage()) cur,
     (SELECT * FROM stage_dec WHERE stage = 'BEFORE') b;

SELECT
    cur.defective_rows ::METRIC,
    b.defective_rows ::DELTA_LOWER_GOOD,
    'abs' ::DELTA_FORMAT,
    'vs BEFORE (114 rows)' ::DELTA_LABEL,
    'Defective rows remaining' ::LABEL,
    '>=1:bad; good' ::THRESHOLDS,
    'Rows failing email, phone, category, IBAN, or revenue bounds rules in TABULAR CHECK ... ON VIOLATION TAG.' ::INFO
FROM (SELECT * FROM stage_dec WHERE stage = active_stage()) cur,
     (SELECT * FROM stage_dec WHERE stage = 'BEFORE') b;

SELECT
    cur.iban_leaks ::METRIC,
    b.iban_leaks ::DELTA_LOWER_GOOD,
    'abs' ::DELTA_FORMAT,
    'vs BEFORE (18 leaks)' ::DELTA_LABEL,
    'Unmasked IBAN leaks in notes' ::LABEL,
    '>=1:bad; good' ::THRESHOLDS,
    'Eliminated via scoped TABULAR MASK ON gated_drop (col_d (IBAN, EMAIL, PHONE) USING redact).' ::INFO
FROM (SELECT * FROM stage_dec WHERE stage = active_stage()) cur,
     (SELECT * FROM stage_dec WHERE stage = 'BEFORE') b;

SELECT
    a.imputed_categories ::METRIC,
    'Categories imputed (Granite kNN · sim 0.81)' ::LABEL,
    'Missing/UNKNOWN col_f values imputed from col_e descriptions using text_embed() + array_cosine_similarity.' ::INFO
FROM (SELECT * FROM stage_dec WHERE stage = 'AFTER') a;

SELECT
    round((SELECT sum(total_revenue_eur) FROM rev_after)) ::MONEY,
    'EUR' ::CURRENCY_CODE,
    'Verified annual revenue (129 clean accounts)' ::LABEL,
    'Total verified B2B annual contract revenue after dropping 40x import outliers and negative rows.' ::INFO;

SELECT 1::ENDGROUP;

-- ── Spotlight Row (2-up): DECIDE PLOT SQL BEFORE vs AFTER Adaptation ─────────
SELECT 6::COL;
SELECT 330::HEIGHT;
SELECT
    defect_type ::XAXIS,
    affected_rows ::BARCHART,
    1 ::FLIP,
    '' ::DATALABELS,
    CASE
        WHEN defect_type = 'Unmasked IBAN Leak' THEN 'Critical PII leak'
        WHEN affected_rows >= 25 THEN 'High-volume defect'
        ELSE 'Quality defect'
    END ::CATEGORY,
    'Critical PII leak:#dc2626; High-volume defect:#ea580c; Quality defect:#d97706' ::COLORS,
    'BEFORE (DECIDE PLOT · defect_triage): 6 defect classes' ::TITLE,
    'Synthesized by DECIDE PLOT SQL (bind_ok = true) when anofox-decide classifies raw_drop as UNHEALTHY_RAW_DROP.' ::INFO
FROM defects_before
ORDER BY affected_rows DESC;

SELECT 6::COL;
SELECT 330::HEIGHT;
SELECT
    product_category ::XAXIS,
    round(total_revenue_eur) ::BARCHART,
    1 ::FLIP,
    'EUR' ::CURRENCY_CODE,
    'K' ::MONEY_SCALE,
    '' ::DATALABELS,
    CASE
        WHEN total_revenue_eur >= 600000 THEN 'Top revenue segment'
        ELSE 'Verified segment'
    END ::CATEGORY,
    'Top revenue segment:#059669; Verified segment:#2563eb' ::COLORS,
    'AFTER (DECIDE PLOT · revenue_by_category): €3.34M verified' ::TITLE,
    'Synthesized by DECIDE PLOT SQL (bind_ok = true) once clean_drop flips to READY_FOR_ANALYTICS.' ::INFO
FROM rev_after
ORDER BY total_revenue_eur DESC;

-- ── Diagnostic Row (2-up): Quality Gate Heatmap + Embedding Imputation Quality
SELECT 6::COL;
SELECT 310::HEIGHT;
SELECT
    identifier ::XAXIS,
    check_name ::YAXIS,
    CASE status WHEN 'pass' THEN 1 ELSE 0 END ::HEATMAP,
    '<=0:bad; good' ::THRESHOLDS,
    status ::LABEL,
    'All 8 TABULAR CHECK rules flip fail → pass' ::TITLE,
    'Mirrored 8-check contract suite before and after automated cleansing, PII masking, and kNN imputation.' ::INFO
FROM checks_ba
ORDER BY check_name, CASE identifier WHEN 'BEFORE' THEN 1 ELSE 2 END;

SELECT 6::COL;
SELECT 310::HEIGHT;
SELECT
    product_category ::XAXIS,
    round(100 * mean_impute_sim, 1) ::BARCHART,
    1 ::FLIP,
    'percent' ::YFORMAT,
    '' ::DATALABELS,
    'Granite 278M cosine similarity' ::CATEGORY,
    'Granite 278M cosine similarity:#2563eb' ::COLORS,
    'Granite 278M kNN imputation: 76–92% cosine similarity' ::TITLE,
    'Mean top-1 array_cosine_similarity for the 29 missing/UNKNOWN rows imputed from bilingual col_e product descriptions.' ::INFO
FROM rev_after
ORDER BY mean_impute_sim DESC;

-- ── Schema Discovery & Per-Column anofox-decide Remediation Table ────────────
SELECT 12::COL;
SELECT 'none'::TOTALS;
SELECT 'Max |r| >= 0.95, Null % >= 10'::FLAG;
SELECT
    raw_column AS "Raw Col" ::TABLE,
    target_column AS "Clean Schema",
    column_type AS "Type",
    semantic_type AS "Discovered Semantic Type",
    discovery_method AS "Discovery" ::BADGE,
    null_pct AS "Null %",
    pii_findings AS "PII Scan",
    max_abs_r AS "Max |r|",
    recommended_action AS "Decide Remediation" ::BADGE,
    'Cryptic schema auto-discovery (col_a..col_i) & per-column anofox-decide remediation plan' ::TITLE,
    'Combines TABULAR PROFILE, TABULAR PROFILE SEMANTIC TYPES (with laya-multilingual), TABULAR SCAN PII, TABULAR PROFILE CORRELATIONS, and decide_choice().' ::INFO
FROM col_fixes
ORDER BY
    CASE recommended_action
        WHEN 'MASK_PII'               THEN 1
        WHEN 'DROP_COLLINEAR_FEATURE' THEN 2
        WHEN 'IMPUTE_WITH_EMBEDDINGS' THEN 3
        WHEN 'FILTER_AND_VALIDATE'    THEN 4
        ELSE 5
    END,
    raw_column;
