-- @title ERP Cutover Readiness — Can we switch over this weekend?
-- @group Enterprise Data Quality
-- @tags  tabular, decide, visualization, erp, migration
-- @description Go/No-Go cutover gate combining anofox-tabular diffs/checks/OutlierTree, anofox-decide calibrated verdicts & DECIDE PLOT, and quality-adaptive visualization.
--
-- Offline adaptive dashboard: reads stored CSVs from data/ (or getvariable('anofox_data'))
-- with zero native model runtime needed. Regenerate data/ via compute.sql + decide_plot.sql.
-- Validate & render from examples/14_erp_cutover_readiness/:
--   dashboard --check dashboard.sql
--   dashboard --svg dashboard.sql preview.svg
--   dashboard dashboard.sql preview.html

-- ── Brand & Title ────────────────────────────────────────────────────────────
SELECT 'anofox_tabular + decide'::BRAND;
SELECT 'ERP Cutover Readiness — Can we switch over this weekend?'::DASHBOARD_TITLE;

-- ── Data (offline portable path via anofox_data variable) ───────────────────
CREATE OR REPLACE MACRO erp_data(f) AS coalesce(nullif(getvariable('anofox_data'), ''), 'data') || '/' || f;

CREATE OR REPLACE TABLE erp_exec AS FROM read_csv(erp_data('executive_decision.csv'));
CREATE OR REPLACE TABLE erp_checks AS FROM read_csv(erp_data('check_results.csv'));
CREATE OR REPLACE TABLE erp_schema_diff AS FROM read_csv(erp_data('schema_diff.csv'));
CREATE OR REPLACE TABLE erp_diff_summary AS FROM read_csv(erp_data('order_diff_summary.csv'));
CREATE OR REPLACE TABLE erp_diff_samples AS FROM read_csv(erp_data('order_diff_samples.csv'));
CREATE OR REPLACE TABLE erp_money_recon AS FROM read_csv(erp_data('money_reconciliation.csv'));
CREATE OR REPLACE TABLE erp_corr AS FROM read_csv(erp_data('correlations.csv'));
CREATE OR REPLACE TABLE erp_outliers AS FROM read_csv(erp_data('outlier_tree.csv'));
CREATE OR REPLACE TABLE erp_orders_anom AS FROM read_csv(erp_data('orders_anomaly_view.csv'));
CREATE OR REPLACE TABLE erp_defect_exp AS FROM read_csv(erp_data('defect_exposure.csv'));
CREATE OR REPLACE TABLE erp_tickets AS FROM read_csv(erp_data('remediation_tickets.csv'));
CREATE OR REPLACE TABLE erp_verdict_dist AS FROM read_csv(erp_data('verdict_distribution.csv'));
CREATE OR REPLACE TABLE erp_decide_plot AS FROM read_csv(erp_data('decide_plot_sql.csv'));

-- ── Executive Adaptive Verdict Banner (driven by anofox-decide verdict & viz_focus)
SELECT 12::COL;
SELECT ('**' || verdict_headline || '** (`' || cutover_verdict || '`, confidence **'
        || round(100 * decide_confidence, 1)::VARCHAR || '%**, adaptive focus: `' || viz_focus || '`)'
        || chr(10) || chr(10) || verdict_detail)::MARKDOWN,
       CASE cutover_verdict
           WHEN 'NO_GO_BLOCKING_DRIFT' THEN 'warning'
           WHEN 'GO_WITH_HOTFIX' THEN 'note'
           ELSE 'success'
       END::CALLOUT
FROM erp_exec;

-- ── Headline KPI Strip (adaptive thresholds) ────────────────────────────────
SELECT 'Cutover Gate Snapshot'::GROUP;
SELECT failing_checks::METRIC,
       ('of ' || total_checks || ' gate checks failed')::LABEL,
       '<1:good; <3:warn; bad'::THRESHOLDS
FROM erp_exec;
SELECT round(total_eur_exposure)::COMPACT,
       'Blocking exposure (€)'::LABEL,
       '<1000:good; <25000:warn; bad'::THRESHOLDS
FROM erp_exec;
SELECT orphan_fk_orders::METRIC,
       'Orphan customer FK orders'::LABEL,
       '<1:good; <5:warn; bad'::THRESHOLDS
FROM erp_exec;
SELECT schema_breaks::METRIC,
       'Breaking customer schema changes'::LABEL,
       '<1:good; <2:warn; bad'::THRESHOLDS
FROM erp_exec;
SELECT outlier_orders::METRIC,
       'OutlierTree anomalous orders'::LABEL,
       '<1:good; <3:warn; bad'::THRESHOLDS
FROM erp_exec;
SELECT 1::ENDGROUP;

-- ── 1 · Cutover Gate (Executive Overview) ───────────────────────────────────
SELECT 'Cutover Gate'::TAB;

SELECT 5::COL;
SELECT 340::HEIGHT;
SELECT id::XAXIS,
       option::CATEGORY,
       round(100 * probability, 1)::BARCHART_STACKED,
       'percent'::YFORMAT,
       'Release verdict probabilities (96.5% NO-GO)'::TITLE
FROM erp_verdict_dist
ORDER BY CASE id
             WHEN 'Current Candidate (Fri)' THEN 1
             WHEN 'After Schema & FK Patch' THEN 2
             ELSE 3
         END,
         option;

SELECT 7::COL;
SELECT 340::HEIGHT;
SELECT d.defect_area::XAXIS,
       d.country::CATEGORY,
       round(d.eur_exposure, 0)::BARCHART_STACKED,
       1::FLIP,
       '€'::YFORMAT,
       ('Spotlight [' || e.viz_focus || ']: € exposure by defect & country')::TITLE
FROM erp_defect_exp d, erp_exec e
ORDER BY sum(d.eur_exposure) OVER (PARTITION BY d.defect_area) ASC, d.country;

SELECT 12::COL;
SELECT ('Prioritized Cutover Remediation Checklist — focus `' || e.viz_focus || '` (' || e.total_fix_hours || 'h total)')::TITLE,
       t.ticket_id AS "Ticket"::TABLE,
       CASE t.action_tier
           WHEN 'BLOCKER_FIX_BEFORE_CUTOVER' THEN 'critical'
           ELSE 'low'
       END AS "Priority"::BADGE,
       t.defect_area AS "Defect Area",
       t.affected_rows AS "Rows"::PLAIN,
       round(t.eur_exposure, 0) AS "Exposure (€)"::COLORSCALE,
       t.decide_severity AS "Decide Risk"::COLORSCALE,
       t.owner_team AS "Owner",
       t.fix_eta_hours AS "ETA (h)"::PLAIN,
       t.defect_summary AS "Root Cause & Remediation"
FROM erp_tickets t, erp_exec e
ORDER BY CASE
             WHEN e.viz_focus = 'financial_drift_and_outliers' AND t.action_tier = 'BLOCKER_FIX_BEFORE_CUTOVER' THEN 1
             WHEN e.viz_focus = 'schema_and_fk_breaks' AND t.defect_area LIKE '%schema%' THEN 0
             WHEN t.action_tier = 'BLOCKER_FIX_BEFORE_CUTOVER' THEN 2
             ELSE 3
         END,
         t.eur_exposure DESC,
         t.decide_severity DESC;

-- ── 2 · Diffs & Reconciliation ──────────────────────────────────────────────
SELECT 'Diffs & Reconciliation'::TAB;

SELECT 6::COL;
SELECT 330::HEIGHT;
WITH recon_long AS (
    SELECT currency, 'Legacy SAP R/3' AS system_side, round(legacy_total, 0) AS total_amt FROM erp_money_recon
    UNION ALL
    SELECT currency, 'Target S/4HANA', round(target_total, 0) FROM erp_money_recon
)
SELECT currency::XAXIS,
       system_side::CATEGORY,
       total_amt::BARCHART,
       'Ledger totals by currency (CHF→EUR & invalid EURO)'::TITLE
FROM recon_long
ORDER BY max(total_amt) OVER (PARTITION BY currency) DESC, system_side;

SELECT 6::COL;
SELECT 330::HEIGHT;
WITH causes AS (
    SELECT defect_area, affected_rows FROM erp_tickets WHERE affected_rows > 0 AND defect_area <> 'Customer schema breaking drift'
)
SELECT defect_area::XAXIS,
       affected_rows::BARCHART,
       1::FLIP,
       ''::DATALABELS,
       'Impacted order rows by migration defect'::TITLE
FROM causes
ORDER BY affected_rows ASC, defect_area;

SELECT 5::COL;
SELECT 'Schema Drift (TABULAR DIFF SCHEMA)'::TITLE,
       entity AS "Table"::TABLE,
       column_name AS "Column",
       CASE drift
           WHEN 'removed' THEN 'fail'
           WHEN 'retyped' THEN 'warn'
           ELSE 'ok'
       END AS "Severity"::BADGE,
       drift AS "Change",
       source_type || ' → ' || target_type AS "Type Transition"
FROM erp_schema_diff
ORDER BY entity, drift, column_name;

SELECT 7::COL;
SELECT 'Cutover Gate Checks (TABULAR CHECK)'::TITLE,
       status AS "Status"::BADGE,
       check_name AS "Check"::TABLE,
       round(value, 3) AS "Measured"::PLAIN,
       coalesce(lower_threshold::VARCHAR, '—') AS "Min",
       coalesce(upper_threshold::VARCHAR, '—') AS "Max"
FROM erp_checks
ORDER BY status, check_name;

SELECT 12::COL;
SELECT 'Top Drifting Orders (diff_joindiff float_tolerance := 0.001, confirmed by USING HASH)'::TITLE,
       order_id AS "Order"::TABLE,
       country AS "Country",
       product_group AS "Group",
       defect_cause AS "Root Cause",
       migrated_batch_id AS "Batch",
       legacy_currency || ' → ' || target_currency AS "Currency",
       round(legacy_amount, 2) AS "Legacy"::PLAIN,
       round(target_amount, 2) AS "Target"::PLAIN,
       round(amount_delta, 2) AS "Delta"::COLORSCALE,
       pct_delta AS "Delta %"::PLAIN
FROM erp_diff_samples
ORDER BY abs(amount_delta) DESC, order_id
LIMIT 12;

-- ── 3 · OutlierTree & DECIDE PLOT ───────────────────────────────────────────
SELECT 'OutlierTree & DECIDE PLOT'::TAB;

SELECT 7::COL;
SELECT 360::HEIGHT;
SELECT quantity::XAXIS,
       round(net_amount, 2)::SCATTER,
       anomaly_flag::CATEGORY,
       '€'::YFORMAT,
       'Order quantity vs. net amount — OutlierTree anomalies'::TITLE
FROM erp_orders_anom
ORDER BY anomaly_flag DESC, order_id;

SELECT 5::COL;
SELECT 360::HEIGHT;
WITH sym AS (
    SELECT column_a AS row_col, column_b AS col_col, round(pearson, 2) AS r FROM erp_corr
    UNION ALL
    SELECT column_b, column_a, round(pearson, 2) FROM erp_corr
    UNION ALL
    SELECT DISTINCT column_a, column_a, 1.0 FROM erp_corr
    UNION ALL
    SELECT DISTINCT column_b, column_b, 1.0 FROM erp_corr
)
SELECT row_col::XAXIS,
       col_col::YAXIS,
       r::HEATMAP,
       ''::COLORSCALE_DIVERGING,
       ''::DATALABELS,
       'Target order correlations (Pearson)'::TITLE
FROM (SELECT DISTINCT row_col, col_col, r FROM sym)
ORDER BY row_col, col_col;

SELECT 12::COL;
SELECT 'OutlierTree Explanations (TABULAR ANOMALIES ... USING OUTLIER TREE BY order_id)'::TITLE,
       order_id AS "Order"::TABLE,
       country AS "Country",
       product_group AS "Product Group",
       quantity AS "Qty"::PLAIN,
       round(unit_price, 2) AS "Unit Price"::PLAIN,
       round(net_amount, 2) AS "Net Amount"::PLAIN,
       z_score AS "Z-Score"::COLORSCALE,
       explanation AS "Human-Readable Explanation"
FROM erp_outliers
ORDER BY abs(z_score) DESC, order_id;

SELECT 12::COL;
SELECT 'Verified DECIDE PLOT SQL Output (anofox-decide local_only = true)'::TITLE,
       status AS "Status"::BADGE,
       CASE WHEN bind_ok THEN 'pass' ELSE 'fail' END AS "Bind"::BADGE,
       chart_type AS "Chart Type"::TABLE,
       round(100 * confidence, 1) AS "Confidence"::PERCENT,
       encodings AS "Synthesized Encodings",
       plot_sql AS "Generated ::ROLE SQL"
FROM erp_decide_plot;
