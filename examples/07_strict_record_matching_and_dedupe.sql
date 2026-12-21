-- ============================================================================
-- Example 07: Strict Offline Record Matching & Deduplication (Zero Models)
-- ============================================================================
-- Domain:         Gruenwerk CRM — B2B/B2C customer account deduplication
-- Persona:        MDM / Data Steward linking duplicate CRM records using strict
--                 identifiers while preventing household & subsidiary false merges
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Offline Status: 100% offline — strict kinds never load or download ML models
-- Run Command:    scripts/duckdb-dev.sh < examples/07_strict_record_matching_and_dedupe.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET current_dialect = 'tabular';

-- ============================================================================
-- 1. Scalar Typed Comparison (TABULAR MATCH SCORE)
-- ============================================================================
-- Strict kinds normalize format differences and return deterministic 1.0 or 0.0
SELECT
    label,
    (res).kind     AS kind,
    (res).status   AS status,
    (res).score    AS score,
    (res).evidence AS evidence
FROM (
    SELECT 'Email domain case'   AS label, TABULAR MATCH SCORE 'anna@gruenwerk.de' AGAINST 'anna@GRUENWERK.DE' AS email AS res
    UNION ALL
    SELECT 'Email different'     AS label, TABULAR MATCH SCORE 'anna@gruenwerk.de' AGAINST 'peter@gruenwerk.de' AS email AS res
    UNION ALL
    SELECT 'Phone DE equiv'      AS label, TABULAR MATCH SCORE '089 1234567' AGAINST '+49 89 1234567' AS phone WITH (region := 'DE') AS res
    UNION ALL
    SELECT 'VAT normalized eq'   AS label, TABULAR MATCH SCORE 'DE111111125' AGAINST 'de 111-111-125' AS vat AS res
    UNION ALL
    SELECT 'VAT conflict'        AS label, TABULAR MATCH SCORE 'DE111111125' AGAINST 'DE811128135' AS vat AS res
    UNION ALL
    SELECT 'IBAN spacing equiv'  AS label, TABULAR MATCH SCORE 'DE89 3704 0044 0532 0130 00' AGAINST 'DE89370400440532013000' AS iban AS res
    UNION ALL
    SELECT 'Identifier mismatch' AS label, TABULAR MATCH SCORE 'GW-1001' AGAINST 'GW-1002' AS identifier AS res
);

-- ============================================================================
-- 2. Paired Candidate Scoring & Conflict Protection (TABULAR MATCH / TYPES)
-- ============================================================================
CREATE TABLE crm_candidate_pairs (
    pair_id INTEGER,
    scenario VARCHAR,
    email_a VARCHAR, email_b VARCHAR,
    phone_a VARCHAR, phone_b VARCHAR,
    vat_a   VARCHAR, vat_b   VARCHAR,
    iban_a  VARCHAR, iban_b  VARCHAR,
    ref_a   VARCHAR, ref_b   VARCHAR
);
INSERT INTO crm_candidate_pairs VALUES
    -- True duplicate: formatting/case differs across all 5 strict fields
    (1, 'True B2B duplicate (messy formatting)',
     'billing@gruenwerk.de', 'billing@GRUENWERK.DE',
     '089 5550100',          '+49 89 5550100',
     'DE111111125',          'de 111-111-125',
     'DE89 3704 0044 0532 0130 00', 'DE89370400440532013000',
     'CUST-4401',            'CUST-4401'),
    -- Household false-merge trap: shared landline & shared bank IBAN, DIFFERENT personal emails!
    (2, 'Household trap (shared phone/IBAN, distinct email)',
     'anna.mueller@home.de', 'thomas.mueller@home.de',
     '+49 89 5550200',       '089 5550200',
     NULL,                   NULL,
     'DE89370400440532013000', 'DE89 3704 0044 0532 0130 00',
     'HH-900',               'HH-900'),
    -- Subsidiary false-merge trap: shared reception phone, DIFFERENT legal VAT IDs!
    (3, 'Subsidiary trap (shared phone, distinct VAT)',
     'ap@gruenwerk-nord.de', 'ap@gruenwerk-nord.de',
     '+49 40 5550300',       '+49 40 5550300',
     'DE111111125',          'DE811128135',
     NULL,                   NULL,
     'GRP-20',               'GRP-20');

-- Preview automatic + explicit column type inference before scoring
SELECT column_name, right_column, kind, type_method, round(type_confidence, 2) AS confidence
FROM (
    TABULAR MATCH TYPES ON crm_candidate_pairs (
        email_a = email_b AS email,
        phone_a = phone_b AS phone,
        vat_a   = vat_b   AS vat,
        iban_a  = iban_b  AS iban,
        ref_a   = ref_b   AS identifier
    )
    WITH (region := 'DE')
)
ORDER BY column_name;

-- Score candidate pairs: notice strict_conflicts > 0 protects Pairs 2 and 3!
SELECT
    p.pair_id,
    p.scenario,
    round(m.record_score, 3)    AS record_score,
    m.record_status,
    m.record_compared_columns   AS compared,
    m.record_strict_conflicts   AS strict_conflicts
FROM (
    TABULAR MATCH ON crm_candidate_pairs BY pair_id (
        email_a = email_b AS email,
        phone_a = phone_b AS phone,
        vat_a   = vat_b   AS vat,
        iban_a  = iban_b  AS iban,
        ref_a   = ref_b   AS identifier
    )
    WITH (region := 'DE')
) m
JOIN crm_candidate_pairs p ON m.record_pair_id = p.pair_id
ORDER BY p.pair_id;

-- ============================================================================
-- 3. Single-Table Blocked Deduplication (TABULAR DEDUPE ... BLOCK BY)
-- ============================================================================
-- Strict-only columns run 100% offline with zero embedding model downloads.
CREATE TABLE gruenwerk_accounts (
    account_id INTEGER,
    display_name VARCHAR,
    email VARCHAR,
    phone VARCHAR,
    vat_id VARCHAR,
    iban VARCHAR,
    external_ref VARCHAR,
    country VARCHAR
);
INSERT INTO gruenwerk_accounts VALUES
    -- Cluster 101: accounts 101 & 102 are true duplicates (different formatting)
    (101, 'Gruenwerk Maschinenbau GmbH', 'einkauf@gruenwerk.de', '089 5550100',      'DE111111125',    'DE89370400440532013000', 'GW-100', 'DE'),
    (102, 'GRUENWERK MASCHINENBAU',      'einkauf@GRUENWERK.DE', '+49 89 5550100',   'de 111-111-125', 'DE89 3704 0044 0532 0130 00', 'GW-100', 'DE'),
    -- Account 103: same phone & external_ref as 101, but DIFFERENT VAT -> VETOED!
    (103, 'Gruenwerk Service GmbH',      'einkauf@gruenwerk.de', '+49 89 5550100',   'DE811128135',    'DE89370400440532013000', 'GW-100', 'DE'),
    -- Household pair 201 & 202: shared phone & IBAN, DIFFERENT personal emails -> VETOED!
    (201, 'Anna Mueller',                'anna.mueller@home.de', '+49 89 5550200',   NULL,             'DE89370400440532013000', 'HH-200', 'DE'),
    (202, 'Thomas Mueller',              'thomas.mueller@home.de', '089 5550200',    NULL,             'DE89370400440532013000', 'HH-200', 'DE'),
    -- Separate country block (AT): accounts 301 & 302 merge cleanly inside AT block
    (301, 'AlpenTech GmbH',              'office@alpentech.at',  '+43 1 5321234',    'ATU13585627',    NULL, 'AT-300', 'AT'),
    (302, 'AlpenTech Austria GmbH',      'office@ALPENTECH.AT',  '01 5321234',       'at u13585627',   NULL, 'AT-300', 'AT');

-- 3a. Cluster assignments with candidate & veto counts
SELECT
    a.account_id,
    a.country,
    a.display_name,
    c.cluster_id,
    c.cluster_size,
    c.best_match_id,
    round(c.best_score, 3) AS best_score,
    c.candidate_count,
    c.vetoed_count
FROM gruenwerk_accounts a
JOIN (
    TABULAR DEDUPE ON gruenwerk_accounts BY account_id (
        email        AS email,
        phone        AS phone,
        vat_id       AS vat,
        iban         AS iban,
        external_ref AS identifier
    )
    BLOCK BY (country)
    WITH (region := 'DE', threshold := 0.93)
) c ON a.account_id = c.id
ORDER BY a.account_id;

-- 3b. Audit pair-level edge decisions and strict_conflict vetoes (output := 'pairs')
SELECT
    a,
    b,
    round(record_score, 3)  AS score,
    record_strict_conflicts AS strict_conflicts,
    veto_reason,
    candidate_sources,
    is_edge
FROM (
    TABULAR DEDUPE ON gruenwerk_accounts BY account_id (
        email        AS email,
        phone        AS phone,
        vat_id       AS vat,
        iban         AS iban,
        external_ref AS identifier
    )
    BLOCK BY (country)
    WITH (region := 'DE', threshold := 0.93, output := 'pairs')
)
ORDER BY a, b;

-- 3c. Golden-record survivorship (one canonical master account per cluster_id)
WITH clusters AS (
    TABULAR DEDUPE ON gruenwerk_accounts BY account_id (
        email        AS email,
        phone        AS phone,
        vat_id       AS vat,
        iban         AS iban,
        external_ref AS identifier
    )
    BLOCK BY (country)
    WITH (region := 'DE', threshold := 0.93)
)
SELECT
    c.cluster_id AS golden_account_id,
    c.cluster_size AS merged_records,
    arg_min(a.country, a.account_id) AS country,
    arg_min(a.display_name, a.account_id) AS canonical_name,
    arg_min(lower(a.email), a.account_id) AS canonical_email,
    arg_min(vat_format(a.vat_id, 'iso'), a.account_id) AS canonical_vat
FROM clusters c
JOIN gruenwerk_accounts a ON a.account_id = c.id
GROUP BY c.cluster_id, c.cluster_size
ORDER BY golden_account_id;
