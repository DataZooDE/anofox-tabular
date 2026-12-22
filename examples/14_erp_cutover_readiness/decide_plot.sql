-- examples/14_erp_cutover_readiness/decide_plot.sql
-- Synthesize verified ::ROLE chart SQL for the blocking ERP migration defect using
-- anofox-decide's DuckDB 2.0 PEG `DECIDE PLOT SQL` statement (`local_only = true`).
--
-- Prerequisites: run compute.sql first so data/defect_exposure.csv exists.
-- Run from examples/14_erp_cutover_readiness/ with the latest anofox-decide shell:
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 \
--     /home/jr/Projects/datazoo/anofox-decide/build/release/duckdb -unsigned -bail -c ".read decide_plot.sql"

SET current_dialect = 'decide';
SET anofox_decide_model = 'laya-multilingual';

CREATE OR REPLACE TABLE erp_defect_totals AS
SELECT defect_area,
       round(sum(eur_exposure), 2)::DOUBLE AS eur_exposure
FROM read_csv('data/defect_exposure.csv')
GROUP BY defect_area
ORDER BY eur_exposure DESC;

COMMENT ON TABLE erp_defect_totals IS 'Total blocking ERP cutover financial exposure in EUR by migration defect area';
COMMENT ON COLUMN erp_defect_totals.defect_area IS 'Root-cause migration defect blocking weekend ERP switchover';
COMMENT ON COLUMN erp_defect_totals.eur_exposure IS 'Total financial exposure in EUR';

-- Synthesize targeted ::ROLE chart SQL for the blocking financial exposure breakdown
CREATE OR REPLACE TABLE _decide_plot_out AS
SELECT chart_type,
       encodings::VARCHAR AS encodings,
       title,
       status,
       round(confidence, 4) AS confidence,
       bind_ok,
       plot_sql
FROM (
    DECIDE PLOT SQL 'Bar chart of financial exposure in EUR by blocking migration defect'
    FROM erp_defect_totals
    WITH (local_only = true, min_confidence = 0.50)
);

-- Fail loudly if generated ::ROLE SQL failed DuckDB bind verification
SELECT CASE
           WHEN NOT (SELECT bool_and(bind_ok) FROM _decide_plot_out)
           THEN error('DECIDE PLOT SQL failed bind_ok verification')
           ELSE 'DECIDE PLOT SQL verified: bind_ok = true'
       END AS verification_status;

SELECT chart_type, encodings, title, status, confidence, bind_ok
FROM _decide_plot_out;

COPY _decide_plot_out TO 'data/decide_plot_sql.csv' (HEADER, DELIMITER ',');
