-- examples/14_erp_cutover_readiness/data.sql
-- Deterministic synthetic ERP/CRM migration dataset: AlpenWerk Industrial AG (DACH/EU).
-- Legacy SAP R/3 vs Target S/4HANA + CRM: ~180 customers and ~450 B2B orders across DE/AT/CH/NL/FR.
-- Planted migration traps:
--   1. Schema drift (TABULAR DIFF SCHEMA): customer column `account_manager` dropped,
--      `credit_limit_eur` renamed to `credit_cap_eur`, `payment_terms_days` retyped INT -> VARCHAR.
--   2. Silent 1% EUR rounding drift (TABULAR DIFF TABLE + USING HASH): 96 EUR orders in batch MIG-02
--      quietly lose 1.0% on net_amount (~20k+ EUR shortfall) alongside 30 rows of 1e-6 IEEE-754 float dust.
--   3. Orphan customer FKs (TABULAR CHECK match_rate): 6 legacy customers (CUST-1041..CUST-1046)
--      missing in target, leaving 15 target orders orphaned.
--   4. Currency mix-up (money() reconciliation): 12 Swiss CHF orders mislabeled as EUR without FX
--      conversion + 3 invalid 'EURO' currency strings rejected by is_valid_currency / TRY(money()).
--   5. Multivariate quantity x price anomalies (TABULAR ANOMALIES ... USING OUTLIER TREE):
--      7 orders corrupted by unit-of-measure / decimal-shift errors with clear explanations.

CREATE OR REPLACE MACRO _erp_u(i, k) AS (hash(i * 99991 + k * 7919) % 1000000) / 1000000.0;

-- ── 1. Legacy Customer Master (180 rows) ─────────────────────────────────────
CREATE OR REPLACE TABLE erp_customers_legacy AS
WITH base AS (
    SELECT i AS n,
           'CUST-' || (1000 + i)::VARCHAR AS customer_id,
           CASE
               WHEN i % 10 < 4 THEN 'DE'
               WHEN i % 10 < 6 THEN 'AT'
               WHEN i % 10 < 8 THEN 'CH'
               WHEN i % 10 = 8 THEN 'NL'
               ELSE 'FR'
           END AS country,
           CASE i % 3 WHEN 0 THEN 'OEM' WHEN 1 THEN 'Distributor' ELSE 'MRO' END AS segment
    FROM range(1, 181) r(i)
)
SELECT customer_id,
       ['AlpenTech', 'NordMetall', 'RheinAntrieb', 'IsarHydraulik', 'DonauWerk', 'HelvetiaPrecision',
        'ElbeSensorik', 'AmstelParts', 'LyonIndustrie', 'BavariaGuss'][1 + (n % 10)]
       || ' ' || (100 + n)::VARCHAR
       || CASE country WHEN 'CH' THEN ' AG' WHEN 'NL' THEN ' BV' WHEN 'FR' THEN ' SAS' ELSE ' GmbH' END AS company_name,
       country,
       segment,
       CASE country
           WHEN 'DE' THEN CASE WHEN n % 37 = 0 THEN 'DE999999999' WHEN n % 2 = 0 THEN 'DE136695976' ELSE 'DE111111125' END
           WHEN 'AT' THEN CASE WHEN n % 41 = 0 THEN 'ATU00000000' ELSE 'ATU13585627' END
           WHEN 'NL' THEN 'NL004495445B01'
           WHEN 'FR' THEN 'FR40303265045'
           ELSE NULL -- Switzerland outside EU VAT
       END AS vat_id,
       round(25000 + (n % 12) * 15000, 2)::DECIMAL(12, 2) AS credit_limit_eur,
       CASE segment WHEN 'OEM' THEN 60 WHEN 'Distributor' THEN 45 ELSE 30 END::INTEGER AS payment_terms_days,
       ['M. Lindner', 'S. Keller', 'T. Brandt', 'K. Novak', 'A. Moreau'][1 + (n % 5)] AS account_manager
FROM base
ORDER BY customer_id;

-- ── 2. Target Customer Master (174 rows — schema drift + 6 dropped customers)
CREATE OR REPLACE TABLE erp_customers_target AS
SELECT customer_id,
       company_name,
       country,
       CASE WHEN customer_id IN ('CUST-1012', 'CUST-1024', 'CUST-1036', 'CUST-1088') THEN 'OEM' ELSE segment END AS segment,
       vat_id,
       credit_limit_eur AS credit_cap_eur,                          -- Trap 1a: renamed column
       'NET' || payment_terms_days::VARCHAR AS payment_terms_days,  -- Trap 1b: INTEGER -> VARCHAR retype
       'synced' AS crm_sync_status                                  -- Trap 1c: added column (account_manager dropped!)
FROM erp_customers_legacy
WHERE customer_id NOT BETWEEN 'CUST-1041' AND 'CUST-1046'           -- Trap 3: 6 dropped customers -> orphan FKs
ORDER BY customer_id;

-- ── 3. Legacy Orders (450 rows, 30 days, tight product_group distributions) ─
CREATE OR REPLACE TABLE erp_orders_legacy AS
WITH raw_ord AS (
    SELECT i AS n,
           'ORD-' || (50000 + i)::VARCHAR AS order_id,
           DATE '2026-11-01' + ((i - 1) % 30)::INTEGER AS order_date,
           -- Deterministic assignment ensuring CUST-1041..CUST-1046 appear on 15 orders
           CASE
               WHEN i <= 15 THEN 'CUST-' || (1041 + ((i - 1) % 6))::VARCHAR
               ELSE 'CUST-' || (1001 + ((i * 7) % 180))::VARCHAR
           END AS customer_id,
           CASE i % 4
               WHEN 0 THEN 'fasteners'
               WHEN 1 THEN 'valves'
               WHEN 2 THEN 'pumps'
               ELSE 'sensors'
           END AS product_group
    FROM range(1, 451) r(i)
),
joined AS (
    SELECT o.*,
           c.country,
           CASE c.country WHEN 'CH' THEN 'CHF' ELSE 'EUR' END AS currency,
           CASE o.product_group
               WHEN 'fasteners' THEN 40 + (o.n * 11) % 60
               WHEN 'valves'    THEN 8  + (o.n * 7)  % 22
               WHEN 'pumps'     THEN 2  + (o.n * 5)  % 8
               ELSE                  10 + (o.n * 9)  % 30
           END::INTEGER AS quantity,
           round(CASE o.product_group
               WHEN 'fasteners' THEN 12.0  + (_erp_u(o.n, 3) - 0.5) * 4.0
               WHEN 'valves'    THEN 95.0  + (_erp_u(o.n, 3) - 0.5) * 18.0
               WHEN 'pumps'     THEN 480.0 + (_erp_u(o.n, 3) - 0.5) * 60.0
               ELSE                  65.0  + (_erp_u(o.n, 3) - 0.5) * 12.0
           END, 2) AS unit_price,
           round(0.02 + (o.n % 5) * 0.02, 2) AS discount_pct,
           (2 + (o.n % 6))::INTEGER AS shipping_days
    FROM raw_ord o
    JOIN erp_customers_legacy c USING (customer_id)
)
SELECT order_id,
       order_date,
       customer_id,
       country,
       product_group,
       quantity,
       unit_price,
       discount_pct,
       round(quantity * unit_price * (1.0 - discount_pct), 2) AS net_amount,
       currency,
       shipping_days
FROM joined
ORDER BY order_id;

-- ── 4. Target Orders (450 rows — planted cutover defects) ───────────────────
CREATE OR REPLACE TABLE erp_orders_target AS
WITH tagged AS (
    SELECT *,
           CASE
               WHEN order_id IN ('ORD-50080', 'ORD-50144', 'ORD-50208', 'ORD-50272', 'ORD-50336', 'ORD-50381', 'ORD-50425')
                   THEN 'outlier_decimal_shift'
               WHEN currency = 'CHF' AND right(order_id, 2)::INTEGER % 7 = 0
                   THEN 'currency_chf_to_eur'
               WHEN order_id IN ('ORD-50115', 'ORD-50230', 'ORD-50345')
                   THEN 'currency_invalid_euro'
               WHEN currency = 'EUR' AND country IN ('DE', 'AT') AND right(order_id, 3)::INTEGER BETWEEN 101 AND 265
                   THEN 'rounding_drift_1pct'
               WHEN right(order_id, 3)::INTEGER BETWEEN 20 AND 49
                   THEN 'ieee_float_dust'
               ELSE 'clean'
           END AS _defect_tag
    FROM erp_orders_legacy
)
SELECT order_id,
       order_date,
       customer_id,
       country,
       product_group,
       -- Trap 5: Multivariate unit-of-measure / decimal-shift outliers for OutlierTree
       CASE
           WHEN _defect_tag = 'outlier_decimal_shift' AND product_group = 'fasteners' THEN 2
           ELSE quantity
       END AS quantity,
       CASE
           WHEN _defect_tag = 'outlier_decimal_shift' THEN round(unit_price * 45.0, 2)
           ELSE unit_price
       END AS unit_price,
       discount_pct,
       CASE
           -- Trap 5: Extreme net_amount anomaly
           WHEN _defect_tag = 'outlier_decimal_shift' THEN round(unit_price * 45.0 * quantity * (1.0 - discount_pct), 2)
           -- Trap 2a: Silent 1% EUR rounding drift (MIG-02 ETL net/gross bug)
           WHEN _defect_tag = 'rounding_drift_1pct' THEN round(net_amount * 0.99, 2)
           -- Trap 2b: Harmless 1e-6 IEEE-754 float noise (ignored by float_tolerance := 0.001)
           WHEN _defect_tag = 'ieee_float_dust' THEN net_amount + 0.000001
           ELSE net_amount
       END AS net_amount,
       -- Trap 4: Currency mix-up (CHF relabeled EUR without FX conversion; 3 invalid 'EURO')
       CASE
           WHEN _defect_tag = 'currency_chf_to_eur' THEN 'EUR'
           WHEN _defect_tag = 'currency_invalid_euro' THEN 'EURO'
           ELSE currency
       END AS currency,
       shipping_days,
       CASE
           WHEN _defect_tag = 'rounding_drift_1pct' THEN 'MIG-02'
           WHEN _defect_tag IN ('currency_chf_to_eur', 'currency_invalid_euro') THEN 'MIG-03'
           ELSE 'MIG-01'
       END AS migrated_batch_id
FROM tagged
ORDER BY order_id;
