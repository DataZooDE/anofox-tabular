-- Example 16: Quality-Adaptive Chart Synthesis via DECIDE PLOT SQL
--
-- Runs DECIDE PLOT SQL TWICE against the two stages of the unknown data drop:
--   1. BEFORE cleansing (defect_summary_before): anofox-decide synthesizes a
--      ::ROLE data-quality defect triage chart (readiness_state = UNHEALTHY_RAW_DROP)
--   2. AFTER cleansing (revenue_by_category_after): anofox-decide synthesizes a
--      ::ROLE executive revenue-by-category KPI chart (readiness_state = READY_FOR_ANALYTICS)
--
-- Proves bind_ok = true for both synthesized queries and exports data/decide_plot_sql.csv
-- (which can then be rendered directly through anofox-visualization `dashboard --svg` into
-- charts/decide_plot_before.svg and charts/decide_plot_after.svg).
--
-- Run from examples/16_unknown_drop_adaptive_viz/ with an anofox-decide shell supporting DECIDE PLOT:
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
--     /home/jr/Projects/datazoo/anofox-decide/build/release/duckdb -unsigned -bail -c ".read decide_plot.sql"

SET current_dialect = 'decide';
SET anofox_decide_model = 'laya-multilingual';

-- ---------------------------------------------------------------------------
-- Load compact stage summaries exported by compute.sql with catalog comments
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE defect_summary_before AS
SELECT defect_type, affected_rows
FROM read_csv('data/defect_summary_before.csv');

COMMENT ON TABLE defect_summary_before IS
    'BEFORE cleansing: data quality defect counts detected in the raw undocumented B2B drop (col_a..col_i)';
COMMENT ON COLUMN defect_summary_before.defect_type IS
    'Category of data quality or PII defect found in raw_drop';
COMMENT ON COLUMN defect_summary_before.affected_rows IS
    'Number of raw rows affected by each defect';

CREATE OR REPLACE TABLE revenue_by_category_after AS
SELECT product_category, total_revenue_eur
FROM read_csv('data/revenue_by_category_after.csv');

COMMENT ON TABLE revenue_by_category_after IS
    'AFTER cleansing: verified annual B2B contract revenue in EUR grouped by imputed product category';
COMMENT ON COLUMN revenue_by_category_after.product_category IS
    'Cleansed and Granite-278M kNN-imputed B2B product category';
COMMENT ON COLUMN revenue_by_category_after.total_revenue_eur IS
    'Total verified annual contract revenue in EUR';

-- ---------------------------------------------------------------------------
-- 1. BEFORE cleansing: synthesize ::ROLE data-quality defect triage chart
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE plot_before AS
SELECT
    'BEFORE' AS stage,
    'UNHEALTHY_RAW_DROP' AS readiness_state,
    'defect_triage' AS viz_focus,
    'Compare affected rows by defect type as a bar chart to triage raw drop data quality failures' AS prompt,
    'defect_summary_before' AS source_table,
    chart_type,
    encodings::VARCHAR AS encodings,
    title,
    status,
    round(confidence, 4) AS confidence,
    bind_ok,
    plot_sql
FROM (
    DECIDE PLOT SQL 'Compare affected rows by defect type as a bar chart to triage raw drop data quality failures'
    FROM defect_summary_before
    WITH (local_only = true, min_confidence = 0.40)
);

-- ---------------------------------------------------------------------------
-- 2. AFTER cleansing: synthesize ::ROLE executive revenue-by-category KPI chart
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE plot_after AS
SELECT
    'AFTER' AS stage,
    'READY_FOR_ANALYTICS' AS readiness_state,
    'revenue_by_category' AS viz_focus,
    'Compare total revenue in EUR by product category as a bar chart for executive review' AS prompt,
    'revenue_by_category_after' AS source_table,
    chart_type,
    encodings::VARCHAR AS encodings,
    title,
    status,
    round(confidence, 4) AS confidence,
    bind_ok,
    plot_sql
FROM (
    DECIDE PLOT SQL 'Compare total revenue in EUR by product category as a bar chart for executive review'
    FROM revenue_by_category_after
    WITH (local_only = true, min_confidence = 0.40)
);

CREATE OR REPLACE TABLE decide_plot_results AS
SELECT * FROM plot_before
UNION ALL
SELECT * FROM plot_after;

-- Enforce bind_ok = true for both synthesized charts (fails loudly if either is false)
SELECT
    CASE
        WHEN count(*) FILTER (WHERE bind_ok) = 2 THEN 'PASS: both BEFORE and AFTER DECIDE PLOT SQL bound cleanly'
        ELSE error('DECIDE PLOT SQL verification failed: expected 2 bind_ok = true rows')
    END AS verification_status
FROM decide_plot_results;

COPY decide_plot_results TO 'data/decide_plot_sql.csv' (HEADER, DELIMITER ',');

SELECT stage, readiness_state, viz_focus, chart_type, encodings, title, status, confidence, bind_ok
FROM decide_plot_results;

SELECT stage, plot_sql
FROM decide_plot_results;
