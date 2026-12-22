-- Example 15: Procurement & Supply Chain Lead
-- "Which suppliers are drifting — and what do their PO notes hide?"
--
-- Pipeline:
--   1. anofox-tabular (DuckDB 2.0 PEG 'tabular' dialect):
--        - TABULAR VALIDATE VAT / PARSE VAT (offline checksum verification)
--        - TABULAR CHECK EVENTS (metric_anomaly_iqr_events + rolling_values_in_set_events)
--        - TABULAR ANOMALIES ... USING DBSCAN & OUTLIER TREE (multivariate drift + price spikes)
--        - TABULAR MAP ... TO CATALOGUE (Granite 278M + numbers := true)
--        - TABULAR EXTRACT SQL (auditable DuckDB 1.5.6-portable span extraction SQL)
--        - money() exact DECIMAL(18,3) line totals & overcharge exposure
--   2. anofox-decide (local laya-multilingual, local_only := true):
--        - Classifies exception PO notes into root causes & calibrated probability distributions
--        - Recommends procurement actions (QUALIFY_SECOND_SOURCE, DISPUTE_INVOICE, RAISE_SAFETY_STOCK, AUTO_APPROVE)
--        - Adapts viz_focus (lead_time_drift, price_outlier, spec_mismatch) per supplier & portfolio
--   3. anofox-visualization:
--        - Direct contract SVGs: charts/events.svg (anofox_plot_events) & charts/decision_dist.svg (anofox_plot_distribution)
--        - Compact CSV exports to data/*.csv for the offline quality-adaptive dashboard.sql
--
-- Run from examples/15_procurement_po_notes_and_drift/:
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 duckdb -unsigned -bail -c ".read compute.sql"

LOAD anofox_tabular;
LOAD anofox_decide;
LOAD anofox_visualization;

SET anofox_tab_trace_level = 'warn';
SET anofox_decide_model = 'laya-multilingual';
SET anofox_decide_allow_remote = false;
SET current_dialect = 'tabular';

.read data.sql

-- ---------------------------------------------------------------------------
-- 1. Supplier VAT Compliance (offline check-digit validation via PEG)
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE supplier_vat_audit AS
SELECT
    supplier_id,
    supplier_name,
    country,
    vat_id,
    category_name,
    promised_days,
    contract_price,
    TABULAR VALIDATE VAT vat_id VIA checksum AS vat_valid,
    (TABULAR PARSE VAT vat_id).country       AS vat_country_parsed
FROM suppliers
ORDER BY supplier_id;

-- ---------------------------------------------------------------------------
-- 2. Time-Aware Drift Events (TABULAR CHECK EVENTS -> contract 'events' schema)
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE rheinguss_daily_lt AS
SELECT
    receipt_date,
    round(avg(lead_time_days), 2) AS avg_lead_time_days
FROM po_lines
WHERE supplier_id = 'SUP-02'
GROUP BY receipt_date
ORDER BY receipt_date;

CREATE OR REPLACE TABLE po_events AS
SELECT
    ds,
    kind,
    label,
    severity,
    round(value, 3) AS value,
    round(threshold, 3) AS threshold,
    'SUP-02 RheinGuss lead_time_days' AS series
FROM (
    TABULAR CHECK EVENTS ON rheinguss_daily_lt (
        METRIC_ANOMALY_IQR(receipt_date, avg_lead_time_days) (
            window_days := 42,
            k := 1.5,
            mode := 'upper',
            start_date := '2026-03-01',
            end_date := '2026-06-28'
        )
    )
)
UNION ALL
SELECT
    ds,
    kind,
    label,
    severity,
    round(value, 3) AS value,
    round(threshold, 3) AS threshold,
    'All POs line_status in {received, closed}' AS series
FROM (
    TABULAR CHECK EVENTS ON po_lines (
        ROLLING_VALUES(receipt_date, line_status) >= 0.95 (
            window_days := 14,
            allowed_values := ['received', 'closed'],
            start_date := '2026-03-01',
            end_date := '2026-06-28'
        )
    )
)
ORDER BY ds, series;

-- ---------------------------------------------------------------------------
-- 3. Multivariate Anomaly Detection: DBSCAN + OutlierTree (via PEG)
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE po_anomaly_features AS
SELECT
    po_id,
    round((lead_time_days - promised_days) / 2.0, 4) AS lead_time_z,
    round(unit_price_eur / contract_price_eur, 4)     AS price_ratio
FROM po_lines;

CREATE OR REPLACE TABLE po_dbscan AS
SELECT
    po_id,
    cluster_id AS dbscan_cluster,
    point_type AS dbscan_type,
    is_anomaly AS dbscan_is_noise
FROM (
    TABULAR ANOMALIES ON po_anomaly_features (lead_time_z, price_ratio)
    USING DBSCAN
    BY po_id
    WITH (eps := 0.35, min_pts := 5, output_mode := 'clusters')
);

CREATE OR REPLACE TABLE po_outlier_input AS
SELECT
    po_id,
    supplier_name,
    category_name,
    lead_time_days,
    unit_price_eur
FROM po_lines;

CREATE OR REPLACE TABLE po_outlier_tree AS
SELECT
    po_id,
    column_name  AS outlier_column,
    round(z_score, 2) AS outlier_z_score,
    explanation  AS outlier_explanation
FROM (
    TABULAR ANOMALIES ON po_outlier_input (supplier_name, category_name, lead_time_days, unit_price_eur)
    USING OUTLIER TREE
    BY po_id
    WITH (
        output_mode := 'outliers',
        min_size_numeric := 15,
        min_size_categ := 20,
        z_norm := 2.2,
        z_outlier := 3.5
    )
)
QUALIFY row_number() OVER (PARTITION BY po_id ORDER BY abs(z_score) DESC) = 1;

-- ---------------------------------------------------------------------------
-- 4. Local Catalogue Mapping (Granite 278M + numbers := true) & EXTRACT SQL
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TEMP TABLE po_unique_items AS
SELECT DISTINCT item_text FROM po_lines ORDER BY item_text;

CREATE OR REPLACE TABLE po_catalogue_map AS
SELECT
    item_text,
    match_id   AS mapped_catalogue_id,
    match_text AS mapped_canonical_desc,
    round(match_score, 4) AS map_score,
    (match_id IS NOT NULL) AS catalogue_matched
FROM (
    TABULAR MAP item_text FROM po_unique_items
    TO CATALOGUE po_catalogue (catalogue_id, canonical_desc)
    WITH (min_score := 0.55, numbers := true)
);

-- Capture the auditable, DuckDB 1.5.6-portable lowered span-extraction SQL
-- (remove SQL keyword to execute live when gliner2-multi-v1 weights are downloaded)
CREATE OR REPLACE TABLE extract_sql_audit AS
SELECT
    'TABULAR EXTRACT (quantity, unit, item_spec, lead_time_days, unit_price) FROM po_lines.po_note WITH (threshold := 0.5)' AS peg_statement,
    sql AS lowered_portable_sql
FROM (
    TABULAR EXTRACT SQL (quantity, unit, item_spec, lead_time_days, unit_price)
    FROM po_lines.po_note
    WITH (threshold := 0.5)
);

-- ---------------------------------------------------------------------------
-- 5. Exact Currency Money Arithmetic + Unified Enriched PO Table
-- ---------------------------------------------------------------------------
CREATE OR REPLACE TABLE po_lines_enriched AS
SELECT
    p.po_id,
    p.supplier_id,
    p.supplier_name,
    p.country,
    p.vat_id,
    v.vat_valid,
    p.category_name,
    p.order_date,
    p.receipt_date,
    strftime(p.receipt_date, '%Y-%m') AS receipt_month,
    CASE WHEN p.receipt_date < DATE '2026-04-01' THEN 'Q1 2026' ELSE 'Q2 2026' END AS quarter,
    p.promised_days,
    p.lead_time_days,
    p.days_late,
    p.qty,
    p.unit_price_eur,
    p.contract_price_eur,
    round(p.unit_price_eur / p.contract_price_eur, 2) AS price_ratio,
    -- Exact DECIMAL(18,3) money calculations
    CAST(money_amount(money_multiply(money(p.unit_price_eur, p.currency), p.qty)) AS DOUBLE) AS line_total_eur,
    money_format(money_multiply(money(p.unit_price_eur, p.currency), p.qty), 'symbol') AS line_total_fmt,
    greatest(
        0.0,
        CAST(money_amount(money_multiply(money_subtract(money(p.unit_price_eur, p.currency), money(p.contract_price_eur, p.currency)), p.qty)) AS DOUBLE)
    ) AS overcharge_eur,
    p.line_status,
    p.item_text,
    m.mapped_catalogue_id,
    coalesce(m.map_score, 0.0) AS map_score,
    (m.mapped_catalogue_id = p.expected_cat_id) AS spec_ok,
    d.dbscan_type,
    d.dbscan_is_noise,
    (o.po_id IS NOT NULL) AS outlier_tree_flagged,
    coalesce(o.outlier_column, '') AS outlier_column,
    coalesce(o.outlier_z_score, 0.0) AS outlier_z_score,
    coalesce(o.outlier_explanation, '') AS outlier_explanation,
    CASE
        WHEN o.po_id IS NOT NULL AND d.dbscan_is_noise THEN 'OutlierTree + DBSCAN'
        WHEN o.po_id IS NOT NULL THEN 'OutlierTree'
        WHEN d.dbscan_is_noise THEN 'DBSCAN Noise'
        WHEN p.days_late >= 4.0 THEN 'Lead-Time Drift'
        WHEN coalesce(m.mapped_catalogue_id, '') <> p.expected_cat_id THEN 'Spec Mismatch'
        ELSE 'Normal'
    END AS anomaly_flag,
    (
        p.days_late >= 4.0
        OR p.unit_price_eur / p.contract_price_eur >= 1.5
        OR p.line_status NOT IN ('received', 'closed')
        OR coalesce(m.mapped_catalogue_id, '') <> p.expected_cat_id
        OR o.po_id IS NOT NULL
        OR d.dbscan_is_noise
    ) AS is_flagged,
    p.po_note
FROM po_lines p
JOIN supplier_vat_audit v USING (supplier_id)
LEFT JOIN po_catalogue_map m USING (item_text)
LEFT JOIN po_dbscan d USING (po_id)
LEFT JOIN po_outlier_tree o USING (po_id)
ORDER BY p.order_date, p.po_id;

-- ---------------------------------------------------------------------------
-- 6. anofox-decide (local laya-multilingual): Root Cause, Action & viz_focus
-- ---------------------------------------------------------------------------
-- Step 6a: Classify root cause & full calibrated probability distribution directly from bilingual PO notes
CREATE OR REPLACE TABLE po_cause_raw AS
WITH flagged AS (
    SELECT
        po_id,
        supplier_id,
        supplier_name,
        po_note,
        -- Strip numeric pricing header so NLI reads the actual operational remark cleanly
        trim(split_part(po_note, '—', 2)) AS remark_text
    FROM po_lines_enriched
    WHERE is_flagged
)
SELECT
    f.po_id,
    f.supplier_id,
    f.supplier_name,
    f.remark_text,
    u.*
FROM flagged f,
LATERAL (
    SELECT unnest(decide_answers(
        f.remark_text,
        '[
            {"id": "exception_cause", "kind": "choice",
             "instruction": "What caused this procurement exception?",
             "options": [
                 "FORCE_MAJEURE: weather storm, port closure, or rail freight strike",
                 "CAPACITY_SHORTAGE: factory furnace relining, plant line outage, or production capacity bottleneck",
                 "PRICE_DISPUTE: unapproved surcharge or contested price hike on invoice",
                 "DATA_ENTRY_ERROR: clerical typing mistake, decimal shift, or wrong SKU entry"
             ]}
        ]',
        model := 'laya-multilingual'
    ), recursive := true)
) u;

-- Step 6b: Policy-grounded procurement remediation decision via anofox-decide
CREATE OR REPLACE TABLE po_decide_raw AS
WITH with_cause AS (
    SELECT
        po_id,
        supplier_id,
        supplier_name,
        remark_text,
        split_part(choice, ':', 1) AS exception_cause,
        probability AS cause_confidence,
        distribution AS cause_distribution
    FROM po_cause_raw
    WHERE question_id = 'exception_cause'
),
policy_ctx AS (
    SELECT
        *,
        'Classified root cause: ' || exception_cause || '. ' ||
        CASE exception_cause
            WHEN 'CAPACITY_SHORTAGE' THEN 'Structural plant capacity outage causing sustained lead-time drift; procurement policy requires qualifying a second backup supplier.'
            WHEN 'FORCE_MAJEURE'     THEN 'Temporary external weather storm or rail freight strike; procurement policy requires raising safety stock buffer.'
            WHEN 'PRICE_DISPUTE'     THEN 'Unapproved alloy surcharge billed above frame contract; procurement policy requires blocking payment and disputing the invoice.'
            ELSE                          'Clerical ERP data-entry typing error with credit note or SKU re-map; procurement policy clears via auto-approve.'
        END || ' Remark: ' || remark_text AS action_context
    FROM with_cause
)
SELECT
    p.po_id,
    p.supplier_id,
    p.supplier_name,
    p.exception_cause,
    round(p.cause_confidence, 4) AS cause_confidence,
    p.cause_distribution,
    split_part(u.choice, ':', 1) AS recommended_action,
    round(u.probability, 4) AS action_confidence
FROM policy_ctx p,
LATERAL (
    SELECT unnest(decide_answers(
        p.action_context,
        '[
            {"id": "recommended_action", "kind": "choice",
             "instruction": "Which procurement remediation action does company policy prescribe?",
             "options": [
                 "QUALIFY_SECOND_SOURCE: qualify an alternate backup supplier for structural plant capacity shortage",
                 "RAISE_SAFETY_STOCK: increase safety stock buffer to absorb temporary external weather or transit strikes",
                 "DISPUTE_INVOICE: block invoice payment and raise a commercial surcharge dispute with the vendor",
                 "AUTO_APPROVE: clear an isolated clerical ERP typing mistake or re-mapped code automatically"
             ]}
        ]',
        model := 'laya-multilingual'
    ), recursive := true)
) u
WHERE u.question_id = 'recommended_action';

CREATE OR REPLACE TABLE po_decisions AS
SELECT
    e.po_id,
    e.supplier_id,
    e.supplier_name,
    e.vat_id,
    e.vat_valid,
    e.order_date,
    e.receipt_date,
    e.promised_days,
    e.lead_time_days,
    e.days_late,
    e.qty,
    e.unit_price_eur,
    e.contract_price_eur,
    e.price_ratio,
    round(e.line_total_eur, 2) AS line_total_eur,
    round(e.overcharge_eur, 2) AS overcharge_eur,
    e.line_status,
    e.anomaly_flag,
    e.spec_ok,
    e.map_score,
    e.outlier_z_score,
    e.outlier_explanation,
    r.exception_cause,
    r.cause_confidence,
    r.recommended_action,
    r.action_confidence,
    e.po_note
FROM po_lines_enriched e
JOIN po_decide_raw r USING (po_id)
ORDER BY
    CASE r.recommended_action
        WHEN 'QUALIFY_SECOND_SOURCE' THEN 1
        WHEN 'DISPUTE_INVOICE'       THEN 2
        WHEN 'RAISE_SAFETY_STOCK'    THEN 3
        ELSE 4
    END,
    overcharge_eur DESC,
    e.days_late DESC,
    e.po_id;

-- Aggregated calibrated probability distribution by supplier for anofox_plot_distribution
CREATE OR REPLACE TABLE decision_distribution AS
WITH entries AS (
    SELECT
        r.supplier_name AS id,
        split_part(e.key, ':', 1) AS option,
        e.value AS prob
    FROM po_decide_raw r,
         unnest(map_entries(r.cause_distribution)) AS u(e)
)
SELECT
    id,
    option,
    round(avg(prob), 4) AS probability
FROM entries
GROUP BY id, option
ORDER BY id, option;

-- Per-supplier summary + anofox-decide adaptive viz_focus
CREATE OR REPLACE TABLE supplier_summary AS
WITH stats AS (
    SELECT
        e.supplier_id,
        e.supplier_name,
        e.country,
        e.vat_id,
        e.vat_valid,
        e.category_name,
        e.promised_days,
        count(*) AS po_lines,
        round(avg(e.lead_time_days) FILTER (WHERE e.quarter = 'Q1 2026'), 1) AS q1_mean_lt,
        round(avg(e.lead_time_days) FILTER (WHERE e.quarter = 'Q2 2026'), 1) AS q2_mean_lt,
        round(avg(e.lead_time_days), 1) AS mean_lt,
        round(quantile_cont(e.lead_time_days, 0.9), 1) AS p90_lt,
        round(100.0 * avg((e.days_late <= 1.0)::INTEGER), 1) AS on_time_pct,
        round(sum(e.line_total_eur), 2) AS total_spend_eur,
        round(sum(e.overcharge_eur), 2) AS total_overcharge_eur,
        count(*) FILTER (WHERE e.is_flagged) AS flagged_lines,
        count(*) FILTER (WHERE e.dbscan_is_noise) AS dbscan_noise_lines,
        count(*) FILTER (WHERE e.outlier_tree_flagged) AS outlier_tree_lines,
        count(*) FILTER (WHERE NOT e.spec_ok) AS spec_mismatch_lines,
        round(100.0 * avg(e.spec_ok::INTEGER), 1) AS catalogue_match_pct
    FROM po_lines_enriched e
    GROUP BY ALL
),
top_dec AS (
    SELECT
        supplier_id,
        mode(exception_cause) AS dominant_cause,
        mode(recommended_action) AS top_action,
        round(avg(action_confidence), 3) AS avg_action_conf
    FROM po_decisions
    GROUP BY supplier_id
),
with_ctx AS (
    SELECT
        s.*,
        coalesce(td.dominant_cause, 'NONE') AS dominant_cause,
        coalesce(td.top_action, 'AUTO_APPROVE') AS recommended_action,
        coalesce(td.avg_action_conf, 0.95) AS action_confidence,
        'Supplier ' || s.supplier_name || ': ' ||
        CASE
            WHEN s.q2_mean_lt - s.q1_mean_lt >= 3.0 THEN
                'Severe lead-time drift from ' || s.q1_mean_lt::VARCHAR || 'd in Q1 to ' || s.q2_mean_lt::VARCHAR || 'd in Q2 due to furnace relining.'
            WHEN s.spec_mismatch_lines > 0 OR NOT s.vat_valid THEN
                'Off-spec wrong dimensions (' || s.spec_mismatch_lines::VARCHAR || ' unmapped catalogue mismatches) and invalid VAT ID master data.'
            WHEN s.total_overcharge_eur > 5000 THEN
                'Severe unit-price spike and invoice overcharge of EUR ' || s.total_overcharge_eur::VARCHAR || ' flagged by OutlierTree.'
            ELSE
                'Transit lead-time variance (' || s.on_time_pct::VARCHAR || '% on time) from temporary external disruptions.'
        END AS focus_ctx
    FROM stats s
    LEFT JOIN top_dec td USING (supplier_id)
)
SELECT
    supplier_id,
    supplier_name,
    country,
    vat_id,
    vat_valid,
    category_name,
    promised_days,
    po_lines,
    q1_mean_lt,
    q2_mean_lt,
    round(q2_mean_lt - q1_mean_lt, 1) AS lt_drift_days,
    mean_lt,
    p90_lt,
    on_time_pct,
    total_spend_eur,
    total_overcharge_eur,
    flagged_lines,
    dbscan_noise_lines,
    outlier_tree_lines,
    spec_mismatch_lines,
    catalogue_match_pct,
    dominant_cause,
    recommended_action,
    action_confidence,
    split_part(
        decide_choice(
            focus_ctx,
            'Which primary analytical spotlight should be shown for this supplier?',
            [
                'lead_time_drift: sustained quarter-over-quarter lead-time deterioration and late delivery drift',
                'price_outlier: severe unit-price spikes, commercial overcharge exposure, and OutlierTree price flags',
                'spec_mismatch: unmapped off-spec deliveries, dimension mismatches, or invalid VAT master data'
            ],
            model := 'laya-multilingual'
        ),
        ':', 1
    ) AS viz_focus
FROM with_ctx
ORDER BY flagged_lines DESC, total_overcharge_eur DESC, supplier_id;

-- Portfolio-level adaptive verdict driving dashboard banner, spotlight & thresholds
CREATE OR REPLACE TABLE portfolio_verdict AS
WITH agg AS (
    SELECT
        count(*) AS total_suppliers,
        count(*) FILTER (WHERE lt_drift_days >= 3.0) AS drifting_suppliers,
        max(lt_drift_days) AS max_lt_drift_days,
        arg_max(supplier_name, lt_drift_days) AS top_drifting_supplier,
        round(sum(total_overcharge_eur), 2) AS total_overcharge_eur,
        arg_max(supplier_name, total_overcharge_eur) AS top_overcharge_supplier,
        count(*) FILTER (WHERE NOT vat_valid) AS invalid_vat_suppliers,
        (SELECT count(*) FROM po_events) AS drift_event_count,
        (SELECT count(*) FROM po_decisions) AS flagged_po_count,
        (SELECT round(100.0 * avg(spec_ok::INTEGER), 1) FROM po_lines_enriched) AS catalogue_match_pct
    FROM supplier_summary
),
ctx AS (
    SELECT
        *,
        'Core casting supplier ' || top_drifting_supplier ||
        ' suffered a furnace relining outage causing severe structural lead-time drift (+' || max_lt_drift_days::VARCHAR ||
        ' days, ' || drift_event_count::VARCHAR || ' drift events triggered). Qualify a second source immediately.' AS summary_text
    FROM agg
),
dec AS (
    SELECT
        c.*,
        u.*
    FROM ctx c,
    LATERAL (
        SELECT unnest(decide_answers(
            c.summary_text,
            '[
                {"id": "portfolio_action", "kind": "choice",
                 "instruction": "What highest-priority executive procurement action should the buyer take?",
                 "options": [
                     "QUALIFY_SECOND_SOURCE: qualify a backup supplier for a capacity-constrained foundry with structural lead-time drift",
                     "DISPUTE_INVOICE: block payment and dispute an unapproved price surcharge on an invoice",
                     "RAISE_SAFETY_STOCK: increase safety stock buffer for temporary weather storm or transit delays",
                     "AUTO_APPROVE: clear a healthy portfolio requiring no procurement intervention"
                 ]},
                {"id": "viz_focus", "kind": "choice",
                 "instruction": "Which primary analytical spotlight should lead the procurement executive dashboard?",
                 "options": [
                     "lead_time_drift: spotlight supplier lead-time distribution drift and late-delivery boxplots alongside price-outlier scatter",
                     "price_outlier: spotlight invoice unit-price deviations and surcharge exposure",
                     "spec_mismatch: spotlight catalogue mapping gaps and VAT compliance errors"
                 ]}
            ]',
            model := 'laya-multilingual'
        ), recursive := true)
    ) u
)
SELECT
    total_suppliers,
    drifting_suppliers,
    max_lt_drift_days,
    top_drifting_supplier,
    total_overcharge_eur,
    top_overcharge_supplier,
    invalid_vat_suppliers,
    drift_event_count,
    flagged_po_count,
    catalogue_match_pct,
    split_part(max(choice) FILTER (WHERE question_id = 'portfolio_action'), ':', 1) AS recommended_action,
    round(max(probability) FILTER (WHERE question_id = 'portfolio_action'), 4) AS action_confidence,
    split_part(max(choice) FILTER (WHERE question_id = 'viz_focus'), ':', 1) AS viz_focus,
    round(max(probability) FILTER (WHERE question_id = 'viz_focus'), 4) AS focus_confidence
FROM dec
GROUP BY
    total_suppliers, drifting_suppliers, max_lt_drift_days, top_drifting_supplier,
    total_overcharge_eur, top_overcharge_supplier, invalid_vat_suppliers,
    drift_event_count, flagged_po_count, catalogue_match_pct;

-- ---------------------------------------------------------------------------
-- 7. Export Compact CSVs (for offline dashboard.sql) & Direct Contract SVGs
-- ---------------------------------------------------------------------------
COPY (
    SELECT
        po_id, supplier_id, supplier_name, country, vat_id, vat_valid, category_name,
        order_date, receipt_date, receipt_month, quarter, promised_days, lead_time_days,
        days_late, qty, unit_price_eur, contract_price_eur, price_ratio,
        round(line_total_eur, 2) AS line_total_eur, round(overcharge_eur, 2) AS overcharge_eur,
        line_status, mapped_catalogue_id, map_score, spec_ok, dbscan_type,
        dbscan_is_noise, outlier_tree_flagged, outlier_z_score, anomaly_flag, is_flagged
    FROM po_lines_enriched
) TO 'data/po_lines_enriched.csv' (HEADER, DELIMITER ',');

COPY supplier_summary     TO 'data/supplier_summary.csv'     (HEADER, DELIMITER ',');
COPY po_events            TO 'data/po_events.csv'            (HEADER, DELIMITER ',');
COPY po_decisions         TO 'data/po_decisions.csv'         (HEADER, DELIMITER ',');
COPY decision_distribution TO 'data/decision_distribution.csv' (HEADER, DELIMITER ',');
COPY extract_sql_audit    TO 'data/extract_sql.csv'          (HEADER, DELIMITER ',');
COPY portfolio_verdict    TO 'data/portfolio_verdict.csv'    (HEADER, DELIMITER ',');

COPY (
    SELECT anofox_plot_events(
        po_events,
        title := 'Supplier Drift & Contract Status Events (TABULAR CHECK EVENTS)',
        width := 920,
        height := 340
    )
    FROM po_events
) TO 'charts/events.svg' (FORMAT CSV, HEADER false, QUOTE '');

COPY (
    SELECT anofox_plot_distribution(
        decision_distribution,
        title := 'Calibrated Exception Root-Cause Probabilities by Supplier (anofox-decide)',
        width := 920,
        height := 360
    )
    FROM decision_distribution
) TO 'charts/decision_dist.svg' (FORMAT CSV, HEADER false, QUOTE '');

SELECT '=== Example 15 Portfolio Verdict ===' AS section;
SELECT * FROM portfolio_verdict;
SELECT '=== Example 15 Supplier Summary ===' AS section;
SELECT supplier_id, supplier_name, vat_valid, q1_mean_lt, q2_mean_lt, total_overcharge_eur, flagged_lines, dominant_cause, recommended_action, viz_focus FROM supplier_summary;
