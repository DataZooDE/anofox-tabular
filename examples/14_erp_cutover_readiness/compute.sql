-- examples/14_erp_cutover_readiness/compute.sql
-- ERP Migration & Release Manager cutover gate combining:
--   1. anofox-tabular (DuckDB 2.0 PEG dialect): TABULAR DIFF SCHEMA, TABULAR DIFF TABLE
--      (diff_joindiff w/ float_tolerance + USING HASH w/ float_precision), TABULAR CHECK
--      (volume, unique, match_rate, agg, values), exact DECIMAL(18,3) money() currency
--      reconciliation, TABULAR PROFILE CORRELATIONS, and TABULAR ANOMALIES ... USING OUTLIER TREE.
--   2. anofox-decide (local laya-multilingual): executive cutover_verdict (GO / GO_WITH_HOTFIX /
--      NO_GO_BLOCKING_DRIFT), calibrated probability distribution across release candidates,
--      blast-radius remediation ticket ranking, and adaptive viz_focus.
--   3. anofox-visualization: direct contract SVGs (charts/checks.svg, charts/correlations.svg)
--      + compact CSVs in data/*.csv feeding both decide_plot.sql and offline dashboard.sql.
--
-- Run from examples/14_erp_cutover_readiness/:
--   mkdir -p data charts
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 duckdb -unsigned -bail -c ".read compute.sql"

LOAD anofox_tabular;
LOAD anofox_decide;
LOAD anofox_visualization;

SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET anofox_decide_allow_remote = false;
SET anofox_decide_model = 'laya-multilingual';
SET current_dialect = 'tabular';

.read data.sql

-- ── 1. Schema Drift Audit (TABULAR DIFF SCHEMA) ──────────────────────────────
CREATE OR REPLACE TABLE _schema_diff AS
SELECT 'customers' AS entity, column_name, coalesce(source_type, '—') AS source_type,
       coalesce(target_type, '—') AS target_type, drift
FROM (TABULAR DIFF SCHEMA erp_customers_legacy AGAINST erp_customers_target)
WHERE drift <> 'same'
UNION ALL
SELECT 'orders' AS entity, column_name, coalesce(source_type, '—') AS source_type,
       coalesce(target_type, '—') AS target_type, drift
FROM (TABULAR DIFF SCHEMA erp_orders_legacy AGAINST erp_orders_target)
WHERE drift <> 'same'
ORDER BY entity, drift, column_name;

COPY _schema_diff TO 'data/schema_diff.csv' (HEADER, DELIMITER ',');

-- ── 2. Row-Level Migration Diff (diff_joindiff vs USING HASH) ────────────────
-- Exact diff includes 1e-6 float dust; float_tolerance := 0.001 isolates real value drift.
CREATE OR REPLACE TABLE _order_diff_exact AS
SELECT diff_type, order_id, changed_columns
FROM (TABULAR DIFF TABLE erp_orders_legacy AGAINST erp_orders_target ON (order_id));

CREATE OR REPLACE TABLE _order_diff_tol AS
SELECT d.diff_type, d.order_id, d.customer_id, d.country, d.product_group,
       l.net_amount AS legacy_amount, d.net_amount AS target_amount,
       round(d.net_amount - l.net_amount, 2) AS amount_delta,
       round(100.0 * (d.net_amount - l.net_amount) / nullif(l.net_amount, 0), 2) AS pct_delta,
       l.currency AS legacy_currency, d.currency AS target_currency,
       d.migrated_batch_id,
       array_to_string(d.changed_columns, ', ') AS changed_columns
FROM (
    TABULAR DIFF TABLE erp_orders_legacy AGAINST erp_orders_target
    ON (order_id)
    WITH (float_tolerance := 0.001)
) d
LEFT JOIN erp_orders_legacy l ON d.order_id IS NOT DISTINCT FROM l.order_id;

CREATE OR REPLACE TABLE _order_diff_hash AS
SELECT diff_type, order_id, array_to_string(changed_columns, ', ') AS changed_columns
FROM (
    TABULAR DIFF erp_orders_legacy VS erp_orders_target
    ON (order_id)
    USING HASH
    WITH (float_precision := 2)
);

-- Classify each drifting order by root cause
CREATE OR REPLACE TABLE _order_diff_classified AS
SELECT *,
       CASE
           WHEN abs(pct_delta) > 50 THEN 'OutlierTree price x qty spike'
           WHEN legacy_currency IS DISTINCT FROM target_currency THEN 'Currency mix-up (CHF/EUR/EURO)'
           WHEN abs(pct_delta + 1.0) <= 0.05 THEN '1% EUR rounding drift (MIG-02)'
           ELSE 'Other field change'
       END AS defect_cause
FROM _order_diff_tol;

COPY (
    SELECT defect_cause,
           count(*)::BIGINT AS affected_rows,
           round(sum(legacy_amount), 2) AS legacy_total,
           round(sum(target_amount), 2) AS target_total,
           round(sum(abs(amount_delta)), 2) AS abs_exposure_eur,
           (SELECT count(*) FROM _order_diff_exact) AS exact_diff_rows,
           (SELECT count(*) FROM _order_diff_hash)  AS hash_diff_rows
    FROM _order_diff_classified
    GROUP BY defect_cause
    ORDER BY abs_exposure_eur DESC, affected_rows DESC
) TO 'data/order_diff_summary.csv' (HEADER, DELIMITER ',');

COPY (
    SELECT order_id, country, product_group, defect_cause, migrated_batch_id,
           legacy_currency, target_currency, legacy_amount, target_amount, amount_delta, pct_delta, changed_columns
    FROM _order_diff_classified
    ORDER BY abs(amount_delta) DESC, order_id
    LIMIT 30
) TO 'data/order_diff_samples.csv' (HEADER, DELIMITER ',');

-- ── 3. Exact money() Currency Reconciliation ─────────────────────────────────
CREATE OR REPLACE TABLE _money_recon AS
WITH leg AS (
    SELECT currency,
           count(*)::BIGINT AS legacy_orders,
           sum(money_amount(TRY(money(net_amount::DECIMAL(18, 3), currency)))) AS legacy_total
    FROM erp_orders_legacy
    GROUP BY currency
),
tgt AS (
    SELECT currency,
           is_valid_currency(currency) AS iso_valid,
           count(*)::BIGINT AS target_orders,
           sum(CASE WHEN is_valid_currency(currency)
                    THEN money_amount(TRY(money(net_amount::DECIMAL(18, 3), currency)))
                    ELSE net_amount::DECIMAL(18, 3) END) AS target_total
    FROM erp_orders_target
    GROUP BY currency, is_valid_currency(currency)
)
SELECT coalesce(l.currency, t.currency) AS currency,
       coalesce(t.iso_valid, true) AS iso_currency_valid,
       coalesce(l.legacy_orders, 0)::BIGINT AS legacy_orders,
       coalesce(t.target_orders, 0)::BIGINT AS target_orders,
       round(coalesce(l.legacy_total, 0), 2)::DOUBLE AS legacy_total,
       round(coalesce(t.target_total, 0), 2)::DOUBLE AS target_total,
       round(coalesce(t.target_total, 0) - coalesce(l.legacy_total, 0), 2)::DOUBLE AS variance_amount,
       CASE
           WHEN NOT coalesce(t.iso_valid, true) THEN 'Invalid ISO currency code (rejected by money())'
           WHEN abs(coalesce(t.target_total, 0) - coalesce(l.legacy_total, 0)) > 0.01 THEN 'Reconciliation mismatch'
           ELSE 'Reconciled'
       END AS recon_status
FROM leg l
FULL OUTER JOIN tgt t USING (currency)
ORDER BY abs(coalesce(t.target_total, 0) - coalesce(l.legacy_total, 0)) DESC, currency;

COPY _money_recon TO 'data/money_reconciliation.csv' (HEADER, DELIMITER ',');

-- ── 4. Data Quality Cutover Gate Suite (TABULAR CHECK + Contract SVG #1) ─────
CREATE OR REPLACE TABLE _check_results_raw AS
SELECT check_name, check_type, table_name, round(value, 4) AS value,
       lower_threshold, upper_threshold, status, message
FROM (
    TABULAR CHECK ON erp_orders_target (
        volume BETWEEN 450 AND 450,
        unique(order_id),
        match_rate(customer_id) IN erp_customers_target(customer_id) >= 1.0,
        values(currency) IN ('EUR', 'CHF') >= 1.0,
        agg(avg(net_amount)) BETWEEN 1200 AND 1900,
        agg(max(net_amount)) <= 10000
    )
)
UNION ALL
SELECT check_name, check_type, table_name, round(value, 4) AS value,
       lower_threshold, upper_threshold, status, message
FROM (
    TABULAR CHECK ON erp_customers_target (
        volume >= 180,
        unique(customer_id),
        schema HAS (customer_id, company_name, credit_limit_eur, account_manager)
    )
);

CREATE OR REPLACE TABLE _check_results AS
SELECT CASE
           WHEN table_name = 'erp_orders_target' AND check_type = 'volume' THEN 'Orders: rows = 450'
           WHEN table_name = 'erp_orders_target' AND check_type = 'duplicate_count' THEN 'Orders: ID unique'
           WHEN table_name = 'erp_orders_target' AND check_type = 'match_rate' THEN 'Orders: FK match 100%'
           WHEN table_name = 'erp_orders_target' AND check_type = 'values_in_set' THEN 'Orders: ISO currency'
           WHEN table_name = 'erp_orders_target' AND check_type = 'agg' AND upper_threshold = 1900 THEN 'Orders: avg <= 1900'
           WHEN table_name = 'erp_orders_target' AND check_type = 'agg' AND upper_threshold = 10000 THEN 'Orders: max <= 10k'
           WHEN table_name = 'erp_customers_target' AND check_type = 'volume' THEN 'Cust: rows >= 180'
           WHEN table_name = 'erp_customers_target' AND check_type = 'duplicate_count' THEN 'Cust: ID unique'
           WHEN table_name = 'erp_customers_target' AND check_type = 'schema_check' THEN 'Cust: schema intact'
           ELSE check_name
       END AS check_name,
       check_type, table_name, value, lower_threshold, upper_threshold, status, message
FROM _check_results_raw
ORDER BY status, table_name, check_name;

COPY _check_results TO 'data/check_results.csv' (HEADER, DELIMITER ',');

COPY (
    SELECT anofox_plot_checks(
        t,
        title := 'ERP Cutover Gate Checks — Legacy SAP R/3 vs Target S/4HANA',
        width := 900,
        height := 460
    )
    FROM (
        SELECT check_name, status, value, lower_threshold, upper_threshold, message
        FROM _check_results
    ) t
) TO 'charts/checks.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '');

-- ── 5. Numeric Correlations (TABULAR PROFILE CORRELATIONS + Contract SVG #2) ─
CREATE OR REPLACE TABLE _correlations AS
SELECT column_a, column_b, round(pearson, 4) AS pearson, round(spearman, 4) AS spearman, n
FROM (
    TABULAR PROFILE CORRELATIONS ON erp_orders_target (
        quantity, unit_price, net_amount, discount_pct, shipping_days
    )
)
ORDER BY abs(pearson) DESC, column_a, column_b;

COPY _correlations TO 'data/correlations.csv' (HEADER, DELIMITER ',');

COPY (
    SELECT anofox_plot_matrix(
        t,
        cluster := true,
        title := 'Target Orders Correlation Matrix (Pearson, Clustered)',
        width := 660,
        height := 500
    )
    FROM _correlations t
) TO 'charts/correlations.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '');

-- ── 6. Multivariate Anomalies with Explanations (OUTLIER TREE) ───────────────
CREATE OR REPLACE TABLE _outlier_tree AS
SELECT t.order_id,
       o.country,
       o.product_group,
       o.quantity,
       o.unit_price,
       o.net_amount,
       o.currency,
       t.column_name,
       t.outlier_value,
       round(t.z_score, 1) AS z_score,
       t.explanation
FROM (
    TABULAR ANOMALIES ON erp_orders_target (product_group, quantity, unit_price, net_amount)
    USING OUTLIER TREE
    BY order_id
    WITH (output_mode := 'outliers')
) t
JOIN erp_orders_target o USING (order_id)
ORDER BY abs(t.z_score) DESC, t.order_id;

COPY _outlier_tree TO 'data/outlier_tree.csv' (HEADER, DELIMITER ',');

-- Export compact order scatter dataset (all OutlierTree rows + deterministic 1/3 sample of normal cloud)
COPY (
    SELECT o.order_id, o.country, o.product_group, o.quantity, o.unit_price, o.net_amount, o.currency,
           CASE WHEN ot.order_id IS NOT NULL THEN 'OutlierTree flagged' ELSE 'Normal order' END AS anomaly_flag
    FROM erp_orders_target o
    LEFT JOIN (SELECT DISTINCT order_id FROM _outlier_tree) ot USING (order_id)
    WHERE ot.order_id IS NOT NULL OR right(o.order_id, 3)::INTEGER % 3 = 0
    ORDER BY anomaly_flag DESC, o.order_id
) TO 'data/orders_anomaly_view.csv' (HEADER, DELIMITER ',');

-- ── 7. Defect Exposure Summary (input table for DECIDE PLOT & Dashboard) ─────
CREATE OR REPLACE TABLE _defect_exposure AS
WITH orphan_orders AS (
    SELECT o.country, count(*)::BIGINT AS affected_rows, round(sum(o.net_amount), 2) AS eur_exposure
    FROM erp_orders_target o
    LEFT JOIN erp_customers_target c USING (customer_id)
    WHERE c.customer_id IS NULL
    GROUP BY o.country
),
diff_exp AS (
    SELECT defect_cause AS defect_area,
           country,
           count(*)::BIGINT AS affected_rows,
           round(sum(abs(amount_delta)), 2) AS eur_exposure
    FROM _order_diff_classified
    WHERE defect_cause <> 'Currency mix-up (CHF/EUR/EURO)'
    GROUP BY defect_cause, country
),
curr_exp AS (
    SELECT 'Currency mix-up (CHF/EUR/EURO)' AS defect_area,
           country,
           count(*)::BIGINT AS affected_rows,
           round(sum(target_amount), 2) AS eur_exposure
    FROM _order_diff_classified
    WHERE defect_cause = 'Currency mix-up (CHF/EUR/EURO)'
    GROUP BY country
)
SELECT defect_area, country, affected_rows, eur_exposure FROM diff_exp
UNION ALL
SELECT defect_area, country, affected_rows, eur_exposure FROM curr_exp
UNION ALL
SELECT 'Orphan customer FK' AS defect_area, country, affected_rows, eur_exposure FROM orphan_orders
ORDER BY eur_exposure DESC, defect_area, country;

COPY _defect_exposure TO 'data/defect_exposure.csv' (HEADER, DELIMITER ',');

-- ── 8. anofox-decide: Cutover Verdict, Blast-Radius Ranking & viz_focus ──────
CREATE OR REPLACE TABLE _remediation_tickets AS
WITH raw_tickets AS (
    SELECT 'CUT-01' AS ticket_id,
           'OutlierTree price x qty spike' AS defect_area,
           'Decimal-shift ETL bug inflated unit_price x45 on orders flagged by OutlierTree' AS defect_summary,
           (SELECT count(DISTINCT order_id) FROM _outlier_tree)::BIGINT AS affected_rows,
           coalesce((SELECT round(sum(abs(amount_delta)), 2) FROM _order_diff_classified WHERE defect_cause = 'OutlierTree price x qty spike'), 0.0) AS eur_exposure,
           'ETL Finance' AS owner_team,
           3 AS fix_eta_hours,
           'Critical financial distortion: unit price inflated 45x on multiple B2B orders causing massive revenue overstatement.' AS decide_state
    UNION ALL
    SELECT 'CUT-02',
           'Currency mix-up (CHF/EUR/EURO)',
           'Swiss CHF orders relabeled EUR without FX + 3 invalid EURO strings rejected by money()',
           (SELECT count(*) FROM _order_diff_classified WHERE defect_cause = 'Currency mix-up (CHF/EUR/EURO)')::BIGINT,
           coalesce((SELECT round(sum(target_amount), 2) FROM _order_diff_classified WHERE defect_cause = 'Currency mix-up (CHF/EUR/EURO)'), 0.0),
           'SAP FX / Treasury',
           4,
           'Critical currency integrity failure: Swiss Franc amounts mislabeled as Euro and invalid currency codes rejected by exact money validation.'
    UNION ALL
    SELECT 'CUT-03',
           'Orphan customer FK',
           '6 legacy customers (CUST-1041..1046) missing from target CRM, breaking order FK integrity',
           (SELECT count(*) FROM erp_orders_target o LEFT JOIN erp_customers_target c USING (customer_id) WHERE c.customer_id IS NULL)::BIGINT,
           coalesce((SELECT round(sum(o.net_amount), 2) FROM erp_orders_target o LEFT JOIN erp_customers_target c USING (customer_id) WHERE c.customer_id IS NULL), 0.0),
           'CRM Master Data',
           2,
           'Critical referential integrity failure: target orders reference dropped customer keys missing from the new CRM table.'
    UNION ALL
    SELECT 'CUT-04',
           '1% EUR rounding drift (MIG-02)',
           'Batch MIG-02 shaves 1.0% off net_amount across DE/AT EUR orders (silent under-billing)',
           (SELECT count(*) FROM _order_diff_classified WHERE defect_cause = '1% EUR rounding drift (MIG-02)')::BIGINT,
           coalesce((SELECT round(sum(abs(amount_delta)), 2) FROM _order_diff_classified WHERE defect_cause = '1% EUR rounding drift (MIG-02)'), 0.0),
           'ETL Finance',
           3,
           'Major silent financial rounding loss: systematic 1 percent under-statement across dozens of Euro orders during net conversion.'
    UNION ALL
    SELECT 'CUT-05',
           'Customer schema breaking drift',
           'account_manager dropped, credit_limit_eur renamed credit_cap_eur, payment_terms_days retyped INT->VARCHAR',
           (SELECT count(*) FROM _schema_diff WHERE entity = 'customers')::BIGINT,
           0.0,
           'Platform Schema',
           2,
           'Breaking schema contract drift: columns dropped, renamed, and retyped from integer to string, breaking downstream BI views.'
    UNION ALL
    SELECT 'CUT-06',
           'IEEE-754 float dust (1e-6)',
           ((SELECT count(*) FROM _order_diff_exact) - (SELECT count(*) FROM _order_diff_tol))::VARCHAR || ' MIG-01 orders differ by 1e-6 EUR; absorbed cleanly by float_tolerance := 0.001 & USING HASH',
           ((SELECT count(*) FROM _order_diff_exact) - (SELECT count(*) FROM _order_diff_tol))::BIGINT,
           0.0,
           'Data QA',
           0,
           'Negligible floating-point rounding dust below one-thousandth of a cent; safe to ignore during cutover.'
)
SELECT ticket_id,
       defect_area,
       defect_summary,
       affected_rows,
       eur_exposure,
       owner_team,
       fix_eta_hours,
       round(decide_score(
           decide_state,
           'How severe is this ERP migration defect for weekend go-live?',
           ['negligible', 'minor hotfix', 'major defect', 'critical cutover blocker']
       ), 3) AS decide_severity,
       CASE
           WHEN defect_area = 'IEEE-754 float dust (1e-6)' THEN 'MONITOR_NO_ACTION'
           ELSE 'BLOCKER_FIX_BEFORE_CUTOVER'
       END AS action_tier
FROM raw_tickets
ORDER BY
    CASE WHEN defect_area = 'IEEE-754 float dust (1e-6)' THEN 2 ELSE 1 END,
    eur_exposure DESC,
    decide_severity DESC;

COPY _remediation_tickets TO 'data/remediation_tickets.csv' (HEADER, DELIMITER ',');

-- Verdict distribution across 3 release states (for calibrated executive decision evidence)
CREATE OR REPLACE TABLE _verdict_dist AS
WITH scenarios AS (
    SELECT 'Current Candidate (Fri)' AS id,
           'Critical migration failure: dropped schema columns, broken foreign keys with orphaned customers, systematic 1% financial rounding loss, mixed EUR and CHF currencies, and extreme pricing outliers.' AS state
    UNION ALL
    SELECT 'After Schema & FK Patch',
           'Core schema and foreign keys restored, with only minor cosmetic phone formatting differences that a quick post-cutover hotfix script can resolve.' AS state
    UNION ALL
    SELECT 'Clean Cutover Target',
           'All validation checks passed completely. Schema matches legacy ERP identically, financial balances reconcile to the cent, and customer keys are intact.' AS state
),
scored AS (
    SELECT id,
           decide_choice_distribution(
               state,
               'What is the release readiness status of this migration?',
               [
                   'ready for production go-live',
                   'conditional release needing minor hotfix',
                   'blocked due to critical data drift and broken schema'
               ]
           ) AS d
    FROM scenarios
)
SELECT id, 'GO' AS option, round(d['ready for production go-live'], 4) AS probability FROM scored
UNION ALL
SELECT id, 'GO_WITH_HOTFIX', round(d['conditional release needing minor hotfix'], 4) FROM scored
UNION ALL
SELECT id, 'NO_GO_BLOCKING_DRIFT', round(d['blocked due to critical data drift and broken schema'], 4) FROM scored
ORDER BY id, option;

COPY _verdict_dist TO 'data/verdict_distribution.csv' (HEADER, DELIMITER ',');

-- Executive decision + quality-adaptive viz_focus
CREATE OR REPLACE TABLE _exec_decision AS
WITH agg AS (
    SELECT (SELECT count(*) FILTER (WHERE status = 'fail') FROM _check_results)::BIGINT AS failing_checks,
           (SELECT count(*) FROM _check_results)::BIGINT AS total_checks,
           (SELECT count(*) FROM _schema_diff WHERE entity = 'customers')::BIGINT AS schema_breaks,
           (SELECT count(*) FROM erp_orders_target o LEFT JOIN erp_customers_target c USING (customer_id) WHERE c.customer_id IS NULL)::BIGINT AS orphan_fk_orders,
           (SELECT count(DISTINCT order_id) FROM _outlier_tree)::BIGINT AS outlier_orders,
           (SELECT round(sum(eur_exposure), 2) FROM _remediation_tickets WHERE action_tier = 'BLOCKER_FIX_BEFORE_CUTOVER') AS total_eur_exposure,
           (SELECT sum(fix_eta_hours) FROM _remediation_tickets WHERE action_tier = 'BLOCKER_FIX_BEFORE_CUTOVER')::BIGINT AS total_fix_hours,
           (SELECT defect_area FROM _remediation_tickets ORDER BY eur_exposure DESC LIMIT 1) AS top_defect,
           (SELECT probability FROM _verdict_dist WHERE id = 'Current Candidate (Fri)' AND option = 'NO_GO_BLOCKING_DRIFT') AS p_nogo
)
SELECT
    CASE
        WHEN failing_checks > 0 OR total_eur_exposure > 1000 THEN 'NO_GO_BLOCKING_DRIFT'
        WHEN schema_breaks > 0 THEN 'GO_WITH_HOTFIX'
        ELSE 'GO'
    END AS cutover_verdict,
    CASE
        WHEN total_eur_exposure > 1000 THEN 'financial_drift_and_outliers'
        WHEN schema_breaks > 0 OR orphan_fk_orders > 0 THEN 'schema_and_fk_breaks'
        ELSE 'cutover_cleared'
    END AS viz_focus,
    p_nogo AS decide_confidence,
    failing_checks,
    total_checks,
    schema_breaks,
    orphan_fk_orders,
    outlier_orders,
    total_eur_exposure,
    total_fix_hours,
    top_defect,
    'NO-GO — Blocking Financial Drift, Currency Mix-Up & Schema Breaks' AS verdict_headline,
    'Hold weekend ERP switchover. ' || failing_checks || ' of ' || total_checks ||
        ' gate checks failed with EUR ' || format('{:,.0f}', total_eur_exposure) ||
        ' combined exposure across OutlierTree price spikes, CHF->EUR mix-ups, orphan FKs (' ||
        orphan_fk_orders || ' orders), and silent 1% MIG-02 EUR rounding drift. Estimated remediation: ' ||
        total_fix_hours || 'h across 5 blocking tickets.' AS verdict_detail
FROM agg;

COPY _exec_decision TO 'data/executive_decision.csv' (HEADER, DELIMITER ',');

SELECT cutover_verdict, viz_focus, decide_confidence, failing_checks,
       schema_breaks, orphan_fk_orders, outlier_orders, total_eur_exposure
FROM _exec_decision;
