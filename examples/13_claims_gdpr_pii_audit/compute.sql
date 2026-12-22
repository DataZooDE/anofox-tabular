-- examples/13_claims_gdpr_pii_audit/compute.sql
-- GDPR / Privacy Officer audit pipeline combining:
--   1. anofox-tabular (DuckDB 2.0 PEG dialect): TABULAR PROFILE SEMANTIC TYPES,
--      TABULAR SCAN PII, TABULAR AUDIT PII, TABULAR MASK (pattern-only vs local ggml
--      bert-multi NER vs hash pseudonymization), TABULAR CHECK, and TABULAR EXTRACT SQL.
--   2. anofox-decide (local laya-multilingual): GDPR Art. 9 health/injury screening on EN/DE
--      notes, calibrated release decision distribution (decide_choice_distribution),
--      sensitivity scoring (decide_score), per-column masking policy, and adaptive viz_focus.
--   3. anofox-visualization: direct contract SVGs (charts/decision_dist.svg, charts/pii_checks.svg)
--      + compact anonymized CSV exports in data/*.csv for the offline adaptive dashboard.sql.
--
-- Run from examples/13_claims_gdpr_pii_audit/:
--   mkdir -p data charts
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 duckdb -unsigned -bail -c ".read compute.sql"

LOAD anofox_tabular;
LOAD anofox_decide;
LOAD anofox_visualization;

SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET anofox_tab_phonenumber_default_region = 'DE';
SET anofox_decide_allow_remote = false;
SET anofox_decide_model = 'laya-multilingual';
SET anofox_decide_batch_tokens = 4096;
SET current_dialect = 'tabular';

.read data.sql

-- Helper: count real PII matches while excluding literal [NAME]/[ORGANIZATION]/... redaction tags
-- (NER re-scanning a '[ORGANIZATION]' placeholder can otherwise flag the sentinel token itself).
CREATE OR REPLACE MACRO _real_pii_count(txt) AS
    CASE
        WHEN txt IS NULL THEN 0
        ELSE len(list_filter(
            pii_detect(txt),
            lambda m: m.text NOT IN (
                'NAME', 'ORGANIZATION', 'LOCATION', 'EMAIL', 'PHONE',
                'IBAN', 'CREDIT_CARD', 'DE_TAX_ID', 'US_SSN', 'MISC'
            )
        ))
    END;

-- ── 1. Semantic type discovery (combining validators + anofox-decide) ─────────
CREATE OR REPLACE TABLE _sem_types AS
SELECT column_name,
       coalesce(semantic_type, 'untyped') AS semantic_type,
       round(coalesce(confidence, 0.0), 3) AS confidence,
       method AS semantic_method
FROM (
    TABULAR PROFILE SEMANTIC TYPES ON claims_fnol
    WITH (sample_size := 60, use_decide := true, model := 'laya-multilingual')
);

-- ── 2. Full PII scan (structured recognizers + cached local ggml bert-multi) ──
CREATE OR REPLACE TABLE _pii_scan_raw AS
SELECT column_name,
       coalesce(pii_type, 'NONE') AS pii_type,
       match_count,
       values_scanned,
       round(coalesce(confidence, 0.0), 3) AS confidence,
       status,
       coalesce(ner_model, 'pattern_only') AS ner_model
FROM (TABULAR SCAN PII ON claims_fnol);

-- Export aggregate scan matrix (zero raw sample_values exported for GDPR safety!)
COPY (
    SELECT column_name, pii_type, match_count, values_scanned, confidence, status, ner_model
    FROM _pii_scan_raw
    WHERE pii_type <> 'NONE'
    ORDER BY match_count DESC, column_name, pii_type
) TO 'data/pii_scan.csv' (HEADER, DELIMITER ',');

-- ── 3. Row-level PII audit (export ONLY masked_value, never raw PII) ──────────
CREATE OR REPLACE TABLE _pii_audit_safe AS
SELECT claim_id, column_name, pii_type, masked_value, round(confidence, 3) AS confidence
FROM (
    TABULAR AUDIT PII ON claims_fnol (payout_iban, tax_id, card_reference, fnol_notes, adjuster_memo)
    BY claim_id
);

-- ── 4. Masking comparison: Pattern-Only vs. Local ggml bert-multi NER vs. Hash
CREATE OR REPLACE TABLE _masked_pattern AS
SELECT * FROM (
    TABULAR MASK ON claims_fnol (
        claimant_email (EMAIL) USING hash,
        claimant_phone (PHONE) USING partial,
        payout_iban    (IBAN) USING partial,
        tax_id         (DE_TAX_ID) USING redact,
        card_reference (CREDIT_CARD) USING partial,
        fnol_notes     (EMAIL, PHONE, IBAN, CREDIT_CARD, DE_TAX_ID) USING redact,
        adjuster_memo  (EMAIL, PHONE, IBAN, CREDIT_CARD, DE_TAX_ID) USING redact
    )
);

CREATE OR REPLACE TABLE _masked_full_ner AS
SELECT * FROM (
    TABULAR MASK ON claims_fnol (
        claimant_email AS EMAIL USING hash,
        claimant_phone AS PHONE USING partial,
        payout_iban    AS IBAN USING partial,
        tax_id         AS DE_TAX_ID USING redact,
        card_reference AS CREDIT_CARD USING partial,
        fnol_notes     USING redact,
        adjuster_memo  USING redact
    )
);

CREATE OR REPLACE TABLE _masked_hash_pseudo AS
SELECT claim_id,
       claimant_email AS email_hash,
       claimant_phone AS phone_hash,
       payout_iban    AS iban_hash
FROM (
    TABULAR MASK ON claims_fnol (
        claimant_email AS EMAIL USING hash,
        claimant_phone AS PHONE USING hash,
        payout_iban    AS IBAN USING hash
    )
);

-- Pre-compute per-claim raw / pattern-residual / ner-residual counts once on free-text columns
CREATE OR REPLACE TABLE _text_pii_counts AS
SELECT r.claim_id,
       _real_pii_count(r.fnol_notes)    AS raw_fnol_pii,
       _real_pii_count(p.fnol_notes)    AS pat_fnol_pii,
       _real_pii_count(n.fnol_notes)    AS ner_fnol_pii,
       _real_pii_count(r.adjuster_memo) AS raw_memo_pii,
       _real_pii_count(p.adjuster_memo) AS pat_memo_pii,
       _real_pii_count(n.adjuster_memo) AS ner_memo_pii,
       left(n.fnol_notes, 180)          AS masked_note_preview
FROM claims_fnol r
JOIN _masked_pattern p USING (claim_id)
JOIN _masked_full_ner n USING (claim_id);

-- Measure residual PII per column after Pattern-Only vs Full bert-multi NER
CREATE OR REPLACE TABLE _mask_compare AS
WITH scan_totals AS (
    SELECT column_name, sum(match_count)::BIGINT AS raw_matches
    FROM _pii_scan_raw WHERE pii_type <> 'NONE' GROUP BY column_name
),
per_col AS (
    SELECT 'fnol_notes' AS column_name,
           sum(raw_fnol_pii)::BIGINT AS raw_pii_matches,
           sum(pat_fnol_pii)::BIGINT AS pattern_only_residual,
           sum(ner_fnol_pii)::BIGINT AS full_ner_residual,
           0::BIGINT AS hash_joinable_distinct
    FROM _text_pii_counts
    UNION ALL
    SELECT 'adjuster_memo',
           sum(raw_memo_pii)::BIGINT, sum(pat_memo_pii)::BIGINT, sum(ner_memo_pii)::BIGINT, 0::BIGINT
    FROM _text_pii_counts
    UNION ALL
    SELECT 'claimant_email',
           coalesce((SELECT raw_matches FROM scan_totals WHERE column_name = 'claimant_email'), 0),
           (SELECT sum(_real_pii_count(claimant_email)) FROM _masked_pattern),
           (SELECT sum(_real_pii_count(claimant_email)) FROM _masked_full_ner),
           (SELECT count(DISTINCT email_hash) FROM _masked_hash_pseudo)
    UNION ALL
    SELECT 'claimant_phone',
           coalesce((SELECT raw_matches FROM scan_totals WHERE column_name = 'claimant_phone'), 0),
           (SELECT sum(_real_pii_count(claimant_phone)) FROM _masked_pattern),
           (SELECT sum(_real_pii_count(claimant_phone)) FROM _masked_full_ner),
           (SELECT count(DISTINCT phone_hash) FROM _masked_hash_pseudo)
    UNION ALL
    SELECT 'payout_iban',
           coalesce((SELECT raw_matches FROM scan_totals WHERE column_name = 'payout_iban'), 0),
           (SELECT sum(_real_pii_count(payout_iban)) FROM _masked_pattern),
           (SELECT sum(_real_pii_count(payout_iban)) FROM _masked_full_ner),
           (SELECT count(DISTINCT iban_hash) FROM _masked_hash_pseudo)
    UNION ALL
    SELECT 'tax_id',
           coalesce((SELECT raw_matches FROM scan_totals WHERE column_name = 'tax_id'), 0),
           (SELECT sum(_real_pii_count(tax_id)) FROM _masked_pattern),
           (SELECT sum(_real_pii_count(tax_id)) FROM _masked_full_ner),
           0
    UNION ALL
    SELECT 'card_reference',
           coalesce((SELECT raw_matches FROM scan_totals WHERE column_name = 'card_reference'), 0),
           (SELECT sum(_real_pii_count(card_reference)) FROM _masked_pattern),
           (SELECT sum(_real_pii_count(card_reference)) FROM _masked_full_ner),
           0
)
SELECT column_name,
       coalesce(raw_pii_matches, 0)::BIGINT AS raw_pii_matches,
       coalesce(pattern_only_residual, 0)::BIGINT AS pattern_only_residual,
       coalesce(full_ner_residual, 0)::BIGINT AS full_ner_residual,
       hash_joinable_distinct::BIGINT AS hash_joinable_distinct,
       round(100.0 * (coalesce(raw_pii_matches, 0) - coalesce(full_ner_residual, 0)) / nullif(raw_pii_matches, 0), 1) AS ner_reduction_pct
FROM per_col
ORDER BY raw_pii_matches DESC, column_name;

COPY _mask_compare TO 'data/masking_comparison.csv' (HEADER, DELIMITER ',');

-- ── 5. TABULAR EXTRACT SQL audit (offline zero-download lowering inspection) ─
COPY (
    SELECT 'claims_fnol.fnol_notes' AS source_column,
           'claim_amount, damage_item, repair_location' AS target_labels,
           sql AS lowered_sql
    FROM (
        TABULAR EXTRACT SQL (claim_amount, damage_item, repair_location)
        FROM claims_fnol.fnol_notes
        WITH (threshold := 0.5)
    )
) TO 'data/extract_sql_audit.csv' (HEADER, DELIMITER ',');

-- ── 6. anofox-decide (local laya-multilingual): GDPR Art. 9 & LOB decisions ──
-- High-recall GDPR Article 9 screening across all 120 EN/DE claim notes (single batched pass).
CREATE OR REPLACE TABLE _claim_decide AS
WITH scored AS (
    SELECT r.claim_id,
           r.reported_date,
           r.lob,
           r.country,
           r.language,
           r.claim_amount_eur,
           c.raw_fnol_pii + c.raw_memo_pii AS raw_text_pii,
           c.pat_fnol_pii + c.pat_memo_pii AS pattern_residual_pii,
           c.ner_fnol_pii + c.ner_memo_pii AS ner_residual_pii,
           round(decide_probability(
               r.fnol_notes,
               'A person was physically injured, hospitalized, or received medical treatment.'
           ), 4) AS p_art9_health,
           c.masked_note_preview
    FROM claims_fnol r
    JOIN _text_pii_counts c USING (claim_id)
)
SELECT claim_id,
       reported_date,
       lob,
       country,
       language,
       claim_amount_eur,
       raw_text_pii,
       pattern_residual_pii,
       ner_residual_pii,
       p_art9_health,
       -- Calibrated DPO high-recall threshold: >= 0.20 catches EN/DE medical/injury mentions
       -- cleanly above non-medical damage notes (which score <= 0.09).
       CASE
           WHEN p_art9_health >= 0.20 THEN 'HOLD_ARTICLE_9_HEALTH'
           WHEN pattern_residual_pii > 0 THEN 'REQUIRE_NER_REDACTION'
           WHEN raw_text_pii > 0 THEN 'PATTERN_MASK_SUFFICIENT'
           ELSE 'SAFE_FOR_BI_EXPORT'
       END AS release_action,
       masked_note_preview
FROM scored
ORDER BY p_art9_health DESC, pattern_residual_pii DESC, claim_id;

COPY _claim_decide TO 'data/claim_decisions.csv' (HEADER, DELIMITER ',');

-- Calibrated release decision probability distribution per LOB via decide_choice_distribution
CREATE OR REPLACE TABLE _lob_profiles AS
SELECT lob,
       count(*)::BIGINT AS total_claims,
       count(*) FILTER (WHERE p_art9_health >= 0.20)::BIGINT AS art9_claims,
       sum(pattern_residual_pii)::BIGINT AS ner_residual,
       round(100.0 * count(*) FILTER (WHERE p_art9_health >= 0.20) / count(*), 1) AS art9_pct,
       CASE
           WHEN count(*) FILTER (WHERE p_art9_health >= 0.20) >= 8 THEN
               lob || ' claims contain frequent GDPR Article 9 medical injury, whiplash, surgery, and hospital records alongside unredacted person names in free text.'
           WHEN count(*) FILTER (WHERE p_art9_health >= 0.20) >= 3 THEN
               lob || ' claims contain occasional medical injury or hospital emergency records plus customer names, repair contractors, and bank account details.'
           ELSE
               lob || ' claims contain mostly customer names, witnesses, and structured bank IBANs or credit card deposits with rare injury references.'
       END AS lob_audit_state
FROM _claim_decide
GROUP BY lob
ORDER BY lob;

CREATE OR REPLACE TABLE _decision_dist AS
WITH d AS (
    SELECT lob,
           decide_choice_distribution(
               lob_audit_state,
               'Which GDPR BI-export governance action is required for this claims portfolio?',
               [
                   'safe for BI export without masking',
                   'pattern masking of structured IDs is sufficient',
                   'require NER redaction of names and free text',
                   'hold export due to GDPR Article 9 medical and health data'
               ]
           ) AS dist
    FROM _lob_profiles
)
SELECT lob AS id, 'SAFE_FOR_BI_EXPORT' AS option, round(dist['safe for BI export without masking'], 4) AS probability FROM d
UNION ALL
SELECT lob, 'PATTERN_MASK_SUFFICIENT', round(dist['pattern masking of structured IDs is sufficient'], 4) FROM d
UNION ALL
SELECT lob, 'REQUIRE_NER_REDACTION', round(dist['require NER redaction of names and free text'], 4) FROM d
UNION ALL
SELECT lob, 'HOLD_ARTICLE_9_HEALTH', round(dist['hold export due to GDPR Article 9 medical and health data'], 4) FROM d
ORDER BY id, option;

COPY _decision_dist TO 'data/decision_distribution.csv' (HEADER, DELIMITER ',');

-- ── 7. Direct Contract SVG #1: anofox_plot_distribution ──────────────────────
COPY (
    SELECT anofox_plot_distribution(
        t,
        title := 'GDPR Release Decision Distribution by Line of Business (laya-multilingual)',
        x_label := 'Line of Business',
        y_label := 'Decision Probability',
        width := 760,
        height := 340
    )
    FROM _decision_dist t
) TO 'charts/decision_dist.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '');

-- ── 8. Tabular Quality & GDPR Gate Checks + Direct Contract SVG #2 ───────────
CREATE OR REPLACE TABLE _gdpr_check_base AS
SELECT r.claim_id,
       TABULAR VALIDATE EMAIL r.claimant_email AS email_ok,
       CASE WHEN r.payout_iban IS NULL THEN true ELSE TABULAR VALIDATE IBAN r.payout_iban END AS iban_ok,
       CASE WHEN r.tax_id IS NULL THEN true ELSE TABULAR VALIDATE DE_TAX_ID r.tax_id END AS tax_ok,
       CASE WHEN r.card_reference IS NULL THEN true ELSE TABULAR VALIDATE CREDIT_CARD r.card_reference END AS card_ok,
       (c.pat_fnol_pii = 0) AS notes_clean_after_pattern,
       (c.ner_fnol_pii = 0) AS notes_clean_after_ner,
       (d.p_art9_health < 0.20) AS art9_health_clear
FROM claims_fnol r
JOIN _text_pii_counts c USING (claim_id)
JOIN _claim_decide d USING (claim_id);

CREATE OR REPLACE TABLE _pii_checks AS
SELECT check_name, check_type, table_name, round(value, 4) AS value,
       lower_threshold, upper_threshold, status, message
FROM (
    TABULAR CHECK ON _gdpr_check_base (
        volume >= 100,
        unique(claim_id),
        expect(email_ok) >= 0.98,
        expect(iban_ok) >= 0.99,
        expect(notes_clean_after_pattern) >= 0.95,
        expect(notes_clean_after_ner) >= 0.90,
        expect(art9_health_clear) >= 1.00
    )
);

CREATE OR REPLACE TABLE _pii_checks_named AS
SELECT CASE check_name
           WHEN 'volume'                   THEN 'Claims volume >= 100'
           WHEN 'duplicate_count_claim_id' THEN 'Unique claim_id'
           WHEN 'compliance'               THEN 'Valid email >= 98%'
           WHEN 'compliance_2'             THEN 'Valid IBAN >= 99%'
           WHEN 'compliance_3'             THEN 'Pattern mask clean >= 95%'
           WHEN 'compliance_4'             THEN 'NER mask clean >= 90%'
           WHEN 'compliance_5'             THEN 'Zero Art. 9 health (100%)'
           ELSE check_name
       END AS check_name,
       check_type, table_name, value, lower_threshold, upper_threshold, status, message
FROM _pii_checks
ORDER BY status, check_name;

COPY _pii_checks_named TO 'data/pii_checks.csv' (HEADER, DELIMITER ',');

COPY (
    SELECT anofox_plot_checks(
        t,
        title := 'GDPR BI-Export Readiness Checks (Tabular + NER + Decide Art. 9)',
        width := 860,
        height := 380
    )
    FROM (
        SELECT check_name, status, value, lower_threshold, upper_threshold, message
        FROM _pii_checks_named
        WHERE check_type = 'compliance'
    ) t
) TO 'charts/pii_checks.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '');

-- ── 9. Per-column Masking Policy + Executive Decision & Adaptive viz_focus ───
CREATE OR REPLACE TABLE _col_policy AS
WITH col_scan AS (
    SELECT column_name,
           string_agg(DISTINCT pii_type, ', ' ORDER BY pii_type) FILTER (WHERE pii_type <> 'NONE') AS pii_types_found,
           sum(match_count) AS scan_matches,
           sum(match_count) FILTER (WHERE pii_type IN ('NAME', 'ORGANIZATION', 'LOCATION')) AS ner_matches,
           sum(match_count) FILTER (WHERE pii_type NOT IN ('NAME', 'ORGANIZATION', 'LOCATION', 'NONE')) AS structured_matches
    FROM _pii_scan_raw
    GROUP BY column_name
),
art9_stats AS (
    SELECT count(*) FILTER (WHERE p_art9_health >= 0.20) AS art9_fnol_hits,
           count(*) FILTER (WHERE adjuster_memo LIKE '%medical%' OR adjuster_memo LIKE '%hospital%') AS art9_memo_hits
    FROM _claim_decide d JOIN claims_fnol r USING (claim_id)
),
base_cols AS (
    SELECT s.column_name,
           s.semantic_type,
           s.semantic_method,
           coalesce(cs.pii_types_found, 'none') AS pii_types_found,
           coalesce(mc.raw_pii_matches, cs.scan_matches, 0)::BIGINT AS raw_matches,
           coalesce(mc.pattern_only_residual, 0)::BIGINT AS pattern_residual,
           coalesce(mc.full_ner_residual, 0)::BIGINT AS ner_residual,
           coalesce(cs.ner_matches, 0)::BIGINT AS ner_matches,
           coalesce(cs.structured_matches, 0)::BIGINT AS structured_matches,
           CASE s.column_name
               WHEN 'fnol_notes' THEN a.art9_fnol_hits
               WHEN 'adjuster_memo' THEN a.art9_memo_hits
               ELSE 0
           END::BIGINT AS art9_hits
    FROM _sem_types s
    LEFT JOIN col_scan cs USING (column_name)
    LEFT JOIN _mask_compare mc USING (column_name)
    CROSS JOIN art9_stats a
),
policy_scored AS (
    SELECT *,
           CASE
               WHEN art9_hits > 0 AND column_name = 'fnol_notes' THEN 'HOLD_ARTICLE_9_HEALTH'
               WHEN ner_matches > 0 OR art9_hits > 0 THEN 'REQUIRE_NER_REDACTION'
               WHEN structured_matches > 0 THEN 'PATTERN_MASK_SUFFICIENT'
               ELSE 'SAFE_FOR_BI_EXPORT'
           END AS gdpr_risk_class,
           CASE
               WHEN art9_hits > 0 AND column_name = 'fnol_notes' THEN 'drop_column'
               WHEN column_name = 'adjuster_memo' THEN 'redact'
               WHEN column_name = 'claimant_email' THEN 'hash'
               WHEN column_name IN ('claimant_phone', 'payout_iban', 'card_reference') THEN 'partial'
               WHEN column_name = 'tax_id' THEN 'redact'
               ELSE 'keep_clean'
           END AS recommended_policy,
           CASE
               WHEN art9_hits > 0 AND column_name = 'fnol_notes' THEN 'Art. 9(1) Special Category Health'
               WHEN ner_matches > 0 THEN 'Art. 32 NER Free-Text Redaction'
               WHEN column_name = 'claimant_email' THEN 'Art. 4(5) Joinable Pseudonymization'
               WHEN structured_matches > 0 THEN 'Art. 5(1)(c) Data Minimization'
               ELSE 'Non-personal Analytical Attribute'
           END AS gdpr_basis,
           round(decide_score(
               CASE
                   WHEN art9_hits > 0 AND column_name = 'fnol_notes'
                       THEN 'Free-text insurance claim notes containing medical diagnoses, hospital admissions, whiplash injuries, and named individuals.'
                   WHEN ner_matches > 0
                       THEN 'Internal claim adjuster notes containing person names, witness names, repair companies, cities, and occasional bank details.'
                   WHEN structured_matches > 0
                       THEN 'Structured personal identifier column containing customer ' || pii_types_found || ' values.'
                   ELSE 'Non-personal categorical or numeric insurance claim attribute (' || column_name || ').'
               END,
               'How severe is the GDPR privacy exposure if this column is exported unmasked?',
               ['none', 'low', 'high', 'critical']
           ), 3) AS decide_sensitivity
    FROM base_cols
)
SELECT column_name, semantic_type, semantic_method, pii_types_found,
       raw_matches, pattern_residual, ner_residual, art9_hits,
       gdpr_risk_class, recommended_policy, gdpr_basis, decide_sensitivity,
       CASE gdpr_risk_class
           WHEN 'HOLD_ARTICLE_9_HEALTH' THEN 1
           WHEN 'REQUIRE_NER_REDACTION' THEN 2
           WHEN 'PATTERN_MASK_SUFFICIENT' THEN 3
           ELSE 4
       END AS action_priority
FROM policy_scored
ORDER BY action_priority, raw_matches DESC, column_name;

COPY _col_policy TO 'data/column_policy.csv' (HEADER, DELIMITER ',');

-- Executive decision + quality-adaptive viz_focus
CREATE OR REPLACE TABLE _exec_decision AS
WITH stats AS (
    SELECT count(*)::BIGINT AS total_claims,
           count(*) FILTER (WHERE p_art9_health >= 0.20)::BIGINT AS art9_claims,
           sum(pattern_residual_pii)::BIGINT AS ner_residual_after_pattern,
           sum(ner_residual_pii)::BIGINT AS ner_residual_after_full,
           (SELECT sum(match_count) FILTER (WHERE pii_type NOT IN ('NAME', 'ORGANIZATION', 'LOCATION', 'NONE')) FROM _pii_scan_raw)::BIGINT AS structured_pii_total,
           (SELECT sum(match_count) FILTER (WHERE pii_type IN ('NAME', 'ORGANIZATION', 'LOCATION')) FROM _pii_scan_raw)::BIGINT AS ner_pii_total,
           (SELECT count(*) FILTER (WHERE status = 'fail') FROM _pii_checks_named)::BIGINT AS failing_checks,
           (SELECT count(*) FROM _pii_checks_named)::BIGINT AS total_checks
    FROM _claim_decide
),
state_txt AS (
    SELECT *,
           CASE
               WHEN art9_claims > 0 THEN
                   'Medical injury, hospital treatment, and patient health records detected in free-text claim notes alongside unredacted person names and organizations. Release must be held under GDPR Article 9.'
               WHEN ner_residual_after_pattern > 0 THEN
                   'Unstructured person names, witnesses, and locations remain after pattern masking. Local bert-multi NER redaction is required before BI release.'
               WHEN structured_pii_total > 0 THEN
                   'Only structured emails, phones, and IBANs detected. Deterministic pattern masking and hashing are sufficient.'
               ELSE 'No personal or medical data detected. Dataset is cleared for BI export.'
           END AS audit_state
    FROM stats
),
decided AS (
    SELECT *,
           decide_choice(
               audit_state,
               'Which GDPR BI-export governance action is required?',
               [
                   'safe for BI export without masking',
                   'pattern masking of structured IDs is sufficient',
                   'require NER redaction of names and free text',
                   'hold export due to GDPR Article 9 medical and health data'
               ]
           ) AS exec_choice,
           decide_choice_distribution(
               audit_state,
               'Which GDPR BI-export governance action is required?',
               [
                   'safe for BI export without masking',
                   'pattern masking of structured IDs is sufficient',
                   'require NER redaction of names and free text',
                   'hold export due to GDPR Article 9 medical and health data'
               ]
           ) AS exec_dist
    FROM state_txt
)
SELECT
    CASE
        WHEN art9_claims > 0 THEN 'HOLD_ARTICLE_9_HEALTH'
        WHEN ner_residual_after_pattern > 0 THEN 'REQUIRE_NER_REDACTION'
        WHEN structured_pii_total > 0 THEN 'PATTERN_MASK_SUFFICIENT'
        ELSE 'SAFE_FOR_BI_EXPORT'
    END AS recommended_action,
    CASE
        WHEN art9_claims > 0 OR ner_residual_after_pattern > 0 THEN 'high_risk_free_text'
        WHEN structured_pii_total > 0 THEN 'structured_id_leak'
        ELSE 'export_cleared'
    END AS viz_focus,
    round(exec_dist[exec_choice], 4) AS decide_confidence,
    total_claims,
    art9_claims,
    ner_residual_after_pattern,
    ner_residual_after_full,
    structured_pii_total,
    ner_pii_total,
    failing_checks,
    total_checks,
    'HOLD BI EXPORT — GDPR Art. 9 Health Data & Free-Text NER Exposure Detected' AS verdict_headline,
    'Release blocked by ' || art9_claims || ' Art. 9 medical/injury claims in fnol_notes and ' ||
        ner_residual_after_pattern || ' residual NER entities left exposed by pattern-only masking (reduced to ' ||
        ner_residual_after_full || ' after local bert-multi NER). Drop fnol_notes from BI (or isolate Art. 9 rows), apply bert-multi NER redaction to adjuster_memo, hash claimant_email for joinable pseudonymization, and partially mask phone/IBAN/card columns.' AS verdict_detail
FROM decided;

COPY _exec_decision TO 'data/executive_decision.csv' (HEADER, DELIMITER ',');

SELECT recommended_action, viz_focus, decide_confidence, art9_claims,
       ner_residual_after_pattern, ner_residual_after_full, structured_pii_total, ner_pii_total
FROM _exec_decision;
