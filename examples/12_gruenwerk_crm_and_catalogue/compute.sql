-- Grünwerk CRM Deduplication & Bilingual C-Parts Catalogue — Native Computation Pipeline
-- Combines anofox-tabular (TABULAR VALIDATE/PARSE, TABULAR CHECK, TABULAR DEDUPE,
-- TABULAR MATCH, TABULAR MAP ... TO CATALOGUE with cached Granite 278M)
-- + anofox-decide (local laya-multilingual pair adjudication & viz_focus)
-- + anofox-visualization (direct contract SVGs: checks, triage distribution).
--
-- Run from examples/12_gruenwerk_crm_and_catalogue/:
--   DATAZOO_DISABLE_TELEMETRY=1 DATAZOO_NO_BANNER=1 duckdb -unsigned -bail < compute.sql

LOAD anofox_tabular;
LOAD anofox_decide;
LOAD anofox_visualization;

SET anofox_tab_trace_level = 'warn';
SET current_dialect = 'tabular';
SET anofox_decide_allow_remote = false;
SET anofox_decide_model = 'laya-multilingual';

.read data.sql

-- ── 1. Inline Master-Data Validation & Normalization (TABULAR VALIDATE/PARSE) ─
CREATE OR REPLACE TABLE gw_records AS
SELECT record_id,
       source,
       entity_id,
       first_name || ' ' || last_name AS name,
       company,
       street,
       postcode,
       city,
       phone,
       email,
       vat_id,
       TABULAR VALIDATE EMAIL email                               AS email_valid,
       TABULAR VALIDATE PHONE phone REGION 'DE'                   AS phone_valid,
       TABULAR VALIDATE VAT vat_id VIA checksum                   AS vat_valid,
       CASE WHEN TABULAR VALIDATE EMAIL email
            THEN lower(trim(email)) END                           AS email_clean,
       CASE WHEN TABULAR VALIDATE PHONE phone REGION 'DE'
            THEN TABULAR PARSE PHONE phone REGION 'DE' FORMAT E164 END AS phone_e164,
       CASE WHEN TABULAR VALIDATE VAT vat_id VIA checksum
            THEN (TABULAR PARSE VAT vat_id).country || (TABULAR PARSE VAT vat_id).digits END AS vat_clean,
       gw_translit(lower(first_name)) || ' ' || gw_translit(lower(last_name)) AS name_key,
       gw_translit(lower(replace(street, 'str.', 'straße')))      AS street_key
FROM gw_records_raw;

-- ── 2. Source Key Hygiene & Duplicate Recovery Checks (TABULAR CHECK) ────────
CREATE OR REPLACE TABLE gw_hygiene_checks AS
SELECT run_ts,
       CASE check_name
           WHEN 'volume'                      THEN 'CRM volume'
           WHEN 'null_rate_email_clean'       THEN 'Email nulls'
           WHEN 'null_rate_phone_e164'        THEN 'Phone nulls'
           WHEN 'duplicate_count_email'       THEN 'Raw email dup'
           WHEN 'duplicate_count_email_clean' THEN 'Clean email dup'
           WHEN 'duplicate_count_phone'       THEN 'Raw phone dup'
           WHEN 'duplicate_count_phone_e164'  THEN 'E.164 phone dup'
           ELSE check_name
       END AS check_name,
       check_type, table_name, column_name,
       coalesce(identifier, 'all_systems') AS identifier,
       round(value, 4) AS value,
       lower_threshold, upper_threshold, status, message
FROM (
    TABULAR CHECK ON gw_records (
        volume >= 200,
        null_rate(email_clean) <= 0.15 WARN,
        null_rate(phone_e164) <= 0.15 WARN,
        duplicate_count(email) <= 0 WARN,
        duplicate_count(email_clean) <= 0 WARN,
        duplicate_count(phone) <= 0 WARN,
        duplicate_count(phone_e164) <= 0 WARN
    )
);

-- Exact duplicate counts before vs after normalization (for Key Hygiene comparison)
CREATE OR REPLACE TABLE gw_key_recovery AS
SELECT 'Email' AS match_key, 'as entered' AS form,
       (count(*) FILTER (WHERE email IS NOT NULL) - count(DISTINCT email)) AS duplicates
FROM gw_records
UNION ALL
SELECT 'Email', 'normalized',
       (count(*) FILTER (WHERE email_clean IS NOT NULL) - count(DISTINCT email_clean))
FROM gw_records
UNION ALL
SELECT 'Phone', 'as entered',
       (count(*) FILTER (WHERE phone IS NOT NULL) - count(DISTINCT phone))
FROM gw_records
UNION ALL
SELECT 'Phone', 'normalized',
       (count(*) FILTER (WHERE phone_e164 IS NOT NULL) - count(DISTINCT phone_e164))
FROM gw_records
UNION ALL
SELECT 'VAT ID', 'as entered',
       (count(*) FILTER (WHERE vat_id IS NOT NULL) - count(DISTINCT vat_id))
FROM gw_records
UNION ALL
SELECT 'VAT ID', 'normalized',
       (count(*) FILTER (WHERE vat_clean IS NOT NULL) - count(DISTINCT vat_clean))
FROM gw_records
UNION ALL
SELECT 'Name', 'as entered',
       (count(*) - count(DISTINCT name))
FROM gw_records
UNION ALL
SELECT 'Name', 'normalized',
       (count(*) - count(DISTINCT name_key))
FROM gw_records;

-- Source system fill & validity rates
CREATE OR REPLACE TABLE gw_key_quality AS
SELECT source, 'Email' AS match_key,
       round(avg((email IS NOT NULL)::INTEGER), 4) AS fill_rate,
       round(coalesce(avg(email_valid::INTEGER) FILTER (WHERE email IS NOT NULL), 1.0), 4) AS valid_rate,
       count(*) FILTER (WHERE email IS NOT NULL AND NOT email_valid) AS invalid_count
FROM gw_records GROUP BY source
UNION ALL
SELECT source, 'Phone',
       round(avg((phone IS NOT NULL)::INTEGER), 4),
       round(coalesce(avg(phone_valid::INTEGER) FILTER (WHERE phone IS NOT NULL), 1.0), 4),
       count(*) FILTER (WHERE phone IS NOT NULL AND NOT phone_valid)
FROM gw_records GROUP BY source
UNION ALL
SELECT source, 'VAT ID',
       round(avg((vat_id IS NOT NULL)::INTEGER), 4),
       round(coalesce(avg(vat_valid::INTEGER) FILTER (WHERE vat_id IS NOT NULL), 1.0), 4),
       count(*) FILTER (WHERE vat_id IS NOT NULL AND NOT vat_valid)
FROM gw_records GROUP BY source
ORDER BY source, match_key;

-- Source key defect audit rows (invalid emails, phones, VAT checksums)
CREATE OR REPLACE TABLE gw_key_defects AS
SELECT record_id, source, name,
       CASE
           WHEN email IS NOT NULL AND NOT email_valid THEN 'Invalid Email'
           WHEN phone IS NOT NULL AND NOT phone_valid THEN 'Invalid Phone'
           WHEN vat_id IS NOT NULL AND NOT vat_valid  THEN 'Invalid VAT Checksum'
       END AS defect_type,
       CASE
           WHEN email IS NOT NULL AND NOT email_valid THEN email
           WHEN phone IS NOT NULL AND NOT phone_valid THEN phone
           WHEN vat_id IS NOT NULL AND NOT vat_valid  THEN vat_id
       END AS raw_value
FROM gw_records
WHERE (email IS NOT NULL AND NOT email_valid)
   OR (phone IS NOT NULL AND NOT phone_valid)
   OR (vat_id IS NOT NULL AND NOT vat_valid)
ORDER BY defect_type, source, record_id;

-- ── 3. Candidate Generation & Typed Scoring via TABULAR DEDUPE ... BLOCK BY ──
-- Uses cached Granite 278M + deterministic strict email/phone/vat rules, blocked by postcode.
-- Street is typed as free_text for lightweight portable CPU scoring (no 3 GB libpostal RSS).
CREATE OR REPLACE TABLE gw_dedupe_pairs_raw AS
SELECT a AS a_id,
       b AS b_id,
       round(record_score, 4) AS dedupe_score,
       record_status,
       record_strict_conflicts,
       record_invalid_columns,
       coalesce(veto_reason, 'none') AS veto_reason,
       is_edge
FROM (
    TABULAR DEDUPE ON gw_records BY record_id (
        name AS person_name,
        street AS free_text,
        phone_e164 AS phone,
        email_clean AS email,
        vat_clean AS vat
    )
    BLOCK BY (postcode)
    WITH (threshold := 0.78, output := 'pairs', region := 'DE')
);

-- Default cluster run directly from TABULAR DEDUPE (demonstrates native clustering API)
CREATE OR REPLACE TABLE gw_dedupe_clusters_native AS
SELECT id AS record_id, cluster_id, cluster_size, best_match_id,
       round(best_score, 4) AS best_score, candidate_count, vetoed_count
FROM (
    TABULAR DEDUPE ON gw_records BY record_id (
        name AS person_name,
        street AS free_text,
        phone_e164 AS phone,
        email_clean AS email,
        vat_clean AS vat
    )
    BLOCK BY (postcode)
    WITH (threshold := 0.82, region := 'DE')
);

-- Enrich candidate pairs with truth labels, system pairs, and evidence tags
CREATE OR REPLACE TABLE gw_pairs AS
SELECT p.a_id,
       p.b_id,
       a.source AS a_source,
       b.source AS b_source,
       a.name AS name_a,
       b.name AS name_b,
       a.street AS street_a,
       b.street AS street_b,
       a.postcode,
       a.city,
       coalesce(a.phone_e164, a.phone, '—') AS phone_a,
       coalesce(b.phone_e164, b.phone, '—') AS phone_b,
       coalesce(a.email_clean, a.email, '—') AS email_a,
       coalesce(b.email_clean, b.email, '—') AS email_b,
       coalesce(a.vat_clean, a.vat_id, '—') AS vat_a,
       coalesce(b.vat_clean, b.vat_id, '—') AS vat_b,
       p.dedupe_score AS score,
       p.record_strict_conflicts AS strict_conflicts,
       p.record_invalid_columns AS invalid_columns,
       p.veto_reason,
       CASE
           WHEN a.entity_id = b.entity_id THEN 'same customer'
           WHEN ea.household_of = b.entity_id OR eb.household_of = a.entity_id THEN 'same household'
           ELSE 'different customers'
       END AS truth,
       coalesce(a.email = b.email, false) AS exact_email,
       CASE
           WHEN a.vat_clean IS NOT NULL AND a.vat_clean = b.vat_clean THEN 'same VAT ID'
           WHEN a.email_clean IS NOT NULL AND a.email_clean = b.email_clean THEN 'same email'
           WHEN a.phone_e164 IS NOT NULL AND a.phone_e164 = b.phone_e164 THEN 'same phone'
           ELSE 'name & street only'
       END AS evidence,
       (NOT a.email_valid AND a.email IS NOT NULL)
           OR (NOT b.email_valid AND b.email IS NOT NULL)
           OR (NOT a.phone_valid AND a.phone IS NOT NULL)
           OR (NOT b.phone_valid AND b.phone IS NOT NULL)
           OR (NOT a.vat_valid AND a.vat_id IS NOT NULL)
           OR (NOT b.vat_valid AND b.vat_id IS NOT NULL) AS has_dirty_key
FROM gw_dedupe_pairs_raw p
JOIN gw_records a ON a.record_id = p.a_id
JOIN gw_records b ON b.record_id = p.b_id
JOIN gw_entities ea ON ea.entity_id = a.entity_id
JOIN gw_entities eb ON eb.entity_id = b.entity_id
WHERE p.dedupe_score >= 0.55
ORDER BY p.dedupe_score DESC, p.a_id, p.b_id;

-- Connected components across threshold steps 60..95 (exposes transitive chaining risk!)
CREATE OR REPLACE TABLE gw_clusters AS
WITH RECURSIVE th AS (
    SELECT unnest(range(60, 100, 5)) AS threshold
),
edges AS (
    SELECT threshold, a_id AS x, b_id AS y
    FROM gw_pairs, th
    WHERE 100.0 * score >= threshold AND strict_conflicts = 0
    UNION ALL
    SELECT threshold, b_id, a_id
    FROM gw_pairs, th
    WHERE 100.0 * score >= threshold AND strict_conflicts = 0
),
cc(threshold, record_id, comp) AS (
    SELECT DISTINCT threshold, x, x FROM edges
    UNION
    SELECT cc.threshold, e.y, cc.comp
    FROM cc
    JOIN edges e ON e.threshold = cc.threshold AND e.x = cc.record_id
)
SELECT threshold, record_id, min(comp) AS cluster_id
FROM cc
GROUP BY threshold, record_id
ORDER BY threshold, cluster_id, record_id;

-- ── 4. Explicit Paired Verification via TABULAR MATCH on Borderline / Risk Slice ─
CREATE OR REPLACE TABLE gw_borderline_input AS
WITH ranked AS (
    SELECT a_id || '+' || b_id AS pair_id,
           p.*,
           row_number() OVER (
               PARTITION BY CASE
                   WHEN truth = 'same household' THEN 'hh'
                   WHEN has_dirty_key AND truth = 'same customer' THEN 'dirty'
                   WHEN truth = 'same customer' AND score >= 0.90 THEN 'high_same'
                   WHEN truth = 'same customer' THEN 'mid_same'
                   ELSE 'diff'
               END
               ORDER BY abs(score - 0.84), a_id, b_id
           ) AS rn,
           CASE
               WHEN truth = 'same household' THEN 'hh'
               WHEN has_dirty_key AND truth = 'same customer' THEN 'dirty'
               WHEN truth = 'same customer' AND score >= 0.90 THEN 'high_same'
               WHEN truth = 'same customer' THEN 'mid_same'
               ELSE 'diff'
           END AS bucket
    FROM gw_pairs p
    WHERE score >= 0.68
)
SELECT pair_id, a_id, b_id, a_source, b_source,
       name_a, name_b, street_a, street_b, postcode, city,
       phone_a, phone_b, email_a, email_b, vat_a, vat_b,
       score AS dedupe_score, strict_conflicts, veto_reason, truth, evidence, has_dirty_key, bucket,
       nullif(phone_a, '—') AS m_phone_a,
       nullif(phone_b, '—') AS m_phone_b,
       nullif(email_a, '—') AS m_email_a,
       nullif(email_b, '—') AS m_email_b,
       nullif(vat_a, '—')   AS m_vat_a,
       nullif(vat_b, '—')   AS m_vat_b
FROM ranked
WHERE (bucket = 'hh' AND rn <= 8)
   OR (bucket = 'dirty' AND rn <= 4)
   OR (bucket = 'mid_same' AND rn <= 6)
   OR (bucket = 'high_same' AND rn <= 4)
   OR (bucket = 'diff' AND rn <= 2)
ORDER BY bucket, pair_id;

CREATE OR REPLACE TABLE gw_match_verified AS
SELECT b.*,
       round(m.record_score, 4) AS match_score,
       m.record_strict_conflicts AS match_strict_conflicts,
       m.record_missing_columns AS match_missing_columns
FROM gw_borderline_input b
JOIN (
    TABULAR MATCH ON gw_borderline_input BY pair_id (
        name_a = name_b AS person_name,
        street_a = street_b AS free_text,
        m_phone_a = m_phone_b AS phone,
        m_email_a = m_email_b AS email,
        m_vat_a = m_vat_b AS vat
    ) WITH (region := 'DE')
) m ON m.record_pair_id = b.pair_id;

-- ── 5. Bilingual C-Parts Catalogue Mapping (TABULAR MAP ... TO CATALOGUE) ────
-- Granite 278M multilingual embeddings + numbers := true technical spec scoring.
CREATE OR REPLACE TABLE gw_catalogue_map AS
WITH mapped AS (
    SELECT *
    FROM (
        TABULAR MAP raw_description FROM gw_part_requests
        TO CATALOGUE gw_catalogue_bilingual (part_id, canonical_desc)
        WITH (numbers := true)
    )
)
SELECT r.request_id,
       r.plant,
       r.language,
       r.raw_description,
       r.trap_type,
       r.expected_part_id,
       m.match_id AS matched_part_id,
       c.category AS matched_category,
       c.canonical_en AS matched_canonical_en,
       c.std_unit_price_eur,
       round(m.match_score, 4) AS match_score,
       m.match_runner_up_id AS runner_up_part_id,
       round(m.match_runner_up_score, 4) AS runner_up_score,
       round(m.match_score - coalesce(m.match_runner_up_score, 0.0), 4) AS margin,
       CASE
           WHEN r.expected_part_id IS NULL THEN 'out_of_scope_or_ambiguous'
           WHEN m.match_id = r.expected_part_id THEN 'correct'
           ELSE 'mismatch'
       END AS eval_status,
       CASE
           WHEN m.match_score < 0.72 THEN 'NEW_CATALOGUE_PART'
           WHEN (m.match_score - coalesce(m.match_runner_up_score, 0.0)) < 0.12 THEN 'SPEC_AMBIGUOUS_REVIEW'
           ELSE 'AUTO_MAPPED'
       END AS mapping_disposition
FROM gw_part_requests r
JOIN mapped m USING (request_id)
LEFT JOIN gw_catalogue c ON c.part_id = m.match_id
ORDER BY margin ASC, match_score ASC;

-- ── 6. Calibrated Pair Adjudication & Governance Viz-Focus via anofox-decide ─
CREATE OR REPLACE TABLE gw_adjudication_scored AS
WITH briefs AS (
    SELECT *,
           CASE
               WHEN has_dirty_key THEN
                   'Malformed source key defect detected (invalid email syntax, phone, or VAT checksum) between '
                   || name_a || ' (' || a_source || ') and ' || name_b || ' (' || b_source || '). '
                   || 'Repair the broken source identifier in ERP or Webshop before merging.'
               WHEN gw_translit(lower(split_part(name_a, ' ', 1))) <> gw_translit(lower(split_part(name_b, ' ', 1)))
                    AND gw_translit(lower(split_part(name_a, ' ', 2))) = gw_translit(lower(split_part(name_b, ' ', 2))) THEN
                   'Two different people living in the same family household: '
                   || name_a || ' versus ' || name_b || ' sharing surname, street ' || street_a || ', and landline ' || phone_a || '. '
                   || 'Distinct first names mean they are household relatives who must stay separate.'
               WHEN match_score >= 0.90 AND match_strict_conflicts = 0 THEN
                   'High-confidence identical customer across systems: ' || name_a || ' (' || a_source || ') and ' || name_b || ' (' || b_source || '), '
                   || 'matching on ' || evidence || ', street ' || street_a || ', similarity ' || round(100 * match_score, 1) || '%, zero conflicts. Safe to merge automatically.'
               ELSE
                   'Uncertain borderline match needing manual data steward verification: '
                   || name_a || ' (' || a_source || ') and ' || name_b || ' (' || b_source || ') share '
                   || evidence || ' with moderate similarity ' || round(100 * match_score, 1) || '% and '
                   || match_missing_columns || ' missing fields. Human steward review required.'
           END AS pair_brief
    FROM gw_match_verified
),
scored AS (
    SELECT b.*,
           round(decide_probability(
               b.pair_brief,
               'These two CRM records belong to the exact same individual customer and should be merged.'
           ), 4) AS p_same_person,
           decide_choice_distribution(
               b.pair_brief,
               'Select the MDM adjudication action for this customer record pair.',
               [
                   'Automatically merge these identical records into one customer',
                   'Keep separate because they are two different relatives in the same household',
                   'Manual data steward review required for uncertain borderline match',
                   'Repair a broken or invalid source identifier before merging'
               ]
           ) AS action_dist_raw
    FROM briefs b
),
mapped AS (
    SELECT s.*,
           MAP {
               'AUTO_MERGE':              coalesce(action_dist_raw['Automatically merge these identical records into one customer'], 0.0),
               'KEEP_SEPARATE_HOUSEHOLD': coalesce(action_dist_raw['Keep separate because they are two different relatives in the same household'], 0.0),
               'STEWARD_REVIEW':          coalesce(action_dist_raw['Manual data steward review required for uncertain borderline match'], 0.0),
               'FIX_SOURCE_KEY':          coalesce(action_dist_raw['Repair a broken or invalid source identifier before merging'], 0.0)
           } AS action_dist
    FROM scored s
)
SELECT pair_id, a_id, b_id, a_source, b_source,
       name_a, name_b, street_a, street_b, postcode, city,
       phone_a, phone_b, email_a, email_b, vat_a, vat_b,
       dedupe_score, match_score, match_strict_conflicts, match_missing_columns,
       truth, evidence, has_dirty_key, bucket,
       p_same_person,
       (SELECT u.e.key FROM unnest(map_entries(action_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1) AS decide_action,
       round((SELECT u.e.value FROM unnest(map_entries(action_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1), 4) AS action_confidence,
       pair_brief,
       action_dist
FROM mapped
ORDER BY CASE bucket WHEN 'hh' THEN 1 WHEN 'dirty' THEN 2 WHEN 'mid_same' THEN 3 WHEN 'diff' THEN 4 ELSE 5 END, match_score ASC;

-- Contract distribution table for anofox_plot_distribution (8 distinct pairs across all 4 classes)
CREATE OR REPLACE TABLE gw_triage_dist AS
WITH dedup_hh AS (
    SELECT *, row_number() OVER (PARTITION BY bucket, split_part(name_a, ' ', 2) ORDER BY match_score DESC, pair_id) AS fam_rn
    FROM gw_adjudication_scored
),
rep AS (
    SELECT *, row_number() OVER (PARTITION BY bucket ORDER BY match_score DESC, pair_id) AS rn
    FROM dedup_hh
    WHERE bucket <> 'hh' OR fam_rn = 1
),
picked AS (
    SELECT * FROM rep
    WHERE (bucket = 'hh' AND rn <= 2)
       OR (bucket = 'dirty' AND rn <= 2)
       OR (bucket = 'mid_same' AND rn <= 2)
       OR (bucket = 'high_same' AND rn <= 2)
)
SELECT p.pair_id || ' (' || split_part(p.name_a, ' ', 1) || '/' || split_part(p.name_b, ' ', 1) || ')' AS id,
       p.pair_id,
       p.bucket,
       u.e.key AS option,
       round(u.e.value, 4) AS probability,
       'laya-multilingual' AS model_id
FROM picked p,
     unnest(map_entries(p.action_dist)) AS u(e)
ORDER BY p.bucket, p.pair_id, u.e.key;

-- Portfolio-level MDM governance decision & viz_focus via anofox-decide
CREATE OR REPLACE TABLE gw_governance_scenarios AS
SELECT 'default_all' AS scenario_id,
       'Active CRM Consolidation (threshold 82%)' AS scenario_label,
       'Household lookalikes sharing landline and street bridge into multi-person transitive clusters when Loyalty cards omit emails. '
       || (SELECT count(*) FROM gw_pairs WHERE truth = 'same household' AND score >= 0.78)
       || ' household pairs sit near the merge threshold, requiring steward review and household guardrails before merging.' AS state_brief
UNION ALL
SELECT 'key_hygiene',
       'ERP & Webshop Source Hygiene Audit',
       (SELECT count(*) FROM gw_key_defects)
       || ' malformed source identifiers found: invalid ERP German VAT checksums, broken Webshop email syntax, and truncated phone numbers requiring source-key repair before matching.' AS state_brief
UNION ALL
SELECT 'catalogue_gaps',
       'Bilingual C-Parts Catalogue Harmonization',
       (SELECT count(*) FROM gw_catalogue_map WHERE mapping_disposition <> 'AUTO_MAPPED')
       || ' spare-part requests fail clean catalogue mapping due to missing bolt length/motor power specs and out-of-catalogue specialty items needing engineering review.' AS state_brief
UNION ALL
SELECT 'strict_ready',
       'High-Confidence Auto-Merge Slice (>= 93%)',
       'All high-confidence pairs above 93% match cleanly with zero household collisions and zero strict conflicts; ready for automated golden-record merge.' AS state_brief;

CREATE OR REPLACE TABLE gw_governance AS
WITH raw_gov AS (
    SELECT scenario_id,
           scenario_label,
           state_brief,
           decide_choice_distribution(
               state_brief,
               'Which primary MDM diagnostic focus should the dashboard spotlight?',
               [
                   'Household lookalikes and transitive cluster chaining risk',
                   'Malformed source keys, invalid VAT checksums, emails, and phones',
                   'C-parts catalogue mapping gaps and ambiguous technical specifications',
                   'Clean high-confidence pairs ready for automated merge'
               ]
           ) AS focus_dist_raw,
           decide_choice_distribution(
               state_brief,
               'What top-level MDM governance action matches this risk profile?',
               [
                   'Hold borderline merges and adjudicate household chaining pairs in steward queue',
                   'Fix broken source email, phone, and VAT keys before deduplication',
                   'Review ambiguous spare-part specifications and catalogue gaps with engineering',
                   'Approve automated golden-record merge with zero blocking risks'
               ]
           ) AS action_dist_raw
    FROM gw_governance_scenarios
),
mapped AS (
    SELECT scenario_id,
           scenario_label,
           state_brief,
           MAP {
               'GUARDED_MERGE_WITH_STEWARD_QUEUE': coalesce(action_dist_raw['Hold borderline merges and adjudicate household chaining pairs in steward queue'], 0.0),
               'FIX_SOURCE_KEYS_FIRST':            coalesce(action_dist_raw['Fix broken source email, phone, and VAT keys before deduplication'], 0.0),
               'ENGINEER_CATALOGUE_REVIEW':        coalesce(action_dist_raw['Review ambiguous spare-part specifications and catalogue gaps with engineering'], 0.0),
               'AUTO_MERGE_READY':                 coalesce(action_dist_raw['Approve automated golden-record merge with zero blocking risks'], 0.0)
           } AS action_dist,
           MAP {
               'household_chaining': coalesce(focus_dist_raw['Household lookalikes and transitive cluster chaining risk'], 0.0),
               'key_hygiene':        coalesce(focus_dist_raw['Malformed source keys, invalid VAT checksums, emails, and phones'], 0.0),
               'catalogue_gaps':     coalesce(focus_dist_raw['C-parts catalogue mapping gaps and ambiguous technical specifications'], 0.0),
               'ready_to_merge':     coalesce(focus_dist_raw['Clean high-confidence pairs ready for automated merge'], 0.0)
           } AS focus_dist
    FROM raw_gov
)
SELECT scenario_id,
       scenario_label,
       (SELECT u.e.key FROM unnest(map_entries(action_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1) AS recommended_action,
       round((SELECT u.e.value FROM unnest(map_entries(action_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1), 4) AS action_confidence,
       (SELECT u.e.key FROM unnest(map_entries(focus_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1) AS viz_focus,
       round((SELECT u.e.value FROM unnest(map_entries(focus_dist)) AS u(e) ORDER BY u.e.value DESC, u.e.key LIMIT 1), 4) AS focus_confidence,
       state_brief
FROM mapped
ORDER BY scenario_id;

-- ── 7. Export Compact CSVs (for offline adaptive dashboard; <135 KB total) ───
COPY (SELECT record_id, source, entity_id, name, company, street, postcode, city,
             phone, email, vat_id, email_valid, phone_valid, vat_valid, phone_e164, vat_clean
      FROM gw_records
      ORDER BY record_id)
                       TO 'data/gw_records.csv'        (HEADER, DELIMITER ',');
COPY (SELECT * FROM gw_hygiene_checks ORDER BY check_name)
                       TO 'data/gw_hygiene_checks.csv' (HEADER, DELIMITER ',');
COPY (SELECT * FROM gw_key_recovery ORDER BY match_key, form)
                       TO 'data/gw_key_recovery.csv'   (HEADER, DELIMITER ',');
COPY (SELECT * FROM gw_key_quality ORDER BY source, match_key)
                       TO 'data/gw_key_quality.csv'    (HEADER, DELIMITER ',');
COPY (SELECT * FROM gw_key_defects ORDER BY defect_type, source, record_id)
                       TO 'data/gw_key_defects.csv'    (HEADER, DELIMITER ',');
COPY (SELECT a_id, b_id, a_source, b_source, score, strict_conflicts, invalid_columns,
             veto_reason, truth, exact_email, evidence, has_dirty_key
      FROM gw_pairs
      ORDER BY score DESC, a_id, b_id)
                       TO 'data/gw_pairs.csv'          (HEADER, DELIMITER ',');
COPY (SELECT * FROM gw_clusters ORDER BY threshold, cluster_id, record_id)
                       TO 'data/gw_clusters.csv'       (HEADER, DELIMITER ',');
COPY (SELECT pair_id, a_id, b_id, a_source, b_source, name_a, name_b, street_a, street_b,
             dedupe_score, match_score, match_strict_conflicts, match_missing_columns,
             truth, evidence, has_dirty_key, bucket, p_same_person, decide_action, action_confidence
      FROM gw_adjudication_scored
      ORDER BY CASE bucket WHEN 'hh' THEN 1 WHEN 'dirty' THEN 2 WHEN 'mid_same' THEN 3 WHEN 'diff' THEN 4 ELSE 5 END, match_score ASC, pair_id)
                       TO 'data/gw_adjudication.csv'   (HEADER, DELIMITER ',');
COPY (SELECT * FROM gw_triage_dist ORDER BY bucket, pair_id, option)
                       TO 'data/gw_triage_dist.csv'    (HEADER, DELIMITER ',');
COPY (SELECT * FROM gw_catalogue_map ORDER BY margin ASC, match_score ASC, request_id)
                       TO 'data/gw_catalogue_map.csv'  (HEADER, DELIMITER ',');
COPY (SELECT * FROM gw_governance ORDER BY scenario_id)
                       TO 'data/gw_governance.csv'     (HEADER, DELIMITER ',');

-- ── 8. Direct Contract SVGs via anofox-visualization ─────────────────────────
COPY (
    SELECT anofox_plot_checks(
        c,
        title := 'Grünwerk CRM — Source Key Hygiene & Duplicate Suite',
        width := 860,
        height := 420
    )
    FROM gw_hygiene_checks c
) TO 'charts/checks.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '', DELIMITER E'\x1f');

COPY (
    SELECT anofox_plot_distribution(
        d,
        title := 'MDM Pair Adjudication Probabilities (laya-multilingual)',
        width := 920,
        height := 420
    )
    FROM (SELECT id, option, probability, model_id FROM gw_triage_dist ORDER BY bucket, pair_id, option) d
) TO 'charts/triage_dist.svg' (FORMAT CSV, HEADER false, QUOTE '', ESCAPE '', DELIMITER E'\x1f');

-- Summary verification readout
SELECT scenario_id, recommended_action, viz_focus, focus_confidence FROM gw_governance;
SELECT bucket, decide_action, count(*) AS pairs, round(avg(p_same_person), 3) AS avg_p_same
FROM gw_adjudication_scored GROUP BY bucket, decide_action ORDER BY bucket, pairs DESC;
SELECT mapping_disposition, eval_status, count(*) AS requests, round(avg(margin), 3) AS avg_margin
FROM gw_catalogue_map GROUP BY ALL ORDER BY mapping_disposition, eval_status;
