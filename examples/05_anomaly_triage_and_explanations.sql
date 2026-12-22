-- ============================================================================
-- Example 05: Unsupervised Anomaly Triage & Human-Readable Explanations
-- ============================================================================
-- Domain:         Nordwind Supply Chain — parcel & freight shipment telemetry
-- Persona:        Operations Analyst triaging billing errors, weight spikes,
--                 and SLA breaches using Isolation Forest, DBSCAN & OutlierTree
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Offline Status: 100% offline — zero network, zero model downloads, zero libpostal
-- Run Command:    scripts/duckdb-dev.sh < examples/05_anomaly_triage_and_explanations.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET current_dialect = 'tabular';

-- ============================================================================
-- 0. Realistic Freight Shipment Dataset (240 rows, regular table)
-- ============================================================================
-- Two distinct operating regimes:
--   - 'standard' (ids 1..120):   weight 9-14 kg, freight 18-27 EUR, transit 3-5 days
--   - 'express'  (ids 121..240): weight 2-5 kg,  freight 56-70 EUR, transit 1-2 days
-- Four injected operational anomalies:
--   - shipment 42:  heavy cargo misclassified as parcel (185 kg, 390 EUR) -> global outlier
--   - shipment 108: corrupt negative freight credit (-45 EUR) -> global outlier
--   - shipment 175: 'express' parcel delayed 14 transit days -> multivariate & contextual outlier
--   - shipment 77:  'standard' parcel billed at 64 EUR (normal for express, outlier for standard!)
CREATE TABLE shipments AS
SELECT
    i AS shipment_id,
    CASE WHEN i <= 120 THEN 'standard' ELSE 'express' END AS service_tier,
    CASE
        WHEN i = 42  THEN 185.0
        WHEN i <= 120 THEN round(9.0 + (i % 6) * 1.0, 1)
        ELSE round(2.0 + (i % 4) * 1.0, 1)
    END AS weight_kg,
    CASE
        WHEN i = 42  THEN 390.0
        WHEN i = 108 THEN -45.0
        WHEN i = 77  THEN 64.0
        WHEN i <= 120 THEN round(18.0 + (i % 10) * 1.0, 2)
        ELSE round(56.0 + (i % 8) * 2.0, 2)
    END AS freight_cost,
    CASE
        WHEN i = 175 THEN 14
        WHEN i <= 120 THEN 3 + (i % 3)
        ELSE 1 + (i % 2)
    END AS transit_days
FROM range(1, 241) t(i);

-- ============================================================================
-- 1. Univariate Isolation Forest (Global Freight Cost Outliers)
-- ============================================================================
SELECT status, outlier_count, total_count, round(avg_value, 2) AS avg_freight, message
FROM (
    TABULAR ANOMALIES ON shipments (freight_cost)
    USING ISOLATION FOREST
    WITH (contamination := 0.01, output_mode := 'summary', seed := 42)
);

-- Row-level scores with BY shipment_id pass-through (notice shipment 77 looks
-- ordinary globally because 64 EUR sits right inside the express price band!)
SELECT shipment_id, value AS freight_cost, round(anomaly_score, 3) AS score, is_anomaly
FROM (
    TABULAR ANOMALIES ON shipments (freight_cost)
    USING ISOLATION FOREST
    BY shipment_id
    WITH (contamination := 0.01, output_mode := 'scores', seed := 42)
)
ORDER BY anomaly_score DESC, shipment_id
LIMIT 6;

-- ============================================================================
-- 2. Multivariate Isolation Forest (Mixed Categorical + Numeric Features)
-- ============================================================================
SELECT status, outlier_count, total_count, n_columns, message
FROM (
    TABULAR ANOMALIES ON shipments (service_tier, weight_kg, freight_cost, transit_days)
    USING ISOLATION FOREST
    WITH (contamination := 0.02, output_mode := 'summary', seed := 42)
);

-- Joins directly back to shipments on shipment_id (catches 42, 108, 175, and 77)
SELECT
    s.shipment_id,
    s.service_tier,
    s.weight_kg,
    s.freight_cost,
    s.transit_days,
    round(a.anomaly_score, 3) AS mv_score,
    a.is_anomaly
FROM (
    TABULAR ANOMALIES ON shipments (service_tier, weight_kg, freight_cost, transit_days)
    USING ISOLATION FOREST
    BY shipment_id
    WITH (contamination := 0.02, output_mode := 'scores', seed := 42)
) a
JOIN shipments s USING (shipment_id)
WHERE a.is_anomaly
ORDER BY a.anomaly_score DESC, s.shipment_id;

-- ============================================================================
-- 3. Density-Based Anomaly Detection (Univariate & Multivariate DBSCAN)
-- ============================================================================
-- Univariate DBSCAN separates the two tariff clusters (standard vs express)
-- and flags isolated points as NOISE (cluster_id = -1)
SELECT status, cluster_count, noise_count, total_count, largest_cluster_size, message
FROM (
    TABULAR ANOMALIES ON shipments (freight_cost)
    USING DBSCAN
    WITH (eps := 8.0, min_pts := 5, output_mode := 'summary')
);

-- Multivariate DBSCAN over (weight_kg, freight_cost, transit_days)
SELECT
    s.shipment_id,
    s.service_tier,
    s.weight_kg,
    s.freight_cost,
    s.transit_days,
    d.cluster_id,
    d.point_type,
    d.neighbor_count
FROM (
    TABULAR ANOMALIES ON shipments (weight_kg, freight_cost, transit_days)
    USING DBSCAN
    BY shipment_id
    WITH (eps := 8.0, min_pts := 5, output_mode := 'clusters')
) d
JOIN shipments s USING (shipment_id)
WHERE d.is_anomaly
ORDER BY s.shipment_id;

-- ============================================================================
-- 4. Contextual Outliers with Human-Readable Explanations (OUTLIER TREE)
-- ============================================================================
SELECT status, total_rows, outlier_count, columns_analyzed, clusters_evaluated, message
FROM (
    TABULAR ANOMALIES ON shipments (service_tier, weight_kg, freight_cost, transit_days)
    USING OUTLIER TREE
    WITH (output_mode := 'summary')
);

-- Row-level outlier explanations: see WHY shipment 77 (standard @ 69 EUR) and
-- shipment 175 (express @ 14 transit days) are flagged inside their peer group!
SELECT
    shipment_id,
    column_name,
    outlier_value,
    round(cluster_median, 2) AS group_median,
    round(z_score, 2)        AS robust_z,
    conditions,
    explanation
FROM (
    TABULAR ANOMALIES ON shipments (service_tier, weight_kg, freight_cost, transit_days)
    USING OUTLIER TREE
    BY shipment_id
    WITH (output_mode := 'outliers')
)
ORDER BY shipment_id, column_name;

-- ============================================================================
-- 5. Unified Analyst Triage Queue (Combine All 3 Detectors by shipment_id)
-- ============================================================================
WITH if_mv AS (
    TABULAR ANOMALIES ON shipments (service_tier, weight_kg, freight_cost, transit_days)
    USING ISOLATION FOREST
    BY shipment_id
    WITH (contamination := 0.02, output_mode := 'scores', seed := 42)
),
db_mv AS (
    TABULAR ANOMALIES ON shipments (weight_kg, freight_cost, transit_days)
    USING DBSCAN
    BY shipment_id
    WITH (eps := 8.0, min_pts := 5, output_mode := 'clusters')
),
ot AS (
    SELECT
        shipment_id,
        string_agg(explanation, ' | ' ORDER BY column_name) AS explanations
    FROM (
        TABULAR ANOMALIES ON shipments (service_tier, weight_kg, freight_cost, transit_days)
        USING OUTLIER TREE
        BY shipment_id
        WITH (output_mode := 'outliers')
    )
    GROUP BY shipment_id
)
SELECT
    s.shipment_id,
    s.service_tier,
    s.weight_kg,
    s.freight_cost,
    s.transit_days,
    round(if_mv.anomaly_score, 3)           AS if_score,
    db_mv.point_type                        AS dbscan_type,
    ot.explanations IS NOT NULL             AS has_tree_explanation,
    coalesce(ot.explanations, '(no contextual rule triggered)') AS explanation
FROM shipments s
JOIN if_mv USING (shipment_id)
JOIN db_mv USING (shipment_id)
LEFT JOIN ot USING (shipment_id)
WHERE if_mv.is_anomaly OR db_mv.is_anomaly OR ot.explanations IS NOT NULL
ORDER BY has_tree_explanation DESC, if_score DESC, s.shipment_id;
