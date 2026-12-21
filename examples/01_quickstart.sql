-- ============================================================================
-- Example 01: Quickstart Tour of anofox-tabular (DuckDB 2.0 PEG Dialect)
-- ============================================================================
-- Domain:         Nordwind Commerce — incoming B2B order batch triage
-- Persona:        Analytics Engineer evaluating data quality, PII, profiling,
--                 anomalies, diffing, and strict deduplication in one script
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Offline Status: 100% offline — zero network, zero model downloads, zero libpostal
-- Run Command:    scripts/duckdb-dev.sh < examples/01_quickstart.sql
--                 (or: duckdb < examples/01_quickstart.sql after community install)
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET current_dialect = 'tabular';

-- ============================================================================
-- 0. Sample Dataset (regular tables so profiling & anomaly scans work)
-- ============================================================================
CREATE TABLE orders_incoming AS
SELECT
    i AS order_id,
    CASE i
        WHEN 2  THEN 'bad-email-no-at'
        WHEN 9  THEN NULL
        ELSE 'buyer' || i || '@nordwind.example.de'
    END AS customer_email,
    CASE i
        WHEN 4  THEN '030 12'
        ELSE '+49 30 5550' || lpad((1000 + i)::VARCHAR, 4, '0')
    END AS phone,
    CASE i
        WHEN 3  THEN 'DE123456789'   -- valid syntax, invalid check digit
        ELSE 'DE111111125'
    END AS vat_id,
    CASE i
        WHEN 1  THEN 'Call +49 30 55501001 for loading dock code'
        WHEN 5  THEN 'Refund IBAN DE89 3704 0044 0532 0130 00'
        ELSE 'Standard pallet delivery #' || i
    END AS note,
    CASE i
        WHEN 6  THEN 'draft'
        ELSE CASE WHEN i % 3 = 0 THEN 'open' ELSE 'paid' END
    END AS status,
    CASE i
        WHEN 2  THEN -15.00
        WHEN 7  THEN NULL
        WHEN 18 THEN 9850.00         -- clear high-amount outlier
        WHEN 22 THEN 12400.00        -- clear high-amount outlier
        ELSE round(110.00 + (i % 7) * 14.50, 2)
    END AS amount,
    DATE '2026-01-01' + (i - 1)::INTEGER AS order_date
FROM range(1, 25) t(i);

-- Baseline snapshot from yesterday (differs on order 5 amount, misses order 24, has removed order 99)
CREATE TABLE orders_baseline AS
SELECT
    order_id,
    customer_email,
    phone,
    vat_id,
    note,
    status,
    CASE WHEN order_id = 5 THEN 99.00 ELSE amount END AS amount,
    order_date
FROM orders_incoming
WHERE order_id <= 23
UNION ALL
SELECT
    99, 'legacy99@nordwind.example.de', '+49 30 55501099', 'DE111111125',
    'Archived order #99', 'paid', 145.00, DATE '2025-12-31';

-- CRM staging accounts with strict identifiers (zero embeddings needed)
CREATE TABLE crm_accounts (
    account_id INTEGER,
    email VARCHAR,
    external_ref VARCHAR,
    country VARCHAR
);
INSERT INTO crm_accounts VALUES
    (101, 'anna.weber@nordwind.de', 'ERP-7001', 'DE'),
    (102, 'anna.weber@NORDWIND.DE', 'ERP-7001', 'DE'),  -- exact normalized duplicate of 101
    (103, 'anna.weber@nordwind.de', 'ERP-7009', 'DE'),  -- email matches, external_ref conflicts -> vetoed
    (104, 'claire.dupont@atelier.fr', 'ERP-8801', 'FR');

-- ============================================================================
-- 1. Inline Master-Data Validation & Parsing (TABULAR VALIDATE / PARSE)
-- ============================================================================
SELECT
    order_id,
    TABULAR VALIDATE EMAIL customer_email                 AS email_ok,
    TABULAR VALIDATE PHONE phone REGION 'DE'              AS phone_ok,
    TABULAR VALIDATE VAT vat_id VIA checksum              AS vat_ok,
    TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164     AS phone_e164,
    (TABULAR PARSE VAT vat_id).country                    AS vat_country
FROM orders_incoming
WHERE order_id <= 6
ORDER BY order_id;

-- ============================================================================
-- 2. Row-Level Gating (TABULAR CHECK ... ON VIOLATION TAG | QUARANTINE | DROP)
-- ============================================================================
-- TAG: keep all rows with _check_passed and _failed_checks (NULL amount fails closed!)
SELECT order_id, status, amount, _check_passed, _failed_checks
FROM (
    TABULAR CHECK ON orders_incoming (
        positive_amount: amount > 0,
        valid_email:     TABULAR VALIDATE EMAIL customer_email,
        valid_phone:     TABULAR VALIDATE PHONE phone REGION 'DE',
        valid_vat:       TABULAR VALIDATE VAT vat_id VIA checksum,
        allowed_status:  values(status) IN ('paid', 'open')
    ) ON VIOLATION TAG
)
WHERE NOT _check_passed
ORDER BY order_id;

-- QUARANTINE: route only failing rows for remediation
SELECT order_id, customer_email, amount, _failed_checks
FROM (
    TABULAR CHECK ON orders_incoming (
        positive_amount: amount > 0,
        valid_email:     TABULAR VALIDATE EMAIL customer_email,
        valid_vat:       TABULAR VALIDATE VAT vat_id VIA checksum
    ) ON VIOLATION QUARANTINE
)
ORDER BY order_id;

-- DROP: pass only clean rows downstream (count comparison)
SELECT
    (SELECT count(*) FROM orders_incoming) AS raw_rows,
    count(*) AS clean_rows
FROM (
    TABULAR CHECK ON orders_incoming (
        positive_amount: amount > 0,
        valid_email:     TABULAR VALIDATE EMAIL customer_email,
        valid_phone:     TABULAR VALIDATE PHONE phone REGION 'DE',
        valid_vat:       TABULAR VALIDATE VAT vat_id VIA checksum,
        allowed_status:  values(status) IN ('paid', 'open')
    ) ON VIOLATION DROP
);

-- ============================================================================
-- 3. Scoped Pattern-Only PII Masking (TABULAR MASK — zero NER download)
-- ============================================================================
SELECT order_id, customer_email, note
FROM (
    TABULAR MASK ON orders_incoming (
        customer_email AS EMAIL USING partial,
        note (PHONE, IBAN) USING redact
    )
)
WHERE order_id IN (1, 5, 8)
ORDER BY order_id;

-- ============================================================================
-- 4. Dataset-Level Check Suite (TABULAR CHECK -> 11-column contract schema)
-- ============================================================================
SELECT check_name, check_type, round(value, 4) AS value, status, message
FROM (
    TABULAR CHECK ON orders_incoming (
        batch_volume:   volume >= 20,
        email_nulls:    null_rate(customer_email) <= 0.02 WARN,
        unique_orders:  unique(order_id),
        status_domain:  values(status) IN ('paid', 'open') >= 1.0,
        required_cols:  schema HAS (order_id, customer_email, phone, vat_id, amount)
    )
)
ORDER BY check_name;

-- ============================================================================
-- 5. Table Profiling Overview (TABULAR PROFILE SUMMARY)
-- ============================================================================
SELECT row_count, column_count, numeric_columns, string_columns,
       temporal_columns, total_nulls, round(total_null_rate, 4) AS total_null_rate,
       duplicate_row_count
FROM (TABULAR PROFILE SUMMARY ON orders_incoming);

-- ============================================================================
-- 6. Unsupervised Anomaly Detection (TABULAR ANOMALIES USING ISOLATION FOREST)
-- ============================================================================
SELECT order_id, value AS amount, round(anomaly_score, 3) AS anomaly_score, is_anomaly
FROM (
    TABULAR ANOMALIES ON orders_incoming (amount)
    USING ISOLATION FOREST
    BY order_id
    WITH (contamination := 0.10, output_mode := 'scores', seed := 42)
)
WHERE is_anomaly
ORDER BY anomaly_score DESC, order_id;

-- ============================================================================
-- 7. Schema & Table Diffing (TABULAR DIFF)
-- ============================================================================
SELECT column_name, source_type, target_type, drift
FROM (TABULAR DIFF SCHEMA orders_baseline TO orders_incoming)
ORDER BY column_name;

SELECT diff_type, order_id, amount, changed_columns
FROM (TABULAR DIFF TABLE orders_baseline AGAINST orders_incoming ON (order_id))
ORDER BY order_id;

-- ============================================================================
-- 8. Strict Offline Deduplication (TABULAR DEDUPE — zero embedding model)
-- ============================================================================
SELECT a.account_id, a.email, a.external_ref, d.cluster_id, d.cluster_size, d.vetoed_count
FROM crm_accounts a
JOIN (
    TABULAR DEDUPE ON crm_accounts BY account_id (
        email AS email,
        external_ref AS identifier
    )
    BLOCK BY (country)
    WITH (threshold := 0.93)
) d ON a.account_id = d.id
ORDER BY a.account_id;

-- ============================================================================
-- 9. SQL Audit Mode (inspect exact lowered SQL without executing)
-- ============================================================================
TABULAR CHECK SQL ON orders_incoming (volume >= 20, unique(order_id));

TABULAR MASK SQL ON orders_incoming (
    customer_email AS EMAIL USING partial,
    note (PHONE, IBAN) USING redact
);

-- ============================================================================
-- 10. Runtime & Module Inspection (SHOW TABULAR STATUS)
-- ============================================================================
SELECT component, status, detail
FROM (SHOW TABULAR STATUS)
ORDER BY component;
