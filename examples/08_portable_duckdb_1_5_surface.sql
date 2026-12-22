-- ============================================================================
-- Example 08: Portable Standard SQL Surface (DuckDB 1.5.6+ and DuckDB 2.0+)
-- ============================================================================
-- Domain:         Nordwind Platform — cross-version enterprise SQL pipeline
-- Persona:        Data Engineer writing portable SQL that runs identically on
--                 DuckDB 1.5.6 and DuckDB 2.0.1 using canonical anofox_tab_*
--                 names and short aliases (zero PEG dialect syntax)
-- DuckDB Version: DuckDB 1.5.6+ and DuckDB 2.0+ (NO current_dialect required)
-- Offline Status: 100% offline — zero network, zero model downloads, zero libpostal
-- Run Command:    scripts/duckdb-dev.sh < examples/08_portable_duckdb_1_5_surface.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;

-- ============================================================================
-- 0. Sample Regular Tables (compatible with both DuckDB 1.5.6 and 2.0.1)
-- ============================================================================
CREATE TABLE orders_v1 AS
SELECT
    i AS order_id,
    CASE WHEN i <= 100 THEN 'standard' ELSE 'express' END AS tier,
    CASE WHEN i = 15 THEN 'not-an-email' ELSE 'cust' || i || '@nordwind.example.de' END AS email,
    CASE WHEN i % 2 = 0 THEN '030 1234567' ELSE '+49 30 1234567' END AS phone,
    CASE WHEN i = 15 THEN 'DE123456789' ELSE 'DE111111125' END AS vat_id,
    CASE WHEN i = 10 THEN 'Refund to DE89 3704 0044 0532 0130 00, call +49 30 1234567'
         ELSE 'Order #' || i || ' confirmed' END AS note,
    CASE
        WHEN i = 7   THEN 920.00   -- contextual outlier: express price inside standard tier
        WHEN i = 150 THEN 2400.00  -- global & express-tier amount outlier
        WHEN i <= 100 THEN round(100.00 + (i % 10) * 4.0, 2)
        ELSE round(850.00 + (i % 10) * 5.0, 2)
    END AS amount,
    (i % 5) + 1 AS quantity,
    CASE
        WHEN i <= 180 THEN DATE '2026-01-01' + ((i - 1) / 10)::INTEGER
        ELSE DATE '2026-01-19'  -- 20 rows on day 19 vs 10/day baseline (+100% spike)
    END AS order_date
FROM range(1, 201) t(i);

-- Target snapshot with float noise on id=1, genuine change on id=2, added id=201
CREATE TABLE orders_v2 AS
SELECT
    order_id,
    tier,
    email,
    phone,
    vat_id,
    note,
    CASE
        WHEN order_id = 1 THEN amount::DOUBLE + 1e-12
        WHEN order_id = 2 THEN amount::DOUBLE + 25.0
        ELSE amount::DOUBLE
    END AS amount,
    quantity,
    order_date,
    'EUR' AS currency
FROM orders_v1
UNION ALL
SELECT 201, 'express', 'cust201@nordwind.example.de', '+49 30 1234567', 'DE111111125',
       'Order #201 confirmed', 875.0, 2, DATE '2026-01-19', 'EUR';

CREATE TABLE portable_accounts (
    id INTEGER,
    email VARCHAR,
    account_code VARCHAR,
    country VARCHAR
);
INSERT INTO portable_accounts VALUES
    (1, 'billing@nordwind.de', 'ACC-100', 'DE'),
    (2, 'billing@NORDWIND.DE', 'ACC-100', 'DE'),
    (3, 'billing@nordwind.de', 'ACC-999', 'DE'),
    (4, 'paris@nordwind.fr',   'ACC-200', 'FR');

-- ============================================================================
-- 1. Master Data Hygiene (Short Aliases & Canonical anofox_tab_* Names)
-- ============================================================================
SELECT
    order_id,
    email_is_valid(email)                              AS email_ok,
    (anofox_tab_email_validate(email, 'regex')).reason AS email_reason,
    phonenumber_format(phone, 'DE', 'E164')            AS phone_e164,
    phonenumber_match(phone, '+49 30 1234567', 'DE')   AS phone_match,
    vat_is_valid(vat_id)                               AS vat_ok,
    vat_format(vat_id, 'iso')                          AS vat_iso,
    money_format(money_add(money(amount, 'EUR'), money(12.50, 'EUR')), 'symbol') AS gross_eur
FROM orders_v1
WHERE order_id IN (1, 10, 15)
ORDER BY order_id;

-- ============================================================================
-- 2. Scoped Pattern-Only PII Masking (3-Arg pii_mask & Identifier Validators)
-- ============================================================================
SELECT
    order_id,
    pii_mask_value(email, 'EMAIL', 'partial')                       AS email_partial,
    pii_mask(note, 'redact', ['PHONE', 'IBAN'])                     AS note_scoped_redact,
    anofox_tab_pii_mask(note, 'partial', ['PHONE', 'IBAN'])         AS note_scoped_partial,
    pii_is_valid_iban('DE89370400440532013000')                     AS iban_ok,
    pii_is_valid_de_tax_id('65929970489')                           AS de_tax_ok
FROM orders_v1
WHERE order_id IN (1, 10)
ORDER BY order_id;

-- ============================================================================
-- 3. Data Quality Check Suite & Time-Aware Events (Integration Contract v1)
-- ============================================================================
SELECT anofox_contract_version() AS contract_version;

SELECT check_name, check_type, round(value, 4) AS value, status, message
FROM run_checks_spec('[
    {"check_name": "row_volume",    "check_type": "volume",          "table_name": "orders_v1", "lower_threshold": 150},
    {"check_name": "unique_orders", "check_type": "duplicate_count", "table_name": "orders_v1", "column_name": "order_id", "upper_threshold": 0},
    {"check_name": "tier_domain",   "check_type": "values_in_set",   "table_name": "orders_v1", "column_name": "tier",
     "params": {"allowed_values": ["standard", "express"]}, "lower_threshold": 1.0},
    {"check_name": "email_regex",   "check_type": "regex_match",     "table_name": "orders_v1", "column_name": "email",
     "params": {"pattern": "^[^@]+@[^@]+\\.[^@]+$"}, "lower_threshold": 1.0, "monitor_only": true}
]')
ORDER BY check_name;

SELECT ds, kind, severity, round(value, 3) AS rel_change, threshold, series
FROM rel_count_change_events('orders_v1', 'order_date',
                             start_date := DATE '2026-01-10', end_date := DATE '2026-01-19')
ORDER BY ds;

-- ============================================================================
-- 4. Anomaly Detection (isolation_forest_mv & outlier_tree with id_column)
-- ============================================================================
SELECT order_id, round(anomaly_score, 3) AS score, is_anomaly
FROM isolation_forest_mv('orders_v1', 'tier, amount, quantity', 100, 256, 0.015, 'scores', 42,
                         id_column := 'order_id')
WHERE is_anomaly
ORDER BY anomaly_score DESC, order_id;

SELECT order_id, column_name, outlier_value, round(z_score, 2) AS z_score, explanation
FROM outlier_tree('orders_v1', 'tier, amount', 'outliers', id_column := 'order_id')
ORDER BY order_id, column_name;

-- ============================================================================
-- 5. Schema & Row Diffing (diff_schema, diff_joindiff with float_tolerance)
-- ============================================================================
SELECT column_name, source_type, target_type, drift
FROM diff_schema('orders_v1', 'orders_v2')
WHERE drift <> 'same'
ORDER BY column_name;

SELECT diff_type, order_id, round(amount, 2) AS amount, changed_columns
FROM diff_joindiff('orders_v1', 'orders_v2', 'order_id', float_tolerance := 1e-9)
ORDER BY order_id;

-- ============================================================================
-- 6. Profiling (profile_summary, profile_table, profile_correlations)
-- ============================================================================
SELECT row_count, column_count, numeric_columns, string_columns, temporal_columns, total_nulls
FROM profile_summary('orders_v1');

SELECT column_name, column_type, null_count, distinct_count, round(mean, 2) AS mean, pattern_summary
FROM profile_table('orders_v1', ['email', 'amount', 'quantity', 'order_date'], NULL, true)
ORDER BY column_name;

SELECT column_a, column_b, round(pearson, 3) AS pearson, round(spearman, 3) AS spearman, n
FROM profile_correlations('orders_v1', ['order_id', 'amount', 'quantity'])
ORDER BY column_a, column_b;

-- ============================================================================
-- 7. Strict Offline Record Deduplication (text_dedupe_clusters)
-- ============================================================================
SELECT a.id, a.email, a.account_code, c.cluster_id, c.cluster_size, c.vetoed_count
FROM portable_accounts a
JOIN text_dedupe_clusters(
    'portable_accounts', 'id', ['email', 'account_code'],
    kinds := MAP {'email': 'email', 'account_code': 'identifier'},
    block_by := ['country']
) c ON a.id = c.id
ORDER BY a.id;
