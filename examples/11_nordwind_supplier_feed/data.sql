-- Nordwind Wholesaler Nightly Supplier Feed — deterministic synthetic dataset
-- 35 nightly deliveries (2026-09-11 .. 2026-10-15), ~120 SKUs per delivery (~4,100 rows)
-- Planted enterprise data incidents:
--   2026-09-18 (d=7)       : Cut-off upload (only 52 SKUs delivered, -56% volume drop)
--   2026-09-23 (d=12)      : EDI retry appended 14 duplicate SKUs
--   2026-09-27..28 (d=16-17): Audio category quoted in USD instead of EUR
--   2026-10-01 (d=20)      : Late file arrival at 07:35 (SLA 06:00, warning only)
--   2026-10-05..06 (d=24-25): Kitchen prices exported in cents (x100)
--   2026-10-10 (d=29)      : Stale re-send of 2026-10-09 file (prices 32 h old, 0 changes)
--   2026-10-15 (d=34, today): Breaking EDI export — stock_qty renamed to stock_level,
--                             new promo_flag column, ~8.3% blank EANs, 5 decimal-drop
--                             price spikes (x100), and late arrival (08:52).

CREATE OR REPLACE MACRO nw_unif(a, b, c) AS
    ((hash(md5(concat_ws('|', a, b, c))) >> 11)::DOUBLE + 0.5) / 9007199254740992.0;

-- 126 SKUs across 8 home-and-garden categories with valid EAN-13 check digits
CREATE OR REPLACE TABLE nw_catalogue AS
WITH cats(cat, k, base_eur) AS (VALUES
    ('Kitchen',  1, 26.0),
    ('Audio',    2, 74.0),
    ('Lighting', 3, 34.0),
    ('Garden',   4, 42.0),
    ('Tools',    5, 52.0),
    ('Bathroom', 6, 31.0),
    ('Office',   7, 17.0),
    ('Toys',     8, 21.0)
),
raw_skus AS (
    SELECT i AS sku_no,
           c.cat,
           c.base_eur,
           '40' || lpad((2145678 + i * 7919 % 8000000)::VARCHAR, 10, '0') AS ean12
    FROM range(1, 127) t(i)
    JOIN cats c ON c.k = 1 + ((i - 1) % 8)
)
SELECT sku_no,
       'NW-' || lpad(sku_no::VARCHAR, 4, '0') AS sku,
       ean12 || ((10 - (list_sum([
           (ascii(ean12[p]) - 48) * CASE WHEN p % 2 = 0 THEN 3 ELSE 1 END
           FOR p IN range(1, 13)
       ]) % 10)) % 10)::VARCHAR AS ean,
       cat AS category,
       cat || ' SKU ' || lpad(sku_no::VARCHAR, 3, '0') AS product_name,
       round(base_eur * exp(0.45 * (nw_unif('sku', sku_no, 'p1') - 0.5)
                          + 0.25 * (nw_unif('sku', sku_no, 'p2') - 0.5)), 2) AS base_price,
       CASE WHEN sku_no BETWEEN 121 AND 123 THEN 10 ELSE 0 END AS first_day,
       CASE WHEN sku_no BETWEEN 124 AND 126 THEN 22 ELSE 34 END AS last_day
FROM raw_skus;

-- Staging table stacking all 35 nightly files by column name (UNION BY NAME semantics:
-- columns absent from a nightly export appear as NULL for that delivery).
CREATE OR REPLACE TABLE nw_feed AS
WITH days AS (
    SELECT d,
           DATE '2026-09-11' + d::INTEGER AS delivery_date,
           CASE WHEN d = 29 THEN 28 ELSE d END AS src_d  -- 10 Oct re-sends 9 Oct
    FROM range(0, 35) t(d)
),
daily_moves AS (
    SELECT k.sku_no,
           dd.d,
           sum(
               CASE WHEN nw_unif('mv', k.sku_no, dd2.d) < 0.045
                    THEN ln(1 + 0.22 * nw_unif('mvs', k.sku_no, dd2.d) - 0.10)
                    ELSE 0.0 END
           ) AS log_move
    FROM nw_catalogue k,
         range(0, 35) dd(d),
         range(0, 35) dd2(d)
    WHERE dd2.d <= dd.d
    GROUP BY ALL
),
active_rows AS (
    SELECT dy.d,
           dy.delivery_date,
           dy.src_d,
           k.sku_no,
           k.sku,
           k.ean,
           k.category,
           k.product_name,
           k.base_price,
           m.log_move
    FROM days dy
    JOIN nw_catalogue k ON dy.src_d BETWEEN k.first_day AND k.last_day
    JOIN daily_moves m ON m.sku_no = k.sku_no AND m.d = dy.src_d
    WHERE NOT (dy.d = 7 AND k.sku_no > 52)  -- 18 Sep: cut-off file (52 SKUs)
),
priced AS (
    SELECT r.d,
           r.delivery_date,
           r.sku_no,
           r.sku,
           r.ean,
           r.category,
           r.product_name,
           round(
               r.base_price * exp(r.log_move)
               * CASE
                     -- 5-6 Oct: Kitchen prices exported in cents (x100)
                     WHEN r.category = 'Kitchen' AND r.d IN (24, 25) AND r.sku_no % 3 = 0 THEN 100.0
                     -- 15 Oct (today): 5 SKUs lose their decimal point (x100)
                     WHEN r.d = 34 AND r.sku_no IN (9, 27, 51, 78, 104) THEN 100.0
                     ELSE 1.0
                 END,
               2
           ) AS unit_price,
           -- 27-28 Sep: half of Audio range quoted in USD
           CASE WHEN r.category = 'Audio' AND r.d IN (16, 17) AND r.sku_no % 2 = 0
                THEN 'USD' ELSE 'EUR' END AS currency,
           greatest(
               0,
               round(95 * nw_unif('stk', r.sku_no, 'lvl')
                   + 25 * sin(r.src_d / 4.0 + r.sku_no)
                   - 20 * nw_unif('stk', r.sku_no, r.src_d))
           )::INTEGER AS stock_val,
           -- Price list timestamp: normally 22:00 the previous evening (8 h old at 06:00).
           -- On 10 Oct (re-send of 9 Oct), it is 32 h old at 06:00 -> breaches 30 h freshness.
           (DATE '2026-09-11' + r.src_d::INTEGER - 1)::TIMESTAMP + INTERVAL 22 HOUR AS price_valid_from,
           CASE r.d
               WHEN 20 THEN TIMESTAMP '2026-10-01 07:35:00'  -- late arrival (warning only)
               WHEN 34 THEN TIMESTAMP '2026-10-15 08:52:00'  -- today's breaking export, also late
               ELSE r.delivery_date::TIMESTAMP + INTERVAL 5 HOUR
                    + to_minutes(floor(8 + 34 * nw_unif('arr', r.d, 'm'))::BIGINT)
           END AS received_at
    FROM active_rows r
)
SELECT delivery_date,
       received_at,
       sku,
       CASE
           -- Today: 10 SKUs (~8.1%) arrive with blank EANs
           WHEN d = 34 AND sku_no IN (4, 15, 29, 41, 56, 68, 82, 95, 108, 119) THEN NULL
           -- Stray truncated EAN on today's file
           WHEN d = 34 AND sku_no IN (12, 64) THEN left(ean, 12)
           ELSE ean
       END AS ean,
       product_name,
       category,
       unit_price,
       currency,
       -- Breaking schema change on 15 Oct: stock_qty dropped, stock_level + promo_flag added
       CASE WHEN d = 34 THEN NULL ELSE stock_val END AS stock_qty,
       CASE WHEN d = 34 THEN stock_val ELSE NULL END AS stock_level,
       CASE WHEN d = 34 THEN nw_unif('promo', sku_no, d) < 0.12 ELSE NULL END AS promo_flag,
       price_valid_from
FROM priced
UNION ALL
-- 23 Sep (d=12): EDI retry appended 14 SKUs a second time
SELECT delivery_date,
       received_at,
       sku,
       ean,
       product_name,
       category,
       unit_price,
       currency,
       stock_val AS stock_qty,
       NULL::INTEGER AS stock_level,
       NULL::BOOLEAN AS promo_flag,
       price_valid_from
FROM priced
WHERE d = 12 AND sku_no <= 14;

-- Standalone raw snapshots of yesterday's vs today's file with their actual physical columns
-- (inputs for TABULAR DIFF SCHEMA, TABULAR PROFILE, and ON VIOLATION QUARANTINE).
CREATE OR REPLACE TABLE nw_yesterday AS
SELECT delivery_date, received_at, sku, ean, product_name, category,
       unit_price, currency, stock_qty, price_valid_from
FROM nw_feed
WHERE delivery_date = DATE '2026-10-14';

CREATE OR REPLACE TABLE nw_today AS
SELECT delivery_date, received_at, sku, ean, product_name, category,
       unit_price, currency, stock_level, promo_flag, price_valid_from
FROM nw_feed
WHERE delivery_date = DATE '2026-10-15';
