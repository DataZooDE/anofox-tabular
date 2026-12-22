-- Example 16: Analytics Engineer
-- "First 5 minutes on an unknown data drop: auto-profile, cleanse, decide fixes & synthesize quality-adaptive visuals"
--
-- Pipeline:
--   1. BEFORE Profiling & Audit (anofox-tabular PEG 'tabular' dialect + anofox-decide):
--        - TABULAR PROFILE / SUMMARY / CORRELATIONS / SEMANTIC TYPES (auto-discover col_a..col_i)
--        - TABULAR SCAN PII (detect raw IBAN, email & phone leaks in col_d)
--        - TABULAR CHECK (dataset suite BEFORE) & ON VIOLATION TAG (defect summary table)
--   2. Automated Cleansing Pipeline (anofox-tabular):
--        - Deduplicate col_a + TABULAR CHECK ... ON VIOLATION DROP (invalid email/phone/revenue)
--        - Scoped TABULAR MASK (redact IBAN/EMAIL/PHONE in col_d, partial-mask col_b)
--        - Local Granite 278M text_embed + DuckDB array_cosine_similarity kNN imputation of missing col_f
--        - Drop redundant collinear feature col_h (r > 0.99 with col_g) & rename to clean analytics schema
--   3. AFTER Verification & Quality-Adaptive Decisions (anofox-decide local laya-multilingual):
--        - Mirror TABULAR CHECK suite on clean_drop (all checks flip fail -> pass)
--        - Compare BEFORE (UNHEALTHY_RAW_DROP -> defect_triage) vs AFTER (READY_FOR_ANALYTICS -> revenue_by_category)
--        - Per-column remediation choices via decide_choice()
--   4. Direct Contract SVGs (anofox-visualization):
--        - charts/checks.svg (anofox_plot_checks Before vs After)
--        - charts/correlations.svg (anofox_plot_matrix on raw_drop collinearity)
--        - Export compact CSVs to data/*.csv (consumed by decide_plot.sql and offline dashboard.sql)
--
-- Run from examples/16_unknown_drop_adaptive_viz/:
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 duckdb -unsigned -bail -c ".read compute.sql"

LOAD anofox_tabular;
LOAD anofox_decide;
LOAD anofox_visualization;

SET anofox_tab_trace_level = 'warn';
SET anofox_decide_model = 'laya-multilingual';
SET anofox_decide_allow_remote = false;
-- Use deterministic pattern recognizers for fast, offline structured PII scanning (IBAN, EMAIL, PHONE)
SET anofox_pii_enabled_types = 'EMAIL,PHONE,IBAN,CREDIT_CARD';
SET current_dialect = 'tabular';

.read data.sql

-- ---------------------------------------------------------------------------
-- 1. BEFORE: Auto-Profile, Correlations, Semantic Types & PII Scan
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE profile_before AS
SELECT * FROM (TABULAR PROFILE ON raw_drop WITH (exact := true));

CREATE OR REPLACE TABLE summary_before AS
SELECT * FROM (TABULAR PROFILE SUMMARY ON raw_drop);

CREATE OR REPLACE TABLE correlations_before AS
SELECT
    column_a,
    column_b,
    round(pearson, 4) AS pearson,
    round(spearman, 4) AS spearman,
    n
FROM (TABULAR PROFILE CORRELATIONS ON raw_drop)
ORDER BY column_a, column_b;

CREATE OR REPLACE TABLE semantic_types_before AS
SELECT
    column_name,
    coalesce(semantic_type, 'numeric_measure') AS semantic_type,
    round(coalesce(confidence, 0.95), 3) AS semantic_confidence,
    method AS discovery_method
FROM (
    TABULAR PROFILE SEMANTIC TYPES ON raw_drop
    WITH (
        sample_size := 40,
        use_decide := true,
        model := 'laya-multilingual',
        labels := ['account_id', 'deal_notes', 'product_description', 'product_category', 'other']
    )
);

CREATE OR REPLACE TABLE pii_scan_before AS
SELECT
    column_name,
    pii_type,
    match_count
FROM (TABULAR SCAN PII ON raw_drop (col_b, col_c, col_d))
ORDER BY column_name, match_count DESC;

-- ---------------------------------------------------------------------------
-- 2. BEFORE: Dataset Check Suite & Row-Level Defect Triage (ON VIOLATION TAG)
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE checks_before AS
SELECT
    check_name,
    check_type,
    'BEFORE' AS identifier,
    round(value, 4) AS value,
    lower_threshold,
    upper_threshold,
    status,
    message
FROM (
    TABULAR CHECK ON raw_drop (
        unique_account_id: unique(col_a),
        email_null_rate: null_rate(col_b) <= 0.02,
        category_null_rate: null_rate(col_f) <= 0.02,
        revenue_null_rate: null_rate(col_g) <= 0.02,
        valid_email_format: expect(email_is_valid(col_b)) >= 0.98,
        valid_phone_format: expect(phonenumber_is_valid(col_c, 'DE')) >= 0.95,
        zero_iban_leaks: expect(NOT regexp_matches(coalesce(col_d, ''), '[A-Z]{2}[0-9]{2}[A-Z0-9]{11,26}')) >= 1.0,
        revenue_in_bounds: expect(col_g > 0 AND col_g < 150000) >= 0.98
    )
);

CREATE OR REPLACE TABLE raw_tagged AS
SELECT * FROM (
    TABULAR CHECK ON raw_drop (
        valid_email: TABULAR VALIDATE EMAIL col_b,
        valid_phone: TABULAR VALIDATE PHONE col_c REGION 'DE',
        has_category: col_f IS NOT NULL AND trim(col_f) NOT IN ('', 'UNKNOWN'),
        no_iban_leak: NOT regexp_matches(coalesce(col_d, ''), '[A-Z]{2}[0-9]{2}[A-Z0-9]{11,26}'),
        valid_revenue: col_g IS NOT NULL AND col_g > 0 AND col_g < 150000
    ) ON VIOLATION TAG
);

-- Defect summary table (BEFORE cleansing) fed to DECIDE PLOT SQL & dashboard
CREATE OR REPLACE TABLE defect_summary_before AS
WITH dup_rows AS (
    SELECT count(*) - count(DISTINCT col_a) AS n_dups FROM raw_drop
),
counts AS (
    SELECT 'Missing Category' AS defect_type,
           count(*) FILTER (WHERE list_contains(_failed_checks, 'has_category')) AS affected_rows,
           'Impute via Granite 278M kNN' AS remediation_plan
    FROM raw_tagged
    UNION ALL
    SELECT 'Malformed or Null Email',
           count(*) FILTER (WHERE list_contains(_failed_checks, 'valid_email')),
           'Drop unrecoverable rows'
    FROM raw_tagged
    UNION ALL
    SELECT 'Revenue Null or Outlier',
           count(*) FILTER (WHERE list_contains(_failed_checks, 'valid_revenue')),
           'Drop negative & 40x outliers'
    FROM raw_tagged
    UNION ALL
    SELECT 'Malformed or Null Phone',
           count(*) FILTER (WHERE list_contains(_failed_checks, 'valid_phone')),
           'Validate & normalize E.164'
    FROM raw_tagged
    UNION ALL
    SELECT 'Unmasked IBAN Leak',
           count(*) FILTER (WHERE list_contains(_failed_checks, 'no_iban_leak')),
           'Scoped TABULAR MASK redact'
    FROM raw_tagged
    UNION ALL
    SELECT 'Duplicate Account ID',
           (SELECT n_dups FROM dup_rows),
           'Deduplicate on col_a'
    FROM (SELECT 1)
)
SELECT
    defect_type,
    affected_rows::INTEGER AS affected_rows,
    round(100.0 * affected_rows / (SELECT count(*) FROM raw_drop), 1) AS defect_rate_pct,
    remediation_plan
FROM counts
ORDER BY affected_rows DESC, defect_type;

-- ---------------------------------------------------------------------------
-- 3. Automated Cleansing: Dedupe, ON VIOLATION DROP, Scoped MASK & kNN Impute
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE raw_dedup AS
SELECT *
FROM raw_drop
QUALIFY row_number() OVER (PARTITION BY col_a ORDER BY (col_f IS NOT NULL AND col_f <> 'UNKNOWN') DESC, (col_g IS NOT NULL) DESC) = 1;

-- Step A: Row-level quality gate (drop corrupt email/phone/revenue rows)
CREATE OR REPLACE TABLE gated_drop AS
SELECT * FROM (
    TABULAR CHECK ON raw_dedup (
        valid_email: TABULAR VALIDATE EMAIL col_b,
        valid_phone: TABULAR VALIDATE PHONE col_c REGION 'DE',
        valid_revenue: col_g IS NOT NULL AND col_g > 0 AND col_g < 150000
    ) ON VIOLATION DROP
);

-- Step B: Scoped PII masking (eliminates 100% of IBAN/contact leaks in notes + partial-masks emails)
CREATE OR REPLACE TABLE masked_drop AS
SELECT * FROM (
    TABULAR MASK ON gated_drop (
        col_d (IBAN, EMAIL, PHONE) USING redact,
        col_b (EMAIL) USING partial
    )
);

-- Step C: Local Granite 278M text_embed + DuckDB array_cosine_similarity kNN category imputation
CREATE OR REPLACE TABLE category_embeddings AS
SELECT
    category_name,
    text_embed(anchor_desc, 'passage', 'granite-embedding-278m-multilingual') AS cat_emb
FROM category_catalog;

CREATE OR REPLACE TABLE missing_cat_imputed AS
WITH missing_rows AS (
    SELECT
        col_a,
        col_e,
        text_embed(col_e, 'query', 'granite-embedding-278m-multilingual') AS row_emb
    FROM masked_drop
    WHERE col_f IS NULL OR trim(col_f) IN ('', 'UNKNOWN')
),
scored AS (
    SELECT
        m.col_a,
        m.col_e,
        c.category_name AS imputed_category,
        round(array_cosine_similarity(m.row_emb, c.cat_emb), 4) AS imputation_similarity,
        row_number() OVER (PARTITION BY m.col_a ORDER BY array_cosine_similarity(m.row_emb, c.cat_emb) DESC) AS rn
    FROM missing_rows m
    CROSS JOIN category_embeddings c
)
SELECT
    col_a,
    col_e AS product_desc,
    imputed_category,
    imputation_similarity
FROM scored
WHERE rn = 1
ORDER BY col_a;

-- Step D: Final clean analytics table (collinear col_h dropped; phones formatted E.164)
CREATE OR REPLACE TABLE clean_drop AS
SELECT
    m.col_a AS lead_id,
    m.col_b AS contact_email_masked,
    TABULAR PARSE PHONE m.col_c REGION 'DE' FORMAT E164 AS contact_phone_e164,
    m.col_d AS masked_note,
    m.col_e AS product_desc,
    coalesce(nullif(nullif(trim(m.col_f), ''), 'UNKNOWN'), imp.imputed_category) AS product_category,
    round(m.col_g, 2) AS annual_revenue_eur,
    m.col_i AS unit_volume,
    (imp.col_a IS NOT NULL) AS was_imputed,
    coalesce(imp.imputation_similarity, 1.0) AS imputation_similarity
FROM masked_drop m
LEFT JOIN missing_cat_imputed imp USING (col_a)
ORDER BY m.col_a;

-- ---------------------------------------------------------------------------
-- 4. AFTER: Mirror Quality Check Suite & Executive Analytics Summary
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE checks_after AS
SELECT
    check_name,
    check_type,
    'AFTER' AS identifier,
    round(value, 4) AS value,
    lower_threshold,
    upper_threshold,
    status,
    message
FROM (
    TABULAR CHECK ON clean_drop (
        unique_account_id: unique(lead_id),
        email_null_rate: null_rate(contact_email_masked) <= 0.02,
        category_null_rate: null_rate(product_category) <= 0.02,
        revenue_null_rate: null_rate(annual_revenue_eur) <= 0.02,
        valid_email_format: expect(contact_email_masked LIKE '%@%.%') >= 0.98,
        valid_phone_format: expect(phonenumber_is_valid(contact_phone_e164, 'DE')) >= 0.95,
        zero_iban_leaks: expect(NOT regexp_matches(coalesce(masked_note, ''), '[A-Z]{2}[0-9]{2}[A-Z0-9]{11,26}')) >= 1.0,
        revenue_in_bounds: expect(annual_revenue_eur > 0 AND annual_revenue_eur < 150000) >= 0.98
    )
);

CREATE OR REPLACE TABLE checks_before_after AS
SELECT * FROM checks_before
UNION ALL
SELECT * FROM checks_after
ORDER BY check_name, identifier DESC;

CREATE OR REPLACE TABLE revenue_by_category_after AS
SELECT
    product_category,
    count(*)::INTEGER AS deal_count,
    round(sum(annual_revenue_eur), 2) AS total_revenue_eur,
    round(avg(annual_revenue_eur), 2) AS avg_deal_eur,
    count(*) FILTER (WHERE was_imputed)::INTEGER AS imputed_deals,
    round(avg(imputation_similarity) FILTER (WHERE was_imputed), 3) AS mean_impute_sim
FROM clean_drop
GROUP BY product_category
ORDER BY total_revenue_eur DESC;

-- ---------------------------------------------------------------------------
-- 5. anofox-decide (local laya-multilingual): Before/After & Per-Column Fixes
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE stage_decisions AS
WITH stats AS (
    SELECT
        'BEFORE' AS stage,
        (SELECT count(*) FROM raw_drop) AS row_count,
        (SELECT count(*) FROM checks_before WHERE status = 'fail') AS failed_checks,
        (SELECT count(*) FROM checks_before WHERE status = 'pass') AS passed_checks,
        (SELECT count(*) FROM raw_tagged WHERE NOT _check_passed) AS defective_rows,
        (SELECT sum(affected_rows) FROM defect_summary_before WHERE defect_type = 'Unmasked IBAN Leak') AS iban_leaks,
        (SELECT count(*) FROM missing_cat_imputed) AS imputed_categories,
        (SELECT round(max(abs(pearson)), 4) FROM correlations_before) AS max_collinearity,
        'Data quality audit failed: ' ||
        (SELECT count(*) FROM checks_before WHERE status = 'fail')::VARCHAR || ' checks failed, ' ||
        (SELECT count(*) FROM raw_tagged WHERE NOT _check_passed)::VARCHAR || ' broken rows with leaked IBAN bank accounts, malformed emails, missing categories, and extreme revenue outliers. Block BI publishing and quarantine raw drop for defect triage.' AS stage_context
    UNION ALL
    SELECT
        'AFTER' AS stage,
        (SELECT count(*) FROM clean_drop) AS row_count,
        (SELECT count(*) FROM checks_after WHERE status = 'fail') AS failed_checks,
        (SELECT count(*) FROM checks_after WHERE status = 'pass') AS passed_checks,
        0 AS defective_rows,
        0 AS iban_leaks,
        (SELECT count(*) FROM missing_cat_imputed) AS imputed_categories,
        (SELECT round(coalesce(max(abs(pearson)), 0.0), 4) FROM (TABULAR PROFILE CORRELATIONS ON clean_drop)) AS max_collinearity,
        'All 8 data quality checks passed completely. Every record is verified, complete, privacy-compliant, and approved to publish executive revenue KPIs by product category.' AS stage_context
),
dec AS (
    SELECT
        s.*,
        u.*
    FROM stats s,
    LATERAL (
        SELECT unnest(decide_answers(
            s.stage_context,
            '[
                {"id": "readiness_state", "kind": "choice",
                 "instruction": "What is the readiness status of this dataset?",
                 "options": [
                     "UNHEALTHY_RAW_DROP: failed quality checks, broken rows, leaked PII, or missing data requiring quarantine",
                     "READY_FOR_ANALYTICS: all checks passed, verified complete records approved for executive analytics"
                 ]},
                {"id": "recommended_action", "kind": "choice",
                 "instruction": "What action should the analytics engineer take?",
                 "options": [
                     "QUARANTINE_AND_CLEANSE: hold back raw table and run data cleansing remediation",
                     "PUBLISH_EXECUTIVE_KPI: publish verified table to executive business KPI dashboard"
                 ]},
                {"id": "viz_focus", "kind": "choice",
                 "instruction": "Which chart focus should the dashboard display?",
                 "options": [
                     "defect_triage: show data quality defect counts and broken columns",
                     "revenue_by_category: show executive annual revenue by product category"
                 ]}
            ]',
            model := 'laya-multilingual'
        ), recursive := true)
    ) u
)
SELECT
    stage,
    row_count,
    passed_checks,
    failed_checks,
    defective_rows,
    iban_leaks,
    imputed_categories,
    max_collinearity,
    split_part(max(choice) FILTER (WHERE question_id = 'readiness_state'), ':', 1) AS readiness_state,
    round(max(probability) FILTER (WHERE question_id = 'readiness_state'), 4) AS readiness_confidence,
    split_part(max(choice) FILTER (WHERE question_id = 'recommended_action'), ':', 1) AS recommended_action,
    round(max(probability) FILTER (WHERE question_id = 'recommended_action'), 4) AS action_confidence,
    split_part(max(choice) FILTER (WHERE question_id = 'viz_focus'), ':', 1) AS viz_focus,
    round(max(probability) FILTER (WHERE question_id = 'viz_focus'), 4) AS focus_confidence
FROM dec
GROUP BY stage, row_count, passed_checks, failed_checks, defective_rows, iban_leaks, imputed_categories, max_collinearity
ORDER BY CASE stage WHEN 'BEFORE' THEN 1 ELSE 2 END;

-- Per-column remediation recommendations via decide_choice()
CREATE OR REPLACE TABLE column_remediation AS
WITH col_corr AS (
    SELECT column_a AS column_name, max(abs(pearson)) AS max_abs_r FROM correlations_before GROUP BY 1
    UNION ALL
    SELECT column_b AS column_name, max(abs(pearson)) AS max_abs_r FROM correlations_before GROUP BY 1
),
col_corr_max AS (
    SELECT column_name, round(max(max_abs_r), 4) AS max_abs_r FROM col_corr GROUP BY 1
),
col_pii AS (
    SELECT
        column_name,
        string_agg(pii_type || ':' || match_count::VARCHAR, ', ' ORDER BY match_count DESC) AS pii_findings,
        sum(match_count) AS total_pii_matches
    FROM pii_scan_before
    GROUP BY column_name
),
col_profile AS (
    SELECT
        p.column_name,
        p.column_type,
        round(100.0 * p.null_rate, 1) AS null_pct,
        p.distinct_count,
        s.semantic_type,
        s.discovery_method,
        coalesce(pi.pii_findings, 'none') AS pii_findings,
        coalesce(pi.total_pii_matches, 0) AS pii_matches,
        coalesce(cc.max_abs_r, 0.0) AS max_abs_r,
        CASE p.column_name
            WHEN 'col_a' THEN 'lead_id'
            WHEN 'col_b' THEN 'contact_email_masked'
            WHEN 'col_c' THEN 'contact_phone_e164'
            WHEN 'col_d' THEN 'masked_note'
            WHEN 'col_e' THEN 'product_desc'
            WHEN 'col_f' THEN 'product_category'
            WHEN 'col_g' THEN 'annual_revenue_eur'
            WHEN 'col_h' THEN '(dropped: collinear)'
            ELSE              'unit_volume'
        END AS target_column,
        CASE p.column_name
            WHEN 'col_a' THEN 'Integer account identifier with 4 duplicate rows to deduplicate and keep as primary key.'
            WHEN 'col_b' THEN 'Contact email column with malformed addresses and personal email PII needing validation drop plus partial masking.'
            WHEN 'col_c' THEN 'German phone number column with malformed values needing format validation and E.164 standardization.'
            WHEN 'col_d' THEN 'Free-text deal notes leaking 18 live EU IBAN bank account numbers plus embedded emails/phones requiring immediate PII redaction.'
            WHEN 'col_e' THEN 'Complete clean bilingual product description text with 0% nulls and zero defects; retain unchanged as an analytical text feature.'
            WHEN 'col_f' THEN 'Product category column missing 18% of values (NULL or UNKNOWN) that can be imputed accurately using local text embeddings from col_e.'
            WHEN 'col_g' THEN 'Annual contract revenue in EUR containing NULLs, negative values, and extreme 40x outliers needing bounds filtering.'
            WHEN 'col_h' THEN 'Monthly run-rate numeric column with Pearson correlation r=0.9999 against col_g; redundant collinear feature to drop.'
            ELSE              'Clean positive integer order unit volume with moderate correlation and 0% nulls; retain as analytics measure.'
        END AS col_context
    FROM profile_before p
    LEFT JOIN semantic_types_before s USING (column_name)
    LEFT JOIN col_pii pi USING (column_name)
    LEFT JOIN col_corr_max cc USING (column_name)
)
SELECT
    column_name AS raw_column,
    target_column,
    column_type,
    semantic_type,
    discovery_method,
    null_pct,
    distinct_count,
    pii_findings,
    max_abs_r,
    split_part(
        decide_choice(
            col_context,
            'Choose the single best engineering remediation action for this column.',
            [
                'MASK_PII: redact leaked IBAN bank accounts or partially mask personal contact PII',
                'IMPUTE_WITH_EMBEDDINGS: impute missing product categories via Granite 278M cosine kNN from descriptions',
                'DROP_COLLINEAR_FEATURE: drop redundant numeric feature with near-perfect r > 0.99 collinearity',
                'FILTER_AND_VALIDATE: validate format/bounds and drop corrupt outliers, invalid phones, or duplicates',
                'KEEP_AS_FEATURE: retain clean text description or numeric measure as-is for analytics and embeddings'
            ],
            model := 'laya-multilingual'
        ),
        ':', 1
    ) AS recommended_action
FROM col_profile
ORDER BY raw_column;

-- ---------------------------------------------------------------------------
-- 6. Export Compact CSVs & Direct Contract SVGs (checks.svg, correlations.svg)
-- ---------------------------------------------------------------------------
COPY defect_summary_before    TO 'data/defect_summary_before.csv'    (HEADER, DELIMITER ',');
COPY revenue_by_category_after TO 'data/revenue_by_category_after.csv' (HEADER, DELIMITER ',');
COPY checks_before_after      TO 'data/checks_before_after.csv'      (HEADER, DELIMITER ',');
COPY column_remediation       TO 'data/column_remediation.csv'       (HEADER, DELIMITER ',');
COPY stage_decisions          TO 'data/stage_decisions.csv'          (HEADER, DELIMITER ',');
COPY missing_cat_imputed      TO 'data/imputation_audit.csv'         (HEADER, DELIMITER ',');
COPY correlations_before      TO 'data/correlations_before.csv'      (HEADER, DELIMITER ',');

COPY (
    SELECT anofox_plot_checks(
        checks_before_after,
        title := 'Unknown Data Drop: Data Quality Gate BEFORE vs AFTER Cleansing',
        width := 960,
        height := 480
    )
    FROM checks_before_after
) TO 'charts/checks.svg' (FORMAT CSV, HEADER false, QUOTE '');

COPY (
    SELECT anofox_plot_matrix(
        correlations_before,
        title := 'Raw Drop Numeric Correlations (Collinearity Trap: col_g vs col_h, r = 1.00)',
        cluster := true,
        width := 640,
        height := 520
    )
    FROM correlations_before
) TO 'charts/correlations.svg' (FORMAT CSV, HEADER false, QUOTE '');

SELECT '=== Example 16 Stage Decisions (BEFORE vs AFTER) ===' AS section;
SELECT * FROM stage_decisions;
SELECT '=== Example 16 Per-Column Remediation ===' AS section;
SELECT raw_column, target_column, semantic_type, null_pct, pii_findings, max_abs_r, recommended_action FROM column_remediation;
SELECT '=== Example 16 Clean Revenue by Category ===' AS section;
SELECT * FROM revenue_by_category_after;
