-- @title Claims GDPR & PII Audit — Can we release claims to BI?
-- @group Enterprise Data Quality
-- @tags  tabular, decide, visualization, pii, gdpr, ner
-- @description GDPR BI-export privacy gate combining tabular PII/NER masking, anofox-decide Art. 9 screening, and adaptive visualization.
--
-- Offline adaptive dashboard: reads anonymized CSVs from data/ (or getvariable('anofox_data'))
-- with zero raw PII and zero native model runtime needed. Regenerate data/ via compute.sql.
-- Validate & render from examples/13_claims_gdpr_pii_audit/:
--   dashboard --check dashboard.sql
--   dashboard --svg dashboard.sql preview.svg
--   dashboard dashboard.sql preview.html

-- ── Brand & Title ────────────────────────────────────────────────────────────
SELECT 'anofox_tabular + decide'::BRAND;
SELECT 'Claims GDPR & PII Audit — Can we release to BI, and how must we mask?'::DASHBOARD_TITLE;

-- ── Data (offline portable path via anofox_data variable; zero raw PII) ─────
CREATE OR REPLACE MACRO pii_data(f) AS coalesce(nullif(getvariable('anofox_data'), ''), 'data') || '/' || f;

CREATE OR REPLACE TABLE pii_exec AS FROM read_csv(pii_data('executive_decision.csv'));
CREATE OR REPLACE TABLE pii_scan AS FROM read_csv(pii_data('pii_scan.csv'));
CREATE OR REPLACE TABLE pii_mask_cmp AS FROM read_csv(pii_data('masking_comparison.csv'));
CREATE OR REPLACE TABLE pii_col_policy AS FROM read_csv(pii_data('column_policy.csv'));
CREATE OR REPLACE TABLE pii_claims AS FROM read_csv(pii_data('claim_decisions.csv'));
CREATE OR REPLACE TABLE pii_dec_dist AS FROM read_csv(pii_data('decision_distribution.csv'));
CREATE OR REPLACE TABLE pii_checks AS FROM read_csv(pii_data('pii_checks.csv'));
CREATE OR REPLACE TABLE pii_extract_sql AS FROM read_csv(pii_data('extract_sql_audit.csv'));

-- ── Executive Adaptive Verdict Banner (driven by recommended_action & viz_focus)
SELECT 12::COL;
SELECT ('**' || verdict_headline || '** (`' || recommended_action || '`, confidence **'
        || round(100 * decide_confidence, 1)::VARCHAR || '%**, adaptive focus: `' || viz_focus || '`)'
        || chr(10) || chr(10) || verdict_detail)::MARKDOWN,
       CASE recommended_action
           WHEN 'HOLD_ARTICLE_9_HEALTH' THEN 'warning'
           WHEN 'REQUIRE_NER_REDACTION' THEN 'warning'
           WHEN 'PATTERN_MASK_SUFFICIENT' THEN 'note'
           ELSE 'success'
       END::CALLOUT
FROM pii_exec;

-- ── Headline KPI Strip (adaptive thresholds) ────────────────────────────────
SELECT 'GDPR Privacy Gate Snapshot'::GROUP;
SELECT art9_claims::METRIC,
       ('Art. 9 health claims of ' || total_claims)::LABEL,
       '<1:good; <5:warn; bad'::THRESHOLDS
FROM pii_exec;
SELECT ner_residual_after_pattern::METRIC,
       'Residual PII after pattern-only'::LABEL,
       '<1:good; <20:warn; bad'::THRESHOLDS
FROM pii_exec;
SELECT ner_residual_after_full::METRIC,
       'Residual PII after bert-multi NER'::LABEL,
       '<5:good; <25:warn; bad'::THRESHOLDS
FROM pii_exec;
SELECT structured_pii_total::METRIC,
       'Structured ID matches (IBAN/card/etc.)'::LABEL,
       '<1:good; <100:warn; bad'::THRESHOLDS
FROM pii_exec;
SELECT failing_checks::METRIC,
       ('of ' || total_checks || ' GDPR gate checks failed')::LABEL,
       '<1:good; <3:warn; bad'::THRESHOLDS
FROM pii_exec;
SELECT 1::ENDGROUP;

-- ── 1 · Exposure & Policy (Quality-Adaptive Overview) ───────────────────────
SELECT 'Exposure & Policy'::TAB;

SELECT 6::COL;
SELECT 360::HEIGHT;
SELECT s.pii_type::XAXIS,
       s.column_name::YAXIS,
       s.match_count::HEATMAP,
       ''::COLORSCALE,
       ''::DATALABELS,
       ('Exposure [' || e.viz_focus || ']: column × PII-type matches')::TITLE
FROM pii_scan s, pii_exec e
ORDER BY s.column_name, s.pii_type;

SELECT 6::COL;
SELECT 360::HEIGHT;
SELECT column_name::DUMBBELL,
       full_ner_residual AS "NER"::XMIN,
       pattern_only_residual AS "Pattern"::XMAX,
       'Residual PII: pattern-only vs. bert-multi NER'::TITLE
FROM pii_mask_cmp
WHERE raw_pii_matches > 0
ORDER BY pattern_only_residual DESC, raw_pii_matches DESC;

SELECT 12::COL;
SELECT ('Per-Column Masking Policy — prioritized for focus `' || e.viz_focus || '`')::TITLE,
       p.column_name AS "Column"::TABLE,
       CASE p.gdpr_risk_class
           WHEN 'HOLD_ARTICLE_9_HEALTH' THEN 'critical'
           WHEN 'REQUIRE_NER_REDACTION' THEN 'high'
           WHEN 'PATTERN_MASK_SUFFICIENT' THEN 'medium'
           ELSE 'low'
       END AS "Risk"::BADGE,
       p.recommended_policy AS "Mask Policy",
       p.semantic_type || ' (' || p.semantic_method || ')' AS "Semantic Type",
       p.pii_types_found AS "Detected PII Types",
       p.raw_matches AS "Raw"::PLAIN,
       p.pattern_residual AS "Pattern Left"::COLORSCALE,
       p.ner_residual AS "NER Left"::COLORSCALE,
       p.art9_hits AS "Art. 9"::COLORSCALE,
       p.gdpr_basis AS "GDPR Legal Basis"
FROM pii_col_policy p, pii_exec e
ORDER BY CASE
             WHEN e.viz_focus = 'high_risk_free_text' THEN p.action_priority
             WHEN e.viz_focus = 'structured_id_leak' AND p.gdpr_risk_class = 'PATTERN_MASK_SUFFICIENT' THEN 0
             ELSE p.action_priority
         END,
         p.raw_matches DESC,
         p.column_name;

-- ── 2 · Art. 9 & Decision Audit ─────────────────────────────────────────────
SELECT 'Art. 9 & Decision Audit'::TAB;

SELECT 6::COL;
SELECT 340::HEIGHT;
SELECT id::XAXIS,
       option::CATEGORY,
       round(100 * probability, 1)::BARCHART_STACKED,
       'percent'::YFORMAT,
       'GDPR release probabilities by LOB (anofox-decide)'::TITLE
FROM pii_dec_dist
ORDER BY id, option;

SELECT 6::COL;
SELECT 340::HEIGHT;
SELECT release_action::XAXIS,
       language::CATEGORY,
       count(*)::BARCHART_STACKED,
       1::FLIP,
       'Claims by governance action & language (EN / DE)'::TITLE
FROM pii_claims
GROUP BY release_action, language
ORDER BY sum(count(*)) OVER (PARTITION BY release_action) ASC, release_action, language;

SELECT 12::COL;
SELECT 'Top GDPR Art. 9 & High-Risk Claims (NER-redacted preview only — zero raw PII)'::TITLE,
       claim_id AS "Claim"::TABLE,
       lob AS "LOB",
       upper(language) AS "Lang",
       CASE release_action
           WHEN 'HOLD_ARTICLE_9_HEALTH' THEN 'critical'
           WHEN 'REQUIRE_NER_REDACTION' THEN 'hold'
           WHEN 'PATTERN_MASK_SUFFICIENT' THEN 'warn'
           ELSE 'pass'
       END AS "Gate"::BADGE,
       round(100 * p_art9_health, 1) AS "P(Art. 9)"::PERCENT,
       pattern_residual_pii AS "Pattern Left"::PLAIN,
       ner_residual_pii AS "NER Left"::PLAIN,
       masked_note_preview AS "NER-Redacted Note Preview (Medical Terms Survive NER)"
FROM pii_claims
ORDER BY p_art9_health DESC, pattern_residual_pii DESC, claim_id
LIMIT 14;

-- ── 3 · Masking Proof & Extract SQL ─────────────────────────────────────────
SELECT 'Masking Proof & Extract SQL'::TAB;

SELECT 6::COL;
SELECT 330::HEIGHT;
WITH long_cmp AS (
    SELECT column_name, '1. Raw unmasked' AS stage, raw_pii_matches AS matches FROM pii_mask_cmp WHERE raw_pii_matches > 0
    UNION ALL
    SELECT column_name, '2. Pattern-only mask', pattern_only_residual FROM pii_mask_cmp WHERE raw_pii_matches > 0
    UNION ALL
    SELECT column_name, '3. Full bert-multi NER', full_ner_residual FROM pii_mask_cmp WHERE raw_pii_matches > 0
)
SELECT column_name::XAXIS,
       stage::CATEGORY,
       matches::BARCHART,
       'PII matches across masking stages by column'::TITLE
FROM long_cmp
ORDER BY max(matches) OVER (PARTITION BY column_name) DESC, stage;

SELECT 6::COL;
SELECT 'GDPR BI-Export Gate Checks (TABULAR CHECK)'::TITLE,
       status AS "Status"::BADGE,
       check_name AS "Check"::TABLE,
       round(value, 3) AS "Measured"::PLAIN,
       coalesce(lower_threshold::VARCHAR, '—') AS "Min",
       coalesce(upper_threshold::VARCHAR, '—') AS "Max"
FROM pii_checks
ORDER BY status, check_name;

SELECT 12::COL;
SELECT 'TABULAR EXTRACT SQL Audit (Offline Zero-Download Lowering for Claim Amounts & Damage Items)'::TITLE,
       source_column AS "Source Column"::TABLE,
       target_labels AS "Target Labels",
       lowered_sql AS "Lowered Portable DuckDB SQL"
FROM pii_extract_sql;
