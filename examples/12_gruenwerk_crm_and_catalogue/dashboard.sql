-- @title Grünwerk CRM Deduplication & Bilingual C-Parts Harmonization
-- @group Master data
-- @tags  tabular, decide, deduplication, catalogue, mdm
-- @description Quality-adaptive MDM dashboard: anofox-tabular dedupe/validate/C-parts map + anofox-decide household & chaining triage.
--
-- Offline-ready: reads precomputed CSVs from getvariable('anofox_data') (default 'data').
-- Validate:  dashboard --check dashboard.sql
-- Render:    dashboard --svg dashboard.sql preview.svg && dashboard dashboard.sql preview.html

SELECT 'anofox-tabular · anofox-decide · anofox-visualization'::BRAND;
SELECT 'Which duplicate customers & C-parts merge safely — and where is chaining risk?'::DASHBOARD_TITLE;
SELECT 'light'::THEME;

-- ── Offline Data Loading (portable via anofox_data variable) ─────────────────
CREATE OR REPLACE MACRO gw_path(f) AS
    coalesce(nullif(getvariable('anofox_data'), ''), 'data') || '/' || f;

CREATE OR REPLACE TABLE gw_records        AS FROM read_csv(gw_path('gw_records.csv'), types = {'postcode': 'VARCHAR'});
CREATE OR REPLACE TABLE gw_hygiene_checks AS FROM read_csv(gw_path('gw_hygiene_checks.csv'));
CREATE OR REPLACE TABLE gw_key_recovery   AS FROM read_csv(gw_path('gw_key_recovery.csv'));
CREATE OR REPLACE TABLE gw_key_quality    AS FROM read_csv(gw_path('gw_key_quality.csv'));
CREATE OR REPLACE TABLE gw_key_defects    AS FROM read_csv(gw_path('gw_key_defects.csv'));
CREATE OR REPLACE TABLE gw_pairs          AS FROM read_csv(gw_path('gw_pairs.csv'));
CREATE OR REPLACE TABLE gw_clusters       AS FROM read_csv(gw_path('gw_clusters.csv'));
CREATE OR REPLACE TABLE gw_adjudication   AS FROM read_csv(gw_path('gw_adjudication.csv'));
CREATE OR REPLACE TABLE gw_triage_dist    AS FROM read_csv(gw_path('gw_triage_dist.csv'));
CREATE OR REPLACE TABLE gw_catalogue_map  AS FROM read_csv(gw_path('gw_catalogue_map.csv'));
CREATE OR REPLACE TABLE gw_governance     AS FROM read_csv(gw_path('gw_governance.csv'));

-- ── Interactive Controls & Macros ────────────────────────────────────────────
CREATE OR REPLACE MACRO gw_t() AS coalesce(getvariable('threshold'), 82) / 100.0;
CREATE OR REPLACE MACRO gw_auto() AS greatest(coalesce(getvariable('auto_from'), 93) / 100.0, gw_t());
CREATE OR REPLACE MACRO gw_step() AS least(95, greatest(60, round(gw_t() * 20) * 5))::INTEGER;
CREATE OR REPLACE MACRO gw_margin() AS coalesce(getvariable('min_margin'), 12) / 100.0;
CREATE OR REPLACE MACRO gw_slice() AS coalesce(nullif(getvariable('governance_slice'), ''), 'default_all');
CREATE OR REPLACE MACRO gw_sysname(s) AS CASE s WHEN 'webshop' THEN 'Webshop' WHEN 'erp' THEN 'ERP' ELSE 'Loyalty' END;
CREATE OR REPLACE MACRO gw_sys(a, b) AS
    coalesce(len(getvariable('systems')) = 0
             OR (list_contains(getvariable('systems'), a) AND list_contains(getvariable('systems'), b)), true);

-- True duplicate pair count (for recall calculation) and precision/recall curve
CREATE OR REPLACE TABLE gw_true_pairs AS
SELECT sum(n * (n - 1) / 2)::BIGINT AS n
FROM (SELECT count(*) AS n FROM gw_records GROUP BY entity_id);

CREATE OR REPLACE TABLE gw_curve AS
SELECT t AS threshold,
       count(*) FILTER (WHERE 100.0 * score >= t AND strict_conflicts = 0 AND truth = 'same customer')
           / nullif(count(*) FILTER (WHERE 100.0 * score >= t AND strict_conflicts = 0), 0) AS precision,
       count(*) FILTER (WHERE 100.0 * score >= t AND strict_conflicts = 0 AND truth = 'same customer')
           / (SELECT n FROM gw_true_pairs) AS recall,
       count(*) FILTER (WHERE 100.0 * score >= t AND strict_conflicts = 0 AND truth = 'same household') AS household_pairs
FROM gw_pairs, range(60, 99) r(t)
GROUP BY t;

-- Active governance state (adapts to selected slice & live threshold risk)
CREATE OR REPLACE VIEW gw_active_gov AS
SELECT g.scenario_id,
       g.scenario_label,
       g.recommended_action,
       g.action_confidence,
       g.viz_focus,
       g.focus_confidence,
       g.state_brief,
       (SELECT count(*) FROM gw_pairs
        WHERE score >= gw_t() AND strict_conflicts = 0 AND truth = 'same household'
          AND gw_sys(gw_sysname(a_source), gw_sysname(b_source))) AS live_hh_risk,
       (SELECT count(*) FROM gw_key_defects) AS defect_keys,
       (SELECT count(*) FROM gw_catalogue_map
        WHERE match_score < 0.72 OR margin < gw_margin()) AS cat_review_count
FROM gw_governance g
WHERE g.scenario_id = gw_slice();

-- ── Header: Adaptive Executive Verdict Banner, Controls, KPI Strip ───────────
SELECT 12::COL;
SELECT (
    CASE
        WHEN (SELECT live_hh_risk FROM gw_active_gov) >= 8 AND gw_slice() = 'default_all'
        THEN '### [HOLD AUTO-MERGE · HIGH CHAINING RISK] Cutoff ' || round(100 * gw_t())::INTEGER || '% exposes ' || (SELECT live_hh_risk FROM gw_active_gov) || ' household pairs'
        WHEN (SELECT viz_focus FROM gw_active_gov) = 'household_chaining'
        THEN '### [GUARDED MERGE · HOUSEHOLD CHAINING SPOTLIGHT] Cutoff ' || round(100 * gw_t())::INTEGER || '%'
        WHEN (SELECT viz_focus FROM gw_active_gov) = 'key_hygiene'
        THEN '### [FIX SOURCE KEYS FIRST] ERP VAT, Phone & Webshop Email Hygiene'
        WHEN (SELECT viz_focus FROM gw_active_gov) = 'catalogue_gaps'
        THEN '### [CATALOGUE REVIEW] Ambiguous C-Part Specs & Novel SKUs'
        ELSE '### [MERGE READY] High-Confidence Auto-Merge Slice (>= ' || round(100 * gw_auto())::INTEGER || '%)'
    END || chr(10) || chr(10)
    || '**anofox-decide (`laya-multilingual`):** `'
    || (SELECT recommended_action FROM gw_active_gov)
    || '` · **Adaptive Spotlight (`viz_focus`):** `'
    || (SELECT viz_focus FROM gw_active_gov)
    || '` (**' || (SELECT round(100.0 * focus_confidence, 1) FROM gw_active_gov)
    || '%** confidence).' || chr(10) || chr(10)
    || '**Diagnosis:** ' || (SELECT state_brief FROM gw_active_gov)
)::MARKDOWN,
CASE
    WHEN (SELECT viz_focus FROM gw_active_gov) = 'ready_to_merge' THEN 'tip: MDM Governance Decision'
    ELSE 'caution: MDM Governance Decision'
END ::MARKDOWN_TONE;

SELECT 'Controls'::GROUP;
SELECT scenario_id AS governance_slice ::DROPDOWN, 'Governance focus slice' ::LABEL
FROM gw_governance
ORDER BY CASE scenario_id WHEN 'default_all' THEN 1 WHEN 'key_hygiene' THEN 2 WHEN 'catalogue_gaps' THEN 3 ELSE 4 END;
SELECT 82 AS threshold ::NUMBER, 'CRM match threshold (%)' ::LABEL;
SELECT 93 AS auto_from ::NUMBER, 'Auto-merge cutoff (%)' ::LABEL;
SELECT 12 AS min_margin ::NUMBER, 'C-part margin cutoff (×0.01)' ::LABEL;
SELECT gw_sysname(source) AS systems ::MULTISELECT, 'CRM systems' ::LABEL
FROM (VALUES ('webshop'), ('erp'), ('loyalty')) t(source);
SELECT 1::ENDGROUP;

SELECT 'MDM & Catalogue Health KPIs'::GROUP;
SELECT (SELECT count(*) FROM gw_records)
       - coalesce((SELECT count(*) - count(DISTINCT cluster_id) FROM gw_clusters WHERE threshold = gw_step()), 0) ::COMPACT,
       (SELECT count(*) FROM gw_records) ::DELTA_LOWER_GOOD,
       'vs 227 raw records' ::DELTA_LABEL,
       'Golden customers' ::LABEL;
SELECT round(100.0 * count(*) FILTER (WHERE truth = 'same customer') / nullif(count(*), 0), 1) ::PERCENT,
       '<85:bad; <92:warn; good' ::THRESHOLDS,
       'CRM match precision' ::LABEL
FROM gw_pairs WHERE score >= gw_t() AND strict_conflicts = 0 AND gw_sys(gw_sysname(a_source), gw_sysname(b_source));
SELECT count(*) ::METRIC,
       '=0:good; <=4:warn; bad' ::THRESHOLDS,
       'Household pairs at risk' ::LABEL
FROM gw_pairs WHERE score >= gw_t() AND strict_conflicts = 0 AND truth = 'same household' AND gw_sys(gw_sysname(a_source), gw_sysname(b_source));
SELECT count(*) ::METRIC,
       '>0:warn; good' ::THRESHOLDS,
       'Steward review pairs' ::LABEL
FROM gw_pairs WHERE score >= gw_t() AND score < gw_auto() AND strict_conflicts = 0 AND gw_sys(gw_sysname(a_source), gw_sysname(b_source));
SELECT (SELECT count(*) FROM gw_key_defects) ::METRIC,
       '>10:bad; >0:warn; good' ::THRESHOLDS,
       'Invalid source keys' ::LABEL;
SELECT round(100.0 * count(*) FILTER (WHERE match_score >= 0.72 AND margin >= gw_margin()) / count(*), 1) ::PERCENT,
       '<70:warn; good' ::THRESHOLDS,
       'C-parts auto-mapped' ::LABEL
FROM gw_catalogue_map;
SELECT 1::ENDGROUP;

-- ── Tab 1: Executive Overview & Chaining Risk Spotlight ──────────────────────
SELECT 'Overview & Chaining Risk'::TAB;

SELECT 12::COL;
SELECT (
    '**Why `anofox-tabular` + `anofox-decide` beat a single threshold:** `TABULAR DEDUPE ... BLOCK BY (postcode)` recovers cross-system umlaut/ALL-CAPS duplicates (`Mueller` ↔ `MÜLLER`), while strict email/VAT vetoes block obvious collisions. '
    || 'Yet household members sharing a landline where Loyalty omits email still cluster in the 75–88% band — `anofox-decide` adjudicates those borderline pairs into `KEEP_SEPARATE_HOUSEHOLD`, `FIX_SOURCE_KEY`, `STEWARD_REVIEW`, or `AUTO_MERGE` before clusters chain.'
)::MARKDOWN;

-- Row 1 Left (6 cols): Candidate Pair Scores by Truth (households wedged in borderline zone!)
SELECT 6::COL;
SELECT 300::HEIGHT;
SELECT floor(100.0 * score / 5) * 5 ::XAXIS,
       truth ::CATEGORY,
       count(*) ::BARCHART_STACKED,
       round(100.0 * gw_t()) ::XLINE,
       'same customer:good; same household:warn; different customers:#94a3b8' ::COLORS,
       'TABULAR DEDUPE pair scores (%) — households sit right on the merge cutoff' ::TITLE
FROM gw_pairs
WHERE gw_sys(gw_sysname(a_source), gw_sysname(b_source))
GROUP BY 1, truth
ORDER BY 1, CASE truth WHEN 'same customer' THEN 1 WHEN 'same household' THEN 2 ELSE 3 END;

-- Row 1 Right (6 cols): anofox-decide Pair Adjudication Breakdown (calibrated triage)
SELECT 6::COL;
SELECT 300::HEIGHT;
SELECT id ::XAXIS,
       option ::CATEGORY,
       round(100.0 * probability, 1) ::BARCHART_STACKED_PERCENT,
       1 ::FLIP,
       'KEEP_SEPARATE_HOUSEHOLD:bad; FIX_SOURCE_KEY:#eb6834; STEWARD_REVIEW:warn; AUTO_MERGE:good' ::COLORS,
       'anofox-decide pair triage probabilities across borderline cases' ::TITLE
FROM gw_triage_dist
ORDER BY CASE bucket WHEN 'hh' THEN 1 WHEN 'dirty' THEN 2 WHEN 'mid_same' THEN 3 ELSE 4 END,
         pair_id,
         CASE option WHEN 'KEEP_SEPARATE_HOUSEHOLD' THEN 1 WHEN 'FIX_SOURCE_KEY' THEN 2 WHEN 'STEWARD_REVIEW' THEN 3 ELSE 4 END;

-- Row 2 Left (6 cols): Chaining Risk by Threshold Step
SELECT 6::COL;
SELECT 280::HEIGHT;
WITH cl_stats AS (
    SELECT c.threshold,
           c.cluster_id,
           count(*) AS members,
           count(DISTINCT r.entity_id) AS real_people
    FROM gw_clusters c
    JOIN gw_records r USING (record_id)
    GROUP BY c.threshold, c.cluster_id
)
SELECT threshold ::XAXIS,
       metric ::CATEGORY,
       val ::BARCHART,
       gw_step() ::XLINE,
       'Mixed-person clusters:bad; Max cluster size:#2563eb' ::COLORS,
       'Chaining risk by threshold (%) — mixed-person blobs spike below 75%' ::TITLE
FROM (
    SELECT threshold, 'Max cluster size' AS metric, max(members)::DOUBLE AS val FROM cl_stats GROUP BY threshold
    UNION ALL
    SELECT threshold, 'Mixed-person clusters', count(*) FILTER (WHERE real_people > 1)::DOUBLE FROM cl_stats GROUP BY threshold
)
ORDER BY threshold, metric;

-- Row 2 Right (6 cols): Bilingual C-Parts Catalogue Mapping Quality (Granite 278M + numbers)
SELECT 6::COL;
SELECT 280::HEIGHT;
WITH cat_buckets AS (
    SELECT CASE
               WHEN match_score < 0.72 THEN 'Out of catalogue (<0.72)'
               WHEN margin < gw_margin() THEN 'Ambiguous spec (low margin)'
               ELSE 'Auto-mapped cleanly'
           END AS disposition,
           language,
           count(*) AS n
    FROM gw_catalogue_map
    GROUP BY 1, language
)
SELECT disposition ::XAXIS,
       language ::CATEGORY,
       n ::BARCHART_STACKED,
       'DE:#2563eb; EN:#1baf7a' ::COLORS,
       'C-parts mapping (45 EN/DE) — margin flags spec gaps' ::TITLE
FROM cat_buckets
ORDER BY sum(n) OVER (PARTITION BY disposition) DESC, language;

-- Bottom Full-Width Table (12 cols): Prioritized Steward Review & Adjudication Queue
SELECT 12::COL;
SELECT 'Action = KEEP_SEPARATE_HOUSEHOLD, Action = FIX_SOURCE_KEY'::FLAG;
SELECT 'none'::TOTALS;
SELECT 'Prioritized MDM Steward Queue (TABULAR MATCH + anofox-decide adjudication)' ::TITLE,
       pair_id AS "Pair" ::TABLE,
       decide_action AS "Action" ::BADGE,
       round(100.0 * p_same_person, 1) AS "P(same) %" ::PERCENT,
       round(100.0 * match_score, 1) AS "Match %" ::PLAIN,
       name_a || ' ↔ ' || name_b AS "Names (A ↔ B)",
       gw_sysname(a_source) || ' × ' || gw_sysname(b_source) AS "Systems",
       evidence AS "Evidence",
       truth AS "Ground Truth" ::BADGE
FROM gw_adjudication
WHERE gw_sys(gw_sysname(a_source), gw_sysname(b_source))
ORDER BY CASE decide_action
             WHEN 'KEEP_SEPARATE_HOUSEHOLD' THEN 1
             WHEN 'FIX_SOURCE_KEY' THEN 2
             WHEN 'STEWARD_REVIEW' THEN 3
             ELSE 4
         END,
         p_same_person ASC,
         pair_id;

-- ── Tab 2: Source Key Hygiene & Normalization ────────────────────────────────
SELECT 'Key Hygiene & Systems'::TAB;

SELECT 12::COL;
SELECT (
    '**Why `TABULAR VALIDATE` & `TABULAR PARSE` come first:** Raw `GROUP BY` misses cross-system matches because ERP formats phones `030/...` and VAT `DE 123 456 789` while Loyalty transliterates umlauts (`Mueller`) and drops half of emails. Normalizing phones to E.164 and verifying VAT checksums expands exact-key duplicate recovery and isolates **'
    || (SELECT count(*) FROM gw_key_defects) || ' malformed source keys**.'
)::MARKDOWN;

SELECT 6::COL;
SELECT 310::HEIGHT;
SELECT match_key ::XAXIS,
       form ::CATEGORY,
       duplicates ::BARCHART,
       'Exact duplicates found — raw vs. TABULAR PARSE normalized keys' ::TITLE
FROM gw_key_recovery
ORDER BY max(duplicates) OVER (PARTITION BY match_key) DESC, form;

SELECT 6::COL;
SELECT 310::HEIGHT;
SELECT match_key ::XAXIS,
       gw_sysname(source) ::YAXIS,
       round(100.0 * fill_rate, 1) ::HEATMAP,
       'percent'::YFORMAT,
       'Key fill rate (%) by source system — Loyalty rarely stores email' ::TITLE
FROM gw_key_quality
ORDER BY CASE source WHEN 'webshop' THEN 1 WHEN 'erp' THEN 2 ELSE 3 END, match_key;

SELECT 12::COL;
SELECT 'none'::TOTALS;
SELECT 'Malformed source keys caught by TABULAR VALIDATE (fix before merge)' ::TITLE,
       record_id AS "Record" ::TABLE,
       gw_sysname(source) AS "System",
       name AS "Customer Name",
       defect_type AS "Defect" ::BADGE,
       raw_value AS "Malformed Raw Value"
FROM gw_key_defects
ORDER BY defect_type, source, record_id;

-- ── Tab 3: Threshold Trade-Off & Cluster Audit ───────────────────────────────
SELECT 'Clusters & Chaining Audit'::TAB;

SELECT 6::COL;
SELECT 310::HEIGHT;
SELECT threshold ::XAXIS,
       metric ::CATEGORY,
       round(100.0 * val, 1) ::LINECHART,
       round(100.0 * gw_t()) ::XLINE,
       'percent'::YFORMAT,
       'Precision:#2563eb; Recall:#1baf7a' ::COLORS,
       'Precision & recall across thresholds — dashed line = active cutoff' ::TITLE
FROM (
    SELECT threshold, 'Precision' AS metric, precision AS val FROM gw_curve
    UNION ALL
    SELECT threshold, 'Recall', recall FROM gw_curve
)
ORDER BY metric, threshold;

SELECT 6::COL;
SELECT 310::HEIGHT;
SELECT threshold ::XAXIS,
       (SELECT count(*) FROM gw_records) - (count(*) - count(DISTINCT cluster_id)) ::LINECHART,
       gw_step() ::XLINE,
       (SELECT count(DISTINCT entity_id) FROM gw_records) ::REFLINE,
       'Golden customer count by threshold (reference line = 134 true entities)' ::TITLE
FROM gw_clusters
GROUP BY threshold
ORDER BY threshold;

SELECT 12::COL;
SELECT 'Cluster'::SUBTOTAL;
SELECT 'People > 1'::FLAG;
SELECT 'count'::TOTALS;
WITH c AS (
    SELECT c.cluster_id,
           c.record_id,
           count(*) OVER (PARTITION BY c.cluster_id) AS sz,
           count(DISTINCT r.entity_id) OVER (PARTITION BY c.cluster_id) AS people
    FROM gw_clusters c
    JOIN gw_records r USING (record_id)
    WHERE c.threshold = gw_step()
),
top_cl AS (
    SELECT DISTINCT cluster_id, sz, people
    FROM c
    ORDER BY people DESC, sz DESC, cluster_id
    LIMIT 10
)
SELECT 'Top 10 clusters at ' || gw_step() || '% — flagged rows mix multiple people (chaining)' ::TITLE,
       'Cluster ' || c.cluster_id AS "Cluster" ::TABLE,
       r.record_id AS "Record",
       gw_sysname(r.source) AS "System",
       r.name AS "Name",
       r.street AS "Street",
       r.postcode || ' ' || r.city AS "City",
       coalesce(r.phone_e164, r.phone, '—') AS "Phone",
       coalesce(r.email, '—') AS "Email",
       c.people AS "People" ::PLAIN
FROM c
JOIN top_cl t USING (cluster_id)
JOIN gw_records r USING (record_id)
ORDER BY t.people DESC, t.sz DESC, c.cluster_id, r.record_id;

-- ── Tab 4: Bilingual C-Parts Catalogue Harmonization ─────────────────────────
SELECT 'C-Parts Catalogue'::TAB;

SELECT 12::COL;
SELECT '**Granite 278M + `numbers := true`:** `TABULAR MAP ... TO CATALOGUE` achieves 100% accuracy across all 41 in-scope EN/DE requests (handling `2,50 kW` commas, `M 8 x 25` spacing, `hex blot` typos, and DIN 933 ↔ ISO 4017 synonyms), while low top-2 margin cleanly flags missing bolt-length/motor-power traps and out-of-catalogue specialty parts for engineering review.'::MARKDOWN;

SELECT 12::COL;
SELECT 310::HEIGHT;
SELECT round(match_score, 2) ::XAXIS,
       round(margin, 3) ::SCATTER,
       CASE
           WHEN match_score < 0.72 THEN 'New / Out of Catalogue'
           WHEN margin < gw_margin() THEN 'Ambiguous Spec Review'
           ELSE 'Auto-Mapped'
       END ::CATEGORY,
       request_id ::LABEL,
       gw_margin() ::REFLINE,
       'New / Out of Catalogue:bad; Ambiguous Spec Review:warn; Auto-Mapped:good' ::COLORS,
       'C-parts score vs. top-2 margin — dashed line = review margin cutoff' ::TITLE
FROM gw_catalogue_map;

SELECT 12::COL;
SELECT 'Disposition = NEW_CATALOGUE_PART, Disposition = SPEC_AMBIGUOUS_REVIEW'::FLAG;
SELECT 'none'::TOTALS;
SELECT 'Bilingual EN/DE C-Parts Mapping Queue (lowest margin first)' ::TITLE,
       request_id AS "Req" ::TABLE,
       language AS "Lang",
       CASE
           WHEN match_score < 0.72 THEN 'NEW_CATALOGUE_PART'
           WHEN margin < gw_margin() THEN 'SPEC_AMBIGUOUS_REVIEW'
           ELSE 'AUTO_MAPPED'
       END AS "Disposition" ::BADGE,
       raw_description AS "Raw Workshop Request",
       matched_part_id AS "Top Match",
       matched_canonical_en AS "Canonical Part",
       round(match_score, 3) AS "Score" ::PLAIN,
       round(margin, 3) AS "Margin" ::PLAIN,
       trap_type AS "Trap / Case"
FROM gw_catalogue_map
ORDER BY margin ASC, match_score ASC;
