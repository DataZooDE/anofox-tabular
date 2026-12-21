-- ============================================================================
-- Example 03: Data Quality Gates, Partitioned Suites & Time-Aware Events
-- ============================================================================
-- Domain:         Nordwind Logistics — 30-day nightly supplier order feed
-- Persona:        Data Platform Engineer enforcing batch Go/No-Go gates,
--                 monitor-only warnings, rolling drift alerts, and row routing
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Offline Status: 100% offline — zero network, zero model downloads, zero libpostal
-- Run Command:    scripts/duckdb-dev.sh < examples/03_data_quality_gates_and_events.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET current_dialect = 'tabular';

-- ============================================================================
-- 0. Synthetic 30-Day Nightly Feed (2026-01-01 to 2026-01-30)
-- ============================================================================
-- Normal cadence: 12 orders/day across 3 regions (DACH, BENELUX, NORDICS)
-- Injected incidents:
--   - 2026-01-15: net_amount jumps ~10x (metric_anomaly_iqr event)
--   - 2026-01-28: unexpected status 'backordered' enters feed (rolling_values event)
--   - 2026-01-30: feed drops from 12 rows to 2 rows (rel_count_change event)
--   - NORDICS partition carries elevated NULL contact_email + one negative amount
CREATE TABLE nordwind_suppliers (
    supplier_id VARCHAR,
    supplier_name VARCHAR
);
INSERT INTO nordwind_suppliers VALUES
    ('SUP-10', 'RheinMetallics GmbH'),
    ('SUP-20', 'KuestenLogistik BV'),
    ('SUP-30', 'FjordParts AB');

CREATE TABLE nordwind_feed AS
WITH days AS (
    SELECT
        DATE '2026-01-01' + (d - 1)::INTEGER AS feed_date,
        d AS day_num,
        CASE WHEN d = 30 THEN 2 ELSE 12 END AS rows_for_day
    FROM range(1, 31) t(d)
),
expanded AS (
    SELECT
        (day_num - 1) * 100 + seq AS order_id,
        feed_date,
        day_num,
        seq,
        CASE (seq - 1) % 3
            WHEN 0 THEN 'DACH'
            WHEN 1 THEN 'BENELUX'
            ELSE 'NORDICS'
        END AS region,
        CASE
            WHEN day_num = 29 AND seq = 12 THEN 'SUP-99'   -- orphan FK
            ELSE CASE (seq - 1) % 3
                WHEN 0 THEN 'SUP-10'
                WHEN 1 THEN 'SUP-20'
                ELSE 'SUP-30'
            END
        END AS supplier_id
    FROM days, range(1, rows_for_day + 1) r(seq)
)
SELECT
    order_id,
    feed_date,
    (feed_date::TIMESTAMP + INTERVAL '06 hours') AS loaded_at,
    region,
    supplier_id,
    CASE
        WHEN region = 'NORDICS' AND seq IN (3, 6) AND day_num % 3 = 0 THEN NULL
        WHEN day_num = 30 AND seq = 2 THEN 'invalid-email-addr'
        ELSE 'ops.' || order_id || '@nordwind.example.de'
    END AS contact_email,
    CASE
        WHEN day_num = 28 AND seq IN (1, 2) THEN 'backordered'  -- unexpected status
        WHEN seq % 3 = 0 THEN 'delivered'
        WHEN seq % 3 = 1 THEN 'confirmed'
        ELSE 'shipped'
    END AS status,
    CASE
        WHEN day_num = 15 THEN round(1150.00 + seq * 12.50, 2)  -- Day 15 amount spike
        WHEN day_num = 30 AND seq = 2 THEN -42.00               -- negative amount defect
        ELSE round(95.00 + ((day_num + seq) % 7) * 9.50, 2)
    END AS net_amount
FROM expanded;

-- ============================================================================
-- 1. Partitioned Dataset Check Suite (WITH (by := 'region') + WARN Monitor)
-- ============================================================================
SELECT
    check_name,
    identifier AS region,
    round(value, 4) AS value,
    lower_threshold AS lower_bound,
    upper_threshold AS upper_bound,
    status
FROM (
    TABULAR CHECK ON nordwind_feed WITH (by := 'region') (
        regional_volume:   volume >= 100,
        email_null_budget: null_rate(contact_email) <= 0.05 WARN,
        unique_order_id:   unique(order_id),
        valid_status:      values(status) IN ('confirmed', 'shipped', 'delivered') >= 1.0,
        positive_net:      expect(net_amount > 0) >= 1.0
    )
)
ORDER BY check_name, identifier;

-- ============================================================================
-- 2. Table-Wide Structural, Freshness & Referential Integrity Checks
-- ============================================================================
SELECT check_name, check_type, round(value, 4) AS value, status, message
FROM (
    TABULAR CHECK ON nordwind_feed (
        required_schema: schema HAS (order_id, feed_date, region, supplier_id, status, net_amount),
        supplier_fk:     match_rate(supplier_id) IN nordwind_suppliers(supplier_id) >= 1.0,
        feed_freshness:  freshness(loaded_at) <= 86400 (reference_time := '2026-01-30 12:00:00')
    )
)
ORDER BY check_name;

-- ============================================================================
-- 3. Portable Inline JSON Suite via run_checks_spec()
-- ============================================================================
-- Every TABULAR CHECK suite lowers directly to run_checks_spec(spec_json).
SELECT check_name, check_type, round(value, 4) AS value, status, message
FROM run_checks_spec('[
    {"check_name": "total_rows",      "check_type": "volume",     "table_name": "nordwind_feed", "lower_threshold": 300},
    {"check_name": "dach_avg_amount", "check_type": "agg",        "table_name": "nordwind_feed", "column_name": "net_amount",
     "params": {"agg": "avg"}, "lower_threshold": 80.0, "upper_threshold": 200.0, "filter_expr": "region = ''DACH''"},
    {"check_name": "email_pattern",   "check_type": "regex_match","table_name": "nordwind_feed", "column_name": "contact_email",
     "params": {"pattern": "^[^@]+@[^@]+\\.[^@]+$"}, "lower_threshold": 0.99, "monitor_only": true}
]')
ORDER BY check_name;

-- ============================================================================
-- 4. Time-Aware Drift & Anomaly Events (TABULAR CHECK EVENTS)
-- ============================================================================
-- 4a. Daily volume drop detection (rel_count_change_events)
SELECT ds, kind, severity, round(value, 3) AS rel_change, threshold, series, label
FROM (
    TABULAR CHECK EVENTS ON nordwind_feed (
        REL_COUNT_CHANGE(feed_date) BETWEEN -0.5 AND 0.5 (
            window_days := 7,
            start_date := '2026-01-10',
            end_date := '2026-01-30'
        )
    )
)
ORDER BY ds;

-- 4b. Daily average amount spike detection (metric_anomaly_iqr_events)
SELECT ds, kind, severity, round(value, 2) AS avg_amount, round(threshold, 2) AS iqr_bound, series
FROM (
    TABULAR CHECK EVENTS ON nordwind_feed (
        METRIC_ANOMALY_IQR(feed_date, net_amount) (
            window_days := 14,
            k := 1.5,
            mode := 'upper',
            start_date := '2026-01-10',
            end_date := '2026-01-30'
        )
    )
)
ORDER BY ds;

-- 4c. Rolling allowed-status violation events (rolling_values_in_set_events)
SELECT ds, kind, severity, round(value, 4) AS in_set_rate, threshold, series
FROM (
    TABULAR CHECK EVENTS ON nordwind_feed (
        ROLLING_VALUES(feed_date, status) >= 1.0 (
            allowed_values := ['confirmed', 'shipped', 'delivered'],
            window_days := 7,
            start_date := '2026-01-25',
            end_date := '2026-01-30'
        )
    )
)
ORDER BY ds;

-- 4d. Unified incident timeline across all three contract-compatible event streams
WITH all_events AS (
    TABULAR CHECK EVENTS ON nordwind_feed (
        REL_COUNT_CHANGE(feed_date) BETWEEN -0.5 AND 0.5 (
            window_days := 7, start_date := '2026-01-10', end_date := '2026-01-30'
        )
    )
    UNION ALL
    TABULAR CHECK EVENTS ON nordwind_feed (
        METRIC_ANOMALY_IQR(feed_date, net_amount) (
            window_days := 14, k := 1.5, mode := 'upper',
            start_date := '2026-01-10', end_date := '2026-01-30'
        )
    )
    UNION ALL
    TABULAR CHECK EVENTS ON nordwind_feed (
        ROLLING_VALUES(feed_date, status) >= 1.0 (
            allowed_values := ['confirmed', 'shipped', 'delivered'],
            window_days := 7, start_date := '2026-01-25', end_date := '2026-01-30'
        )
    )
)
SELECT ds, kind, severity, round(value, 3) AS value, round(threshold, 3) AS threshold, series
FROM all_events
ORDER BY ds, kind;

-- ============================================================================
-- 5. Row-Level Routing on Latest 3 Days (ON VIOLATION TAG | QUARANTINE | DROP)
-- ============================================================================
CREATE VIEW latest_batch AS
SELECT order_id, feed_date, region, contact_email, status, net_amount
FROM nordwind_feed
WHERE feed_date >= DATE '2026-01-28';

-- TAG: flag every failing row while keeping full audit lineage
SELECT order_id, feed_date, status, net_amount, _check_passed, _failed_checks
FROM (
    TABULAR CHECK ON latest_batch (
        valid_status:    values(status) IN ('confirmed', 'shipped', 'delivered'),
        positive_amount: net_amount > 0,
        valid_email:     TABULAR VALIDATE EMAIL contact_email
    ) ON VIOLATION TAG
)
WHERE NOT _check_passed
ORDER BY order_id;

-- QUARANTINE vs DROP row counts
SELECT
    (SELECT count(*) FROM latest_batch) AS incoming_rows,
    (SELECT count(*) FROM (
        TABULAR CHECK ON latest_batch (
            valid_status:    values(status) IN ('confirmed', 'shipped', 'delivered'),
            positive_amount: net_amount > 0,
            valid_email:     TABULAR VALIDATE EMAIL contact_email
        ) ON VIOLATION DROP
    )) AS clean_promoted_rows,
    (SELECT count(*) FROM (
        TABULAR CHECK ON latest_batch (
            valid_status:    values(status) IN ('confirmed', 'shipped', 'delivered'),
            positive_amount: net_amount > 0,
            valid_email:     TABULAR VALIDATE EMAIL contact_email
        ) ON VIOLATION QUARANTINE
    )) AS quarantined_rows;

-- ============================================================================
-- 6. Integration Contract Discovery (for downstream visualization/orchestration)
-- ============================================================================
SELECT anofox_contract_version() AS contract_version;

SELECT DISTINCT
    function_name,
    tags['anofox.output']   AS output_schema,
    tags['anofox.contract'] AS contract_version
FROM duckdb_functions()
WHERE tags['anofox.contract'] IS NOT NULL
ORDER BY output_schema, function_name;
