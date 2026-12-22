-- @title Which suppliers are drifting — and what do their PO notes hide?
-- @group Procurement & supply chain
-- @tags  tabular, decide, procurement, drift, anomalies
-- @description Adaptive procurement dashboard pairing anofox-tabular drift, VAT, anomaly, and catalogue checks with anofox-decide actions.
--
-- Offline dashboard: reads compact CSVs exported by compute.sql from
-- coalesce(nullif(getvariable('anofox_data'), ''), 'data') so zero native ML models
-- are needed at render time.
--
-- Check & render from examples/15_procurement_po_notes_and_drift/:
--   dashboard --check --strict dashboard.sql
--   dashboard --svg dashboard.sql preview.svg
--   dashboard dashboard.sql preview.html

SELECT 'anofox-tabular · anofox-decide · anofox-visualization'::BRAND;
SELECT 'Which suppliers are drifting — and what do their PO notes hide?'::DASHBOARD_TITLE;
SELECT 'en-IE'::LOCALE;
SELECT '{"extends": "light", "palette": ["#dc2626", "#2563eb", "#d97706", "#059669", "#7c3aed", "#94a3b8"]}'::THEME;

-- ── Offline data loading ─────────────────────────────────────────────────────
CREATE OR REPLACE MACRO ex15_data() AS coalesce(nullif(getvariable('anofox_data'), ''), 'data');

CREATE OR REPLACE TABLE po_lines AS FROM read_csv(ex15_data() || '/po_lines_enriched.csv');
CREATE OR REPLACE TABLE sup_summary AS FROM read_csv(ex15_data() || '/supplier_summary.csv');
CREATE OR REPLACE TABLE po_decisions AS FROM read_csv(ex15_data() || '/po_decisions.csv');
CREATE OR REPLACE TABLE dec_dist AS FROM read_csv(ex15_data() || '/decision_distribution.csv');
CREATE OR REPLACE TABLE verdict AS FROM read_csv(ex15_data() || '/portfolio_verdict.csv');

CREATE OR REPLACE MACRO short_sup(name) AS
    CASE name
        WHEN 'NordStahl Precision GmbH'   THEN 'NordStahl'
        WHEN 'RheinGuss Metallbau GmbH'   THEN 'RheinGuss'
        WHEN 'Benelux Fasteners BV'       THEN 'Benelux'
        WHEN 'SuedAlu Komponenten GmbH'   THEN 'SuedAlu'
        WHEN 'AlpenHydraulik AG'          THEN 'AlpenHydraulik'
        WHEN 'Atelier Mecanique Lyon SAS' THEN 'Atelier Lyon'
        ELSE name
    END;

-- Interactive filter: default shows all suppliers with anofox-decide's spotlight supplier highlighted
CREATE OR REPLACE MACRO sel_sup() AS coalesce(nullif(getvariable('supplier_filter'), ''), 'All suppliers');
CREATE OR REPLACE MACRO focus_sup() AS (SELECT top_drifting_supplier FROM verdict LIMIT 1);

-- ── Slim filter bar ──────────────────────────────────────────────────────────
SELECT supplier_filter ::DROPDOWN, 'Supplier view'::LABEL
FROM (
    SELECT 0 AS ord, 'All suppliers' AS supplier_filter
    UNION ALL
    SELECT row_number() OVER (ORDER BY flagged_lines DESC, supplier_name), supplier_name
    FROM sup_summary
)
ORDER BY ord;

-- ── Adaptive Executive Verdict Banner (driven by anofox-decide) ──────────────
SELECT 12::COL;
SELECT
    CASE
        WHEN v.recommended_action IN ('QUALIFY_SECOND_SOURCE', 'DISPUTE_INVOICE') THEN 'warning'
        WHEN v.recommended_action = 'RAISE_SAFETY_STOCK' THEN 'note'
        ELSE 'success'
    END ::CALLOUT,
    ('**Adaptive Verdict (`anofox-decide`):** **`' || v.recommended_action || '`** (confidence ' ||
     round(100 * v.action_confidence, 0)::INTEGER || '%) · **Dashboard spotlight (`viz_focus`):** `' || v.viz_focus ||
     '` → **' || v.top_drifting_supplier || '** lead times drifted **+' || v.max_lt_drift_days ||
     ' days** (Q1 13.0d → Q2 18.9d, p90 21.4d) after an April furnace relining, triggering **' || v.drift_event_count ||
     ' drift events**. Separately, **AlpenHydraulik AG** billed **€' ||
     printf('%,.0f', (SELECT coalesce(sum(overcharge_eur), 0) FROM po_decisions WHERE exception_cause = 'PRICE_DISPUTE')) ||
     '** in disputed alloy surcharges (flagged by DBSCAN + OutlierTree), while **' || v.invalid_vat_suppliers ||
     ' suppliers** failed offline EU VAT check-digit validation (`SuedAlu`, `Atelier Lyon`).')::MARKDOWN
FROM verdict v;

-- ── Adaptive KPI Strip (thresholds reflect live risk posture) ────────────────
SELECT 'Portfolio Procurement Health (Jan–Jun 2026 · 6 Suppliers · 180 PO Lines)'::GROUP;

SELECT
    v.drifting_suppliers ::METRIC,
    'Suppliers in lead-time drift' ::LABEL,
    '>=1:bad; good' ::THRESHOLDS,
    'Suppliers whose Q2 mean lead time drifted >= 3 days above Q1 baseline.' ::INFO
FROM verdict v;

SELECT
    s.q2_mean_lt ::METRIC,
    s.q1_mean_lt ::DELTA_LOWER_GOOD,
    'abs' ::DELTA_FORMAT,
    'vs Q1 2026 baseline' ::DELTA_LABEL,
    'RheinGuss Q2 lead time (days · promised 14d)' ::LABEL,
    '>=18:bad; >=15:warn; good' ::THRESHOLDS,
    'Furnace relining at RheinGuss Line 2 pushed mean lead time from 13.0d to 18.9d (p90 21.4d).' ::INFO
FROM sup_summary s
WHERE s.supplier_id = 'SUP-02';

SELECT
    round(coalesce(sum(overcharge_eur), 0)) ::MONEY,
    'EUR' ::CURRENCY_CODE,
    'Disputed invoice overcharge (PRICE_DISPUTE)' ::LABEL,
    '>=5000:bad; >=1000:warn; good' ::THRESHOLDS,
    'Exact DECIMAL(18,3) money() overcharge exposure on unapproved alloy surcharges (excludes credited ERP decimal typos).' ::INFO
FROM po_decisions
WHERE exception_cause = 'PRICE_DISPUTE';

SELECT
    v.invalid_vat_suppliers ::METRIC,
    'Suppliers failing EU VAT checksum' ::LABEL,
    '>=1:bad; good' ::THRESHOLDS,
    'Offline TABULAR VALIDATE VAT check-digit failures: SUP-04 (DE123456789) and SUP-06 (FR00999999999).' ::INFO
FROM verdict v;

SELECT
    v.catalogue_match_pct ::PERCENT,
    'Granite 278M catalogue match (numbers=true)' ::LABEL,
    '<90:bad; <99:warn; good' ::THRESHOLDS,
    'Share of PO item descriptions matching the expected canonical catalogue SKU with numeric dimension guarding.' ::INFO
FROM verdict v;

SELECT 1::ENDGROUP;

-- ── Spotlight Row (2-up): Lead-Time Drift Boxplot + Multivariate Anomaly Scatter
SELECT 6::COL;
SELECT 340::HEIGHT;
SELECT
    short_sup(supplier_name) ::XAXIS,
    CASE
        WHEN supplier_name = focus_sup() THEN 'Spotlight: RheinGuss (drift)'
        WHEN NOT vat_valid THEN 'Invalid VAT watch'
        ELSE 'Other suppliers'
    END ::CATEGORY,
    lead_time_days ::BOXPLOT,
    14 ::REFLINE,
    'Spotlight: RheinGuss (drift):#dc2626; Invalid VAT watch:#d97706; Other suppliers:#94a3b8' ::COLORS,
    'RheinGuss lead times broke above 14d promise (tail 22d)' ::TITLE,
    'Lead-time distribution per supplier (Jan–Jun 2026). Spotlighted in red by anofox-decide viz_focus = lead_time_drift.' ::INFO
FROM po_lines
WHERE sel_sup() = 'All suppliers' OR supplier_name = sel_sup()
ORDER BY supplier_id;

SELECT 6::COL;
SELECT 340::HEIGHT;
SELECT
    lead_time_days ::XAXIS,
    unit_price_eur ::SCATTER,
    anomaly_flag ::CATEGORY,
    '€' ::YFORMAT,
    'OutlierTree + DBSCAN:#dc2626; DBSCAN Noise:#ea580c; OutlierTree:#d97706; Lead-Time Drift:#2563eb; Spec Mismatch:#7c3aed; Normal:#cbd5e1' ::COLORS,
    'DBSCAN & OutlierTree isolate +250% price spikes & 21d drift' ::TITLE,
    'Each point is one PO line (lead time days vs unit price EUR), colored by multivariate DBSCAN + OutlierTree flags.' ::INFO
FROM po_lines
WHERE sel_sup() = 'All suppliers' OR supplier_name = sel_sup()
ORDER BY CASE anomaly_flag WHEN 'Normal' THEN 0 ELSE 1 END, po_id;

-- ── Decision Intelligence Row (2-up): Root-Cause Distribution + Action Queue ─
SELECT 6::COL;
SELECT 300::HEIGHT;
SELECT
    short_sup(id) ::XAXIS,
    option ::CATEGORY,
    round(100 * probability, 1) ::BARCHART_STACKED_PERCENT,
    1 ::FLIP,
    'CAPACITY_SHORTAGE:#dc2626; PRICE_DISPUTE:#d97706; FORCE_MAJEURE:#2563eb; DATA_ENTRY_ERROR:#059669' ::COLORS,
    'PO notes separate capacity shortages from surcharges & typos' ::TITLE,
    'Calibrated mean exception_cause probabilities from local anofox-decide (laya-multilingual) across each supplier.' ::INFO
FROM dec_dist
WHERE sel_sup() = 'All suppliers' OR id = sel_sup()
ORDER BY id, option;

SELECT 6::COL;
SELECT 300::HEIGHT;
SELECT
    recommended_action ::XAXIS,
    count(*) ::BARCHART,
    1 ::FLIP,
    '' ::DATALABELS,
    recommended_action ::CATEGORY,
    'QUALIFY_SECOND_SOURCE:#dc2626; DISPUTE_INVOICE:#d97706; RAISE_SAFETY_STOCK:#2563eb; AUTO_APPROVE:#059669' ::COLORS,
    ('Action queue: ' ||
     (SELECT count(*) FROM po_decisions WHERE recommended_action = 'QUALIFY_SECOND_SOURCE') || ' second-source & ' ||
     (SELECT count(*) FROM po_decisions WHERE recommended_action = 'DISPUTE_INVOICE') || ' invoice-dispute POs') ::TITLE,
    'Policy-grounded procurement actions recommended by anofox-decide across all 32 flagged PO exceptions.' ::INFO
FROM po_decisions
WHERE sel_sup() = 'All suppliers' OR supplier_name = sel_sup()
GROUP BY recommended_action
ORDER BY count(*) DESC;

-- ── Prioritized Procurement Remediation Queue (top representative POs across actions)
SELECT 12::COL;
SELECT 'none'::TOTALS;
SELECT 'Overcharge > 1000, Late (d) >= 5'::FLAG;
WITH ranked AS (
    SELECT
        *,
        row_number() OVER (
            PARTITION BY supplier_id, recommended_action
            ORDER BY overcharge_eur DESC, days_late DESC, po_id
        ) AS sup_rn
    FROM po_decisions
    WHERE sel_sup() = 'All suppliers' OR supplier_name = sel_sup()
)
SELECT
    po_id AS "PO #" ::TABLE,
    short_sup(supplier_name) AS "Supplier",
    CASE WHEN vat_valid THEN 'ok: valid' ELSE 'failed: invalid' END AS "VAT" ::BADGE,
    lead_time_days AS "Lead (d)",
    days_late AS "Late (d)",
    round(overcharge_eur, 0) AS "Overcharge" ::MONEY,
    'EUR' ::CURRENCY_CODE,
    anomaly_flag AS "Tabular Flag" ::BADGE,
    exception_cause AS "Decide Cause" ::BADGE,
    recommended_action AS "Decide Action" ::BADGE,
    'Top prioritized PO exceptions across all suppliers & anofox-decide action tiers' ::TITLE,
    'Highest-exposure exceptions per supplier and action class (ordered by QUALIFY_SECOND_SOURCE -> DISPUTE_INVOICE -> RAISE_SAFETY_STOCK -> AUTO_APPROVE).' ::INFO
FROM ranked
WHERE sup_rn <= CASE recommended_action WHEN 'QUALIFY_SECOND_SOURCE' THEN 2 WHEN 'DISPUTE_INVOICE' THEN 2 ELSE 1 END
ORDER BY
    CASE recommended_action
        WHEN 'QUALIFY_SECOND_SOURCE' THEN 1
        WHEN 'DISPUTE_INVOICE'       THEN 2
        WHEN 'RAISE_SAFETY_STOCK'    THEN 3
        ELSE 4
    END,
    overcharge_eur DESC,
    days_late DESC,
    po_id
LIMIT 8;
