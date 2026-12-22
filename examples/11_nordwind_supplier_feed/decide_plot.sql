-- Nordwind Nightly Supplier Feed — Quality-Adaptive DECIDE PLOT Synthesis
-- Uses the latest anofox-decide shell (with DECIDE PLOT SQL) to synthesize verified
-- anofox-visualization ::ROLE chart SQL tailored to today's diagnosed failing dimension
-- (viz_focus = 'schema_drift' on 2026-10-15).
--
-- Run from examples/11_nordwind_supplier_feed/ after compute.sql:
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
--     /home/jr/Projects/datazoo/anofox-decide/build/release/duckdb -unsigned -bail < decide_plot.sql

SET current_dialect = 'decide';
SET anofox_decide_model = 'laya-multilingual';

-- Load the diagnosed focus from compute.sql and build a schema-drift diagnostic table
-- covering the columns that changed or went missing across the last 5 nightly deliveries.
CREATE OR REPLACE TABLE nw_today_decision AS
SELECT delivery_date, release_action, viz_focus, release_confidence
FROM read_csv('data/nw_decisions.csv')
WHERE delivery_date = DATE '2026-10-15';

CREATE OR REPLACE TABLE diag_schema_drift AS
SELECT column_name,
       round(100.0 * null_rate, 1) AS missing_pct
FROM read_csv('data/nw_fill.csv')
WHERE delivery_date = DATE '2026-10-15'
  AND column_name IN ('stock_qty', 'ean', 'stock_level', 'promo_flag', 'unit_price', 'sku')
ORDER BY missing_pct DESC, column_name;

COMMENT ON TABLE diag_schema_drift IS 'Column missing value percentage on 2026-10-15 breaking EDI supplier delivery';
COMMENT ON COLUMN diag_schema_drift.column_name IS 'Supplier feed column name';
COMMENT ON COLUMN diag_schema_drift.missing_pct IS 'Share of rows with missing or NULL values (percent)';

-- Synthesize verified ::ROLE chart SQL for the diagnosed failing dimension
CREATE OR REPLACE TABLE decide_plot_result AS
SELECT d.delivery_date,
       d.release_action,
       d.viz_focus AS diagnosed_focus,
       p.chart_type,
       p.encodings::VARCHAR AS encodings,
       p.title,
       p.status,
       round(p.confidence, 4) AS confidence,
       p.bind_ok,
       p.plot_sql
FROM nw_today_decision d
CROSS JOIN (
    DECIDE PLOT SQL 'Bar chart of missing_pct by column_name'
    FROM diag_schema_drift
    WITH (local_only = true, min_confidence = 0.50)
) p;

-- Verify bind_ok = true and persist the synthesized SQL artifact
SELECT delivery_date, diagnosed_focus, chart_type, encodings, title, status, confidence, bind_ok
FROM decide_plot_result;

SELECT plot_sql FROM decide_plot_result;

COPY decide_plot_result TO 'data/decide_plot_sql.csv' (HEADER, DELIMITER ',');
