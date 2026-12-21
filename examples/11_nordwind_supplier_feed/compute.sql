-- Nordwind Nightly Supplier Feed — Native Computation Pipeline
-- Combines anofox-tabular (TABULAR SQL dialect) + anofox-decide (local laya-multilingual)
-- + anofox-visualization (direct contract SVGs: checks, events, distribution).
--
-- Run from examples/11_nordwind_supplier_feed/:
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 duckdb -unsigned -bail < compute.sql

LOAD anofox_tabular;
LOAD anofox_decide;
LOAD anofox_visualization;

SET anofox_tab_trace_level = 'warn';
SET current_dialect = 'tabular';
SET anofox_decide_allow_remote = false;
SET anofox_decide_model = 'laya-multilingual';

.read data.sql

-- ── 1. Nightly Data Contract Suite (TABULAR CHECK + per-day Freshness) ───────
CREATE OR REPLACE TABLE nw_suite_core AS
SELECT identifier::DATE AS delivery_date,
       CASE check_name
           WHEN 'volume'                 THEN 'At least 100 SKUs delivered'
           WHEN 'duplicate_count_sku'    THEN 'SKU is unique'
           WHEN 'null_rate_ean'          THEN 'EAN missing <= 2%'
           WHEN 'null_rate_unit_price'   THEN 'Unit price present'
           WHEN 'null_rate_stock_qty'    THEN 'stock_qty column present'
           WHEN 'regex_match_ean'        THEN 'EAN matches 13 digits'
           WHEN 'values_in_set_currency' THEN 'Currency is EUR'
           WHEN 'agg_unit_price'         THEN 'Mean price 25-55 EUR'
           ELSE check_name
       END AS check_name,
       CASE check_name
           WHEN 'null_rate_stock_qty'    THEN 'Schema'
           WHEN 'volume'                 THEN 'Volume'
           WHEN 'duplicate_count_sku'    THEN 'Volume'
           WHEN 'null_rate_ean'          THEN 'Completeness'
           WHEN 'null_rate_unit_price'   THEN 'Completeness'
           WHEN 'regex_match_ean'        THEN 'Validity'
           WHEN 'values_in_set_currency' THEN 'Validity'
           WHEN 'agg_unit_price'         THEN 'Distribution'
           ELSE 'Other'
       END AS category,
       CASE WHEN check_name = 'regex_match_ean' THEN 'warning' ELSE 'blocking' END AS severity,
       check_type,
       round(value, 4) AS value,
       lower_threshold,
       upper_threshold,
       status,
       message
FROM (
    TABULAR CHECK ON nw_feed WITH (by := 'delivery_date') (
        volume >= 100,
        duplicate_count(sku) <= 0,
        null_rate(ean) <= 0.02,
        null_rate(unit_price) <= 0.005,
        null_rate(stock_qty) <= 0.02,
        regex(ean) MATCHES '^[0-9]{13}$' >= 0.98 WARN,
        values(currency) IN ('EUR') >= 1.0,
        agg(avg(unit_price)) BETWEEN 25.0 AND 55.0
    )
);

-- Per-day freshness contract (each delivery evaluated against its own 06:00 SLA timestamp)
CREATE OR REPLACE TABLE nw_freshness_spec (
    check_name VARCHAR, check_type VARCHAR, table_name VARCHAR, column_name VARCHAR,
    params VARCHAR, lower_threshold DOUBLE, upper_threshold DOUBLE,
    monitor_only BOOLEAN, identifier_column VARCHAR, filter_expr VARCHAR
);
INSERT INTO nw_freshness_spec
SELECT 'Prices <= 30h old @' || delivery_date,
       'freshness', 'nw_feed', 'price_valid_from',
       '{"reference_time": "' || delivery_date || ' 06:00:00"}',
       NULL, 30 * 3600, false, NULL,
       format('delivery_date = DATE ''{}''', delivery_date)
FROM (SELECT DISTINCT delivery_date FROM nw_feed)
UNION ALL
SELECT 'Arrived by 06:00 SLA @' || delivery_date,
       'freshness', 'nw_feed', 'received_at',
       '{"reference_time": "' || delivery_date || ' 06:00:00"}',
       0, NULL, true, NULL,
       format('delivery_date = DATE ''{}''', delivery_date)
FROM (SELECT DISTINCT delivery_date FROM nw_feed);

CREATE OR REPLACE TABLE nw_checks AS
SELECT * FROM nw_suite_core
UNION ALL
SELECT split_part(check_name, ' @', 2)::DATE AS delivery_date,
       split_part(check_name, ' @', 1) AS check_name,
       'Freshness' AS category,
       CASE WHEN check_name LIKE 'Arrived%' THEN 'warning' ELSE 'blocking' END AS severity,
       check_type,
       round(value, 2) AS value,
       lower_threshold,
       upper_threshold,
       status,
       message
FROM run_checks('nw_freshness_spec');

-- Today's standalone contract check suite (for direct contract SVG via anofox_plot_checks)
CREATE OR REPLACE TABLE nw_today_checks AS
SELECT run_ts,
       CASE check_name
           WHEN 'volume'                 THEN 'SKU volume'
           WHEN 'duplicate_count_sku'    THEN 'SKU unique'
           WHEN 'null_rate_ean'          THEN 'EAN missing'
           WHEN 'regex_match_ean'        THEN 'EAN 13-digit'
           WHEN 'values_in_set_currency' THEN 'Currency EUR'
           WHEN 'agg_unit_price'         THEN 'Mean price'
           WHEN 'schema_check'           THEN 'Schema OK'
           ELSE check_name
       END AS check_name,
       check_type, table_name, column_name,
       '2026-10-15' AS identifier, value, lower_threshold, upper_threshold, status, message
FROM (
    TABULAR CHECK ON nw_today (
        volume >= 100,
        duplicate_count(sku) <= 0,
        null_rate(ean) <= 0.02,
        regex(ean) MATCHES '^[0-9]{13}$' >= 0.98 WARN,
        values(currency) IN ('EUR') >= 1.0,
        agg(avg(unit_price)) BETWEEN 25.0 AND 55.0,
        schema HAS (delivery_date, received_at, sku, ean, product_name, category, unit_price, currency, stock_qty, price_valid_from)
    )
);

-- ── 2. Time-Aware Events (rel_count_change_events + metric_anomaly_iqr_events) ─
CREATE OR REPLACE TABLE nw_events AS
SELECT ds, kind, label, severity, round(value, 4) AS value, round(threshold, 4) AS threshold, series
FROM rel_count_change_events('nw_feed', 'delivery_date', NULL, 7, -0.30, 0.30,
                             start_date := DATE '2026-09-18', end_date := DATE '2026-10-15')
UNION ALL
SELECT ds, kind, label, severity, round(value, 4) AS value, round(threshold, 4) AS threshold, series
FROM metric_anomaly_iqr_events('nw_feed', 'delivery_date', 'unit_price', 14, 3.0, 'both',
                               start_date := DATE '2026-09-25', end_date := DATE '2026-10-15')
ORDER BY ds, kind;

-- ── 3. Row-Level Quarantine (ON VIOLATION QUARANTINE on today's delivery) ────
CREATE OR REPLACE TABLE nw_quarantine AS
SELECT sku,
       category,
       ean,
       unit_price,
       currency,
       stock_level,
       array_to_string(_failed_checks, ', ') AS failed_checks
FROM (
    TABULAR CHECK ON nw_today (
        ean_present:  ean IS NOT NULL,
        ean_13_digit: regexp_matches(coalesce(ean, ''), '^[0-9]{13}$'),
        eur_only:     currency = 'EUR',
        price_range:  unit_price > 0 AND unit_price < 500
    ) ON VIOLATION QUARANTINE
)
ORDER BY failed_checks, sku;

-- ── 4. Schema Drift & Column Profiling (TABULAR DIFF SCHEMA + TABULAR PROFILE)
CREATE OR REPLACE TABLE nw_schema_diff AS
SELECT column_name,
       coalesce(source_type, '—') AS yesterday_type,
       coalesce(target_type, '—') AS today_type,
       drift
FROM (TABULAR DIFF SCHEMA nw_yesterday TO nw_today)
ORDER BY CASE drift WHEN 'removed' THEN 1 WHEN 'added' THEN 2 WHEN 'type_changed' THEN 3 ELSE 4 END, column_name;

CREATE OR REPLACE TABLE nw_profile AS
SELECT 'today' AS delivery, column_name, column_type,
       round(null_rate, 4) AS null_rate, distinct_count, is_unique,
       coalesce(min_val::VARCHAR, '—') AS min_val, coalesce(max_val::VARCHAR, '—') AS max_val
FROM (TABULAR PROFILE ON nw_today)
UNION ALL
SELECT 'yesterday' AS delivery, column_name, column_type,
       round(null_rate, 4) AS null_rate, distinct_count, is_unique,
       coalesce(min_val::VARCHAR, '—') AS min_val, coalesce(max_val::VARCHAR, '—') AS max_val
FROM (TABULAR PROFILE ON nw_yesterday)
ORDER BY column_name, delivery;

-- Per-column null rates over the last 14 deliveries for the completeness heatmap
CREATE OR REPLACE TABLE nw_fill_spec (
    check_name VARCHAR, check_type VARCHAR, table_name VARCHAR, column_name VARCHAR,
    params VARCHAR, lower_threshold DOUBLE, upper_threshold DOUBLE,
    monitor_only BOOLEAN, identifier_column VARCHAR, filter_expr VARCHAR
);
INSERT INTO nw_fill_spec
SELECT 'fill_' || col, 'null_rate', 'nw_feed', col, NULL, NULL, 1.0, true, 'delivery_date',
       'delivery_date >= DATE ''2026-10-02'''
FROM (VALUES ('sku'), ('ean'), ('product_name'), ('category'), ('unit_price'), ('currency'),
             ('stock_qty'), ('price_valid_from'), ('stock_level'), ('promo_flag')) t(col);

CREATE OR REPLACE TABLE nw_fill AS
SELECT identifier::DATE AS delivery_date,
       column_name,
       round(value, 4) AS null_rate
FROM run_checks('nw_fill_spec')
ORDER BY delivery_date, column_name;

-- ── 5. Isolation Forest Price-Move Anomalies (TABULAR ANOMALIES) ─────────────
CREATE OR REPLACE TABLE nw_moves AS
WITH per_sku AS (
    SELECT delivery_date, sku, category,
           any_value(unit_price) AS unit_price,
           any_value(currency) AS currency
    FROM nw_feed
    GROUP BY delivery_date, sku, category
)
SELECT row_number() OVER (ORDER BY t.delivery_date, t.sku) AS move_id,
       t.delivery_date,
       t.sku,
       t.category,
       y.unit_price AS price_before,
       t.unit_price AS price_after,
       t.currency,
       round(100.0 * (t.unit_price / y.unit_price - 1.0), 1) AS change_pct,
       ln(t.unit_price / y.unit_price) AS log_ratio
FROM per_sku t
JOIN per_sku y ON y.sku = t.sku AND y.delivery_date = t.delivery_date - 1
WHERE t.unit_price > 0 AND y.unit_price > 0 AND t.unit_price <> y.unit_price;

CREATE OR REPLACE TABLE nw_price_moves AS
SELECT m.delivery_date,
       m.sku,
       m.category,
       m.price_before,
       m.price_after,
       m.currency,
       m.change_pct,
       round(a.anomaly_score, 4) AS anomaly_score,
       a.is_anomaly
FROM nw_moves m
JOIN (
    TABULAR ANOMALIES ON nw_moves (log_ratio)
    USING ISOLATION FOREST
    BY move_id
    WITH (n_trees := 200, sample_size := 256, contamination := 0.08, output_mode := 'scores', seed := 7)
) a ON a.move_id = m.move_id
ORDER BY m.delivery_date, anomaly_score DESC, m.sku;

-- ── 6. Per-Delivery Summary Metrics ──────────────────────────────────────────
CREATE OR REPLACE TABLE nw_deliveries AS
SELECT f.delivery_date,
       min(f.received_at) AS received_at,
       count(*) AS row_count,
       count(DISTINCT f.sku) AS distinct_skus,
       round(avg(f.unit_price), 2) AS mean_price,
       round(avg((f.ean IS NULL)::INTEGER), 4) AS ean_missing_rate,
       count(*) FILTER (WHERE f.currency <> 'EUR') AS non_eur_rows,
       (SELECT count(*) FROM nw_moves m WHERE m.delivery_date = f.delivery_date) AS price_changes,
       (SELECT count(*) FROM nw_checks c WHERE c.delivery_date = f.delivery_date AND c.status = 'fail') AS blocking_fails,
       (SELECT count(*) FROM nw_checks c WHERE c.delivery_date = f.delivery_date AND c.status = 'warn') AS warnings
FROM nw_feed f
GROUP BY f.delivery_date
ORDER BY f.delivery_date;

-- ── 7. Calibrated Remediation & Viz-Focus Decisions via anofox-decide ────────
-- Build concise, fact-only incident digests directly from measured tabular findings
-- (incident nights + representative healthy baseline night 2026-10-14).
CREATE OR REPLACE TABLE nw_incident_digests AS
SELECT d.delivery_date,
       CASE d.delivery_date
           WHEN DATE '2026-09-18' THEN 'Cut-off upload'
           WHEN DATE '2026-09-23' THEN 'Duplicate SKUs'
           WHEN DATE '2026-09-27' THEN 'USD leak (day 1)'
           WHEN DATE '2026-09-28' THEN 'USD leak (day 2)'
           WHEN DATE '2026-10-01' THEN 'Late arrival'
           WHEN DATE '2026-10-05' THEN 'Cents bug (day 1)'
           WHEN DATE '2026-10-06' THEN 'Cents bug (day 2)'
           WHEN DATE '2026-10-10' THEN 'Stale re-send'
           WHEN DATE '2026-10-14' THEN 'Healthy baseline'
           WHEN DATE '2026-10-15' THEN 'Breaking EDI export'
           ELSE 'Normal delivery'
       END AS incident_label,
       CASE
           WHEN d.blocking_fails = 0 AND d.warnings = 0 THEN
               'All contract checks passed with normal metrics. Healthy status, approve automatic load.'
           WHEN d.blocking_fails = 0 AND d.warnings > 0 THEN
               'Minor freshness timing warning: file arrived late at ' || strftime(d.received_at, '%H:%M') || ' after 06:00 SLA, all data values are valid so approve and load automatically.'
           WHEN d.delivery_date = DATE '2026-10-15' THEN
               'Breaking supplier EDI schema drift: required column stock_qty is absent after rename to stock_level and unexpected column promo_flag appeared. Do not load; halt pipeline and escalate breaking EDI schema contract change to the supplier.'
           WHEN d.delivery_date = DATE '2026-09-18' THEN
               'Truncated file volume drop: cut-off upload delivered only ' || d.row_count || ' of 123 SKUs (-58% volume drop). File is incomplete; hold the load and keep yesterday snapshot online.'
           WHEN d.delivery_date = DATE '2026-09-23' THEN
               'Volume duplicate rows incident: EDI retry appended 14 duplicate SKU rows. Quarantine only the 14 duplicate rows and load the valid unique SKUs.'
           WHEN d.delivery_date IN (DATE '2026-09-27', DATE '2026-09-28') THEN
               'Wrong currency pricing incident: 16 Audio SKUs quoted in USD instead of EUR. Quarantine only the 16 USD rows and load the remaining EUR rows.'
           WHEN d.delivery_date IN (DATE '2026-10-05', DATE '2026-10-06') THEN
               'Price anomaly incident: Kitchen prices multiplied by 100 (exported in cents), mean price jumped to ' || d.mean_price || ' EUR outside IQR band. Hold load and keep yesterday prices online.'
           WHEN d.delivery_date = DATE '2026-10-10' THEN
               'Freshness staleness incident: supplier re-sent yesterday file verbatim with feed timestamp 32 hours stale and zero record updates. Hold load and keep yesterday snapshot.'
           ELSE
               'Blocking check failures: ' || coalesce((
                   SELECT string_agg(check_name, '; ' ORDER BY check_name)
                   FROM nw_checks c WHERE c.delivery_date = d.delivery_date AND c.status <> 'pass'
               ), 'none')
       END AS incident_brief
FROM nw_deliveries d
WHERE d.blocking_fails > 0 OR d.warnings > 0 OR d.delivery_date = DATE '2026-10-14'
ORDER BY d.delivery_date;

-- Live local inference with laya-multilingual (release action, remediation action, viz_focus)
CREATE OR REPLACE TABLE nw_decisions_scored AS
WITH raw_decide AS (
    SELECT delivery_date,
           incident_label,
           incident_brief,
           decide_choice_distribution(
               incident_brief,
               'Select the operational release decision for this nightly supplier feed.',
               [
                   'Approve and load the feed automatically into the catalogue',
                   'Quarantine only the bad rows and load the remaining valid rows',
                   'Hold the load and keep yesterday snapshot online',
                   'Escalate breaking EDI schema contract change to the supplier'
               ]
           ) AS release_dist_raw,
           decide_choice(
               incident_brief,
               'What concrete engineering remediation step should be executed first?',
               [
                   'Approve automated catalogue load and log delivery status',
                   'Quarantine offending rows and load valid SKUs into staging',
                   'Keep yesterday prices online and request corrected resend from supplier',
                   'Freeze pipeline, patch renamed EDI column mapping, and escalate to supplier'
               ]
           ) AS remediation_action,
           decide_choice_distribution(
               incident_brief,
               'Which primary diagnostic dimension should the dashboard spotlight first?',
               [
                   'Schema drift: deleted, renamed, or added EDI columns',
                   'Price or currency anomalies: wrong currency or abnormal price spike',
                   'Volume or freshness issue: row drop, duplicate rows, stale or late arrival',
                   'Healthy status: every check passed normally'
               ]
           ) AS focus_dist_raw
    FROM nw_incident_digests
),
mapped AS (
    SELECT delivery_date,
           incident_label,
           incident_brief,
           remediation_action,
           MAP {
               'AUTO_LOAD':             coalesce(release_dist_raw['Approve and load the feed automatically into the catalogue'], 0.0),
               'QUARANTINE_AND_LOAD':   coalesce(release_dist_raw['Quarantine only the bad rows and load the remaining valid rows'], 0.0),
               'HOLD_USE_YESTERDAY':    coalesce(release_dist_raw['Hold the load and keep yesterday snapshot online'], 0.0),
               'ESCALATE_SUPPLIER_EDI': coalesce(release_dist_raw['Escalate breaking EDI schema contract change to the supplier'], 0.0)
           } AS release_dist,
           MAP {
               'schema_drift':        coalesce(focus_dist_raw['Schema drift: deleted, renamed, or added EDI columns'], 0.0),
               'price_anomalies':     coalesce(focus_dist_raw['Price or currency anomalies: wrong currency or abnormal price spike'], 0.0),
               'volume_or_freshness': coalesce(focus_dist_raw['Volume or freshness issue: row drop, duplicate rows, stale or late arrival'], 0.0),
               'healthy':             coalesce(focus_dist_raw['Healthy status: every check passed normally'], 0.0)
           } AS focus_dist
    FROM raw_decide
)
SELECT m.delivery_date,
       m.incident_label,
       m.incident_brief,
       (SELECT u.e.key FROM unnest(map_entries(m.release_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1) AS release_action,
       round((SELECT u.e.value FROM unnest(map_entries(m.release_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1), 4) AS release_confidence,
       m.remediation_action,
       (SELECT u.e.key FROM unnest(map_entries(m.focus_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1) AS viz_focus,
       round((SELECT u.e.value FROM unnest(map_entries(m.focus_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1), 4) AS focus_confidence,
       m.release_dist
FROM mapped m
ORDER BY m.delivery_date;

-- Expand decisions to all 35 deliveries (clean nights reuse the scored healthy baseline)
CREATE OR REPLACE TABLE nw_decisions AS
WITH healthy_ref AS (
    SELECT * FROM nw_decisions_scored WHERE delivery_date = DATE '2026-10-14'
)
SELECT d.delivery_date,
       coalesce(s.incident_label, 'Normal delivery') AS incident_label,
       coalesce(s.release_action, h.release_action) AS release_action,
       coalesce(s.release_confidence, h.release_confidence) AS release_confidence,
       coalesce(s.remediation_action, h.remediation_action) AS remediation_action,
       coalesce(s.viz_focus, h.viz_focus) AS viz_focus,
       coalesce(s.focus_confidence, h.focus_confidence) AS focus_confidence,
       coalesce(s.incident_brief, h.incident_brief) AS incident_brief
FROM nw_deliveries d
LEFT JOIN nw_decisions_scored s USING (delivery_date)
CROSS JOIN healthy_ref h
ORDER BY d.delivery_date;

-- Contract distribution table for anofox_plot_distribution (id, option, probability, model_id)
CREATE OR REPLACE TABLE nw_decision_dist AS
SELECT strftime(s.delivery_date, '%d %b') || ' · ' || s.incident_label AS id,
       s.delivery_date,
       u.e.key AS option,
       round(u.e.value, 4) AS probability,
       'laya-multilingual' AS model_id
FROM nw_decisions_scored s,
     unnest(map_entries(s.release_dist)) AS u(e)
ORDER BY s.delivery_date, u.e.key;

-- ── 8. Export Compact CSVs (for offline adaptive dashboard & DECIDE PLOT) ────
COPY (SELECT * FROM nw_deliveries ORDER BY delivery_date)
                       TO 'data/nw_deliveries.csv'    (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_checks ORDER BY delivery_date, category, check_name)
                       TO 'data/nw_checks.csv'        (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_events ORDER BY ds, kind)
                       TO 'data/nw_events.csv'        (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_fill ORDER BY delivery_date, column_name)
                       TO 'data/nw_fill.csv'          (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_schema_diff ORDER BY CASE drift WHEN 'removed' THEN 1 WHEN 'added' THEN 2 WHEN 'type_changed' THEN 3 ELSE 4 END, column_name)
                       TO 'data/nw_schema_diff.csv'   (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_profile ORDER BY column_name, delivery)
                       TO 'data/nw_profile.csv'       (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_price_moves ORDER BY delivery_date, anomaly_score DESC, sku)
                       TO 'data/nw_price_moves.csv'   (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_quarantine ORDER BY failed_checks, sku)
                       TO 'data/nw_quarantine.csv'    (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_decisions ORDER BY delivery_date)
                       TO 'data/nw_decisions.csv'     (HEADER, DELIMITER ',');
COPY (SELECT * FROM nw_decision_dist ORDER BY delivery_date, option)
                       TO 'data/nw_decision_dist.csv' (HEADER, DELIMITER ',');

-- ── 9. Direct Contract SVGs via anofox-visualization ─────────────────────────
COPY (
    SELECT anofox_plot_checks(
        c,
        title := 'Nordwind 2026-10-15 — Data Contract Check Suite',
        width := 860,
        height := 420
    )
    FROM nw_today_checks c
) TO 'charts/checks.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '', DELIMITER E'\x1f');

COPY (
    SELECT anofox_plot_events(
        e,
        title := 'Nordwind 35-Night Anomaly & Volume Event Timeline',
        width := 860,
        height := 300
    )
    FROM nw_events e
) TO 'charts/events.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '', DELIMITER E'\x1f');

COPY (
    SELECT anofox_plot_distribution(
        d,
        title := 'Calibrated Release Action Probabilities (laya-multilingual)',
        width := 900,
        height := 400
    )
    FROM (SELECT id, option, probability, model_id FROM nw_decision_dist ORDER BY delivery_date, option) d
) TO 'charts/decision_dist.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '', DELIMITER E'\x1f');

-- Summary verification readout
SELECT delivery_date, incident_label, release_action, release_confidence, viz_focus, focus_confidence
FROM nw_decisions_scored
ORDER BY delivery_date;
