-- ============================================================================
-- Example 06: ERP Cutover Migration Diffing & Target Table Profiling
-- ============================================================================
-- Domain:         Bergmann Manufacturing — Legacy ERP to Cloud ERP order cutover
-- Persona:        ERP Migration Lead verifying schema drift, filtering IEEE-754
--                 floating-point noise, isolating real discrepancies, and
--                 profiling the target table before Go-Live sign-off
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Offline Status: 100% offline — zero network, zero model downloads, zero libpostal
-- Run Command:    scripts/duckdb-dev.sh < examples/06_migration_diff_and_profiling.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET current_dialect = 'tabular';

-- ============================================================================
-- 0. Legacy vs Target ERP Order Tables (regular tables for profiling & diffing)
-- ============================================================================
-- Schema changes across the cutover:
--   - legacy_fax:    removed in Cloud ERP
--   - cost_center:   retyped from INTEGER to VARCHAR (zero-padded code)
--   - payment_terms: newly added in Cloud ERP
--   - Amount/amount: case-only difference (matched as 'same')
CREATE TABLE erp_legacy_orders AS
SELECT
    5000 + i AS order_id,
    'buyer' || (i % 12 + 1) || '@bergmann.example.de' AS customer_email,
    'DE111111125' AS vat_id,
    100 + (i % 4) AS cost_center,
    (i % 5) + 1 AS quantity,
    round(19.99 + (i % 7) * 15.00, 2)::DOUBLE AS unit_price,
    round(((i % 5) + 1) * (19.99 + (i % 7) * 15.00), 2)::DOUBLE AS Amount,
    round(((i % 5) + 1) * (19.99 + (i % 7) * 15.00) * 0.19, 2)::DOUBLE AS tax_amount,
    CASE WHEN i % 10 = 0 THEN 5.0 ELSE 0.0 END AS discount_pct,
    CASE WHEN i % 4 = 0 THEN 'open' ELSE 'posted' END AS status,
    '+49 89 5550' || lpad(i::VARCHAR, 4, '0') AS legacy_fax,
    DATE '2026-01-01' + (i % 30)::INTEGER AS order_date
FROM range(1, 61) t(i);

-- Target ERP load with:
--   - floating-point recomputation noise (+1e-11) on orders 5001, 5002, 5003
--   - real business defects on 5010 (amount wrong by -35.00), 5020 (status changed),
--     and 5030 (tax_amount NULL)
--   - order 5060 dropped (removed), order 5061 newly inserted (added)
CREATE TABLE erp_target_orders AS
SELECT
    order_id,
    customer_email,
    vat_id,
    'CC-' || lpad(cost_center::VARCHAR, 4, '0') AS cost_center,
    quantity,
    unit_price,
    CASE
        WHEN order_id IN (5001, 5002, 5003) THEN Amount + 1e-11      -- IEEE-754 noise
        WHEN order_id = 5010                THEN Amount - 35.00      -- genuine defect
        ELSE Amount
    END AS amount,
    CASE
        WHEN order_id = 5030 THEN NULL                               -- genuine NULL defect
        ELSE tax_amount
    END AS tax_amount,
    discount_pct,
    CASE
        WHEN order_id = 5020 THEN 'cancelled'                        -- genuine status change
        ELSE status
    END AS status,
    order_date,
    'NET30' AS payment_terms
FROM erp_legacy_orders
WHERE order_id <> 5060
UNION ALL
SELECT
    5061, 'newbuyer@bergmann.example.de', 'DE111111125', 'CC-0102',
    3, 49.99, 149.97, 28.49, 0.0, 'open', DATE '2026-01-31', 'NET30';

-- ============================================================================
-- 1. Schema Drift Audit (TABULAR DIFF SCHEMA)
-- ============================================================================
SELECT column_name, source_type, target_type, drift
FROM (TABULAR DIFF SCHEMA erp_legacy_orders TO erp_target_orders)
ORDER BY CASE drift WHEN 'same' THEN 1 ELSE 0 END, column_name;

-- ============================================================================
-- 2. Join Diff — Exact vs Floating-Point Tolerance (TABULAR DIFF TABLE)
-- ============================================================================
-- Compare business columns (excluding retyped cost_center which intentionally changed to CC-xxxx)
-- 2a. Exact comparison catches IEEE-754 noise on 5001..5003 alongside real defects
SELECT diff_type, order_id, amount, tax_amount, status, changed_columns
FROM (
    TABULAR DIFF TABLE erp_legacy_orders AGAINST erp_target_orders
    ON (order_id)
    COMPARE (customer_email, vat_id, quantity, unit_price, amount, tax_amount, discount_pct, status, order_date)
)
ORDER BY order_id;

-- 2b. With float_tolerance := 1e-9, floating-point noise vanishes and ONLY true
-- cutover defects (5010, 5020, 5030, removed 5060, added 5061) remain!
SELECT diff_type, order_id, amount, tax_amount, status, changed_columns
FROM (
    TABULAR DIFF TABLE erp_legacy_orders AGAINST erp_target_orders
    ON (order_id)
    COMPARE (customer_email, vat_id, quantity, unit_price, amount, tax_amount, discount_pct, status, order_date)
    WITH (float_tolerance := 1e-9)
)
ORDER BY order_id;

-- 2c. Side-by-side reconciliation joining back to legacy source for sign-off review
SELECT
    d.diff_type,
    d.order_id,
    s.Amount     AS legacy_amount,
    d.amount     AS target_amount,
    s.status     AS legacy_status,
    d.status     AS target_status,
    d.changed_columns
FROM (
    TABULAR DIFF TABLE erp_legacy_orders AGAINST erp_target_orders
    ON (order_id)
    COMPARE (customer_email, vat_id, quantity, unit_price, amount, tax_amount, discount_pct, status, order_date)
    WITH (float_tolerance := 1e-9)
) d
LEFT JOIN erp_legacy_orders s USING (order_id)
ORDER BY d.order_id;

-- 2d. Cutover reconciliation summary (include_all := true)
SELECT diff_type, count(*) AS row_count
FROM (
    TABULAR DIFF TABLE erp_legacy_orders AGAINST erp_target_orders
    ON (order_id)
    COMPARE (customer_email, vat_id, quantity, unit_price, amount, tax_amount, discount_pct, status, order_date)
    WITH (float_tolerance := 1e-9, include_all := true)
)
GROUP BY diff_type
ORDER BY diff_type;

-- ============================================================================
-- 3. Hash Diff with Decimal Precision Rounding (USING HASH)
-- ============================================================================
-- Compare normalized views on identical column types using diff_hashdiff + float_precision
CREATE VIEW legacy_aligned AS
SELECT order_id, quantity, unit_price, Amount AS amount, tax_amount, status
FROM erp_legacy_orders;

CREATE VIEW target_aligned AS
SELECT order_id, quantity, unit_price, amount, tax_amount, status
FROM erp_target_orders;

SELECT diff_type, order_id, amount, tax_amount, status, changed_columns
FROM (
    TABULAR DIFF legacy_aligned VS target_aligned
    ON (order_id)
    USING HASH
    WITH (float_precision := 6)
)
ORDER BY order_id;

-- ============================================================================
-- 4. Target Table Profiling (PROFILE SUMMARY, PROFILE, CORRELATIONS, SEMANTIC)
-- ============================================================================
-- 4a. One-row executive summary
SELECT row_count, column_count, numeric_columns, string_columns, temporal_columns,
       total_nulls, round(total_null_rate, 4) AS total_null_rate, duplicate_row_count
FROM (TABULAR PROFILE SUMMARY ON erp_target_orders);

-- 4b. Full column-level statistical & pattern profile
SELECT
    column_name,
    column_type,
    null_count,
    distinct_count,
    round(mean, 2)   AS mean,
    round(median, 2) AS median,
    round(stddev, 2) AS stddev,
    pattern_summary,
    is_unique
FROM (TABULAR PROFILE ON erp_target_orders WITH (exact := true))
ORDER BY column_name;

-- 4c. Pairwise correlations verifying financial relationships (amount vs tax_amount ~= 1.0)
SELECT
    column_a,
    column_b,
    round(pearson, 3)  AS pearson,
    round(spearman, 3) AS spearman,
    n
FROM (
    TABULAR PROFILE CORRELATIONS ON erp_target_orders
    (quantity, unit_price, amount, tax_amount, discount_pct)
)
ORDER BY abs(pearson) DESC, column_a, column_b;

-- 4d. Offline validator-only semantic type discovery (zero decide / zero network)
SELECT column_name, semantic_type, method, round(share, 2) AS share, sampled_count
FROM (
    TABULAR PROFILE SEMANTIC TYPES ON erp_target_orders
    (customer_email, vat_id, cost_center)
    WITH (use_decide := false)
)
ORDER BY column_name;
