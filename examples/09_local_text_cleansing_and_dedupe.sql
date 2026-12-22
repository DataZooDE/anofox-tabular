-- ============================================================================
-- Example 09: Local EN/DE Text Cleansing, Catalogue Mapping, Dedupe & Extract
-- ============================================================================
-- Domain:         Maschinenbau Weber GmbH — bilingual EN/DE ERP material &
--                 vendor master cleansing on local CPU (zero external APIs)
-- Persona:        MDM / Procurement Data Engineer unifying free-text German &
--                 English material specs, imputing categories, deduplicating
--                 vendors/materials, and extracting structured PO attributes
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Model Status:   Local CPU ggml models:
--                   - granite-embedding-278m-multilingual (1,068 MiB, cached)
--                   - gliner2-multi-v1 (368 MiB q8_0, cached or provisioned via
--                     SELECT * FROM text_download_model('gliner2-multi-v1'))
--                 All inference runs 100% locally in-process on CPU.
-- Run Command:    scripts/duckdb-dev.sh < examples/09_local_text_cleansing_and_dedupe.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET current_dialect = 'tabular';

-- ============================================================================
-- 0. Inspect Local Model Readiness (SHOW TABULAR MODELS)
-- ============================================================================
SELECT model, task, status, round(size_mb, 1) AS size_mb, backend, active
FROM (SHOW TABULAR MODELS)
ORDER BY task, model;

-- ============================================================================
-- 1. kNN Category Imputation (text_embed + array_cosine_similarity)
-- ============================================================================
-- L2-normalized FLOAT[768] Granite embeddings impute missing material categories
-- across EN/DE descriptions directly in SQL. Blank strings are filtered via
-- nullif(trim(description), '') before ranking.
CREATE TABLE labeled_materials (
    mat_id INTEGER,
    description VARCHAR,
    category VARCHAR
);
INSERT INTO labeled_materials VALUES
    (1, 'Three-phase induction motor 2.5 kW 400 V',      'electric_motor'),
    (2, 'Drehstrommotor 4 kW 400 V B3',                  'electric_motor'),
    (3, 'Stainless steel hex bolt M10x40 DIN 933 A4',    'fastener'),
    (4, 'Sechskantschraube M8 Edelstahl A2',             'fastener'),
    (5, 'Centrifugal pump DN50 PN16 EPDM',               'pump'),
    (6, 'Kreiselpumpe DN65 PN16 Edelstahl 1.4404',       'pump'),
    (7, 'Rotary shaft seal FKM 120x135x7 mm',            'seal'),
    (8, 'Wellendichtring Viton 80x100x10 mm',            'seal');

CREATE TABLE unlabeled_requests (
    req_id INTEGER,
    description VARCHAR
);
INSERT INTO unlabeled_requests VALUES
    (101, 'Elektromotor 3,0 kW 400 V 4-polig'),
    (102, 'Edelstahlschraube M12x50 A4'),
    (103, 'Viton shaft seal 60x80x8 mm'),
    (104, '   ');  -- blank request safely skipped

WITH known AS (
    SELECT mat_id, category, text_embed(description, kind := 'passage') AS emb
    FROM labeled_materials
),
queries AS (
    SELECT req_id, description, text_embed(nullif(trim(description), ''), kind := 'query') AS emb
    FROM unlabeled_requests
    WHERE nullif(trim(description), '') IS NOT NULL
),
ranked AS (
    SELECT
        q.req_id,
        q.description,
        k.category,
        array_cosine_similarity(q.emb, k.emb) AS sim,
        row_number() OVER (
            PARTITION BY q.req_id
            ORDER BY array_cosine_similarity(q.emb, k.emb) DESC, k.mat_id
        ) AS rk
    FROM queries q
    CROSS JOIN known k
)
SELECT
    req_id,
    description,
    category AS predicted_category,
    count(*) AS top3_votes,
    round(max(sim), 4) AS best_cosine
FROM ranked
WHERE rk <= 3
GROUP BY req_id, description, category
QUALIFY row_number() OVER (PARTITION BY req_id ORDER BY count(*) DESC, max(sim) DESC, category) = 1
ORDER BY req_id;

-- ============================================================================
-- 2. Bilingual EN/DE Catalogue Mapping (TABULAR MAP ... TO CATALOGUE)
-- ============================================================================
-- Best practice: supply ONE row per canonical key joining EN and DE with ' | '.
-- With numbers := true, Granite cosine combines with 0.75 * Tversky over technical
-- specs (kW/W, V, DN, PN, ordered mm dimensions, poles, standards).
CREATE TABLE erp_canonical_materials (
    material_id VARCHAR,
    canonical_en VARCHAR,
    canonical_de VARCHAR
);
INSERT INTO erp_canonical_materials VALUES
    ('MAT-100', 'Induction motor 2.5 kW 400 V 4 poles B3',       'Drehstrommotor 2,5 kW 400 V 4-polig B3'),
    ('MAT-101', 'Induction motor 5.5 kW 400 V 4 poles B3',       'Drehstrommotor 5,5 kW 400 V 4-polig B3'),
    ('MAT-200', 'Centrifugal pump DN50 PN16 1.4404 EPDM',        'Kreiselpumpe DN50 PN16 1.4404 EPDM'),
    ('MAT-201', 'Centrifugal pump DN80 PN16 1.4404 EPDM',        'Kreiselpumpe DN80 PN16 1.4404 EPDM'),
    ('MAT-300', 'Rotary shaft seal FKM 120x135x7 mm DIN 3760',   'Wellendichtring FKM 120x135x7 mm DIN 3760');

CREATE VIEW erp_bilingual_catalogue AS
SELECT
    material_id,
    concat_ws(' | ', nullif(canonical_en, ''), nullif(canonical_de, '')) AS description
FROM erp_canonical_materials;

CREATE TABLE procurement_requests (
    req_id INTEGER,
    description VARCHAR
);
INSERT INTO procurement_requests VALUES
    (1, 'Drehstrommotor 2500 W 400 V 4-polig B3'),          -- 2500 W normalizes to 2.5 kW -> MAT-100
    (2, 'Induction motor 5,50 kW 400V 4 poles'),            -- 5,50 kW -> MAT-101
    (3, 'Kreiselpumpe DN 50 PN 16 Edelstahl EPDM'),         -- DN50 -> MAT-200
    (4, 'Shaft seal Viton 120x135x7mm DIN 3760');           -- 120x135x7 mm tuple -> MAT-300

-- Rank requests against catalogue and inspect runner-up margin (lowest margin = review first)
SELECT
    req_id,
    description,
    match_id,
    round(match_score, 4)                           AS best_score,
    match_runner_up_id                              AS runner_up,
    round(match_score - match_runner_up_score, 4)   AS margin,
    match_score_method
FROM (
    TABULAR MAP description FROM procurement_requests
    TO CATALOGUE erp_bilingual_catalogue (material_id, description)
    WITH (numbers := true)
)
ORDER BY margin ASC, req_id;

-- ============================================================================
-- 3. Fuzzy EN/DE Vendor & Material Deduplication with Strict Conflict Guard
-- ============================================================================
-- 3a. Vendor deduplication: merges umlaut & legal-form variants while distinct
--     VAT IDs veto two separate companies at the same industrial park address!
CREATE TABLE erp_vendors (
    vendor_id INTEGER,
    name VARCHAR,
    street VARCHAR,
    city VARCHAR,
    country VARCHAR,
    vat_id VARCHAR,
    email VARCHAR
);
INSERT INTO erp_vendors VALUES
    (1, 'Nordwerk Anlagenbau GmbH',               'Industriestraße 14', 'Nürnberg',  'DE', 'DE111111125',    'info@nordwerk.example.de'),
    (2, 'NORDWERK ANLAGENBAU GMBH',               'Industriestr. 14',   'Nuernberg', 'DE', 'de 111-111-125', 'info@NORDWERK.EXAMPLE.DE'),
    (3, 'Keller Hydraulik GmbH',                  'Industriestraße 14', 'Nürnberg',  'DE', 'DE811128135',    'sales@keller.example.de'),
    (4, 'Atlas Precision Bearings Inc.',          '420 Harbour Way',    'Richmond',  'US', NULL,             'orders@atlas.example.com'),
    (5, 'Atlas Precision Bearings, Incorporated', '420 Harbour Way',    'Richmond',  'US', NULL,             'orders@atlas.example.com');

SELECT
    v.vendor_id,
    v.name,
    v.country,
    c.cluster_id,
    c.cluster_size,
    round(c.best_score, 4) AS best_score,
    c.vetoed_count
FROM erp_vendors v
JOIN (
    TABULAR DEDUPE ON erp_vendors BY vendor_id (
        name   AS company_name,
        street AS free_text,
        city   AS free_text,
        vat_id AS vat,
        email  AS email
    )
    BLOCK BY (country)
    WITH (threshold := 0.93)
) c ON v.vendor_id = c.id
ORDER BY v.vendor_id;

-- 3b. Material deduplication with strict series identifier conflict guard:
--     Rows 1 & 2 share series QUERNA and synonym EPDM <-> Ethylen-Propylen-Dien-Kautschuk -> MERGE.
--     Row 3 has identical specs but series ZEFYRA -> hard strict_conflict VETO!
CREATE TABLE erp_materials_raw (
    id INTEGER,
    description VARCHAR,
    series_code VARCHAR,
    language VARCHAR
);
INSERT INTO erp_materials_raw VALUES
    (1, 'Kreiselpumpe DN50 PN16 200 mm 1.4404 Ethylen-Propylen-Dien-Kautschuk', 'QUERNA', 'DE'),
    (2, 'KREISELPUMPE DN50 PN16 200mm 1.4404 EPDM',                             'QUERNA', 'DE'),
    (3, 'Kreiselpumpe DN50 PN16 200 mm 1.4404 EPDM',                            'ZEFYRA', 'DE');

SELECT m.id, m.series_code, c.cluster_id, c.cluster_size, round(c.best_score, 4) AS best_score, c.vetoed_count
FROM erp_materials_raw m
JOIN (
    TABULAR DEDUPE ON erp_materials_raw BY id (
        description AS material_text,
        series_code AS identifier
    )
    BLOCK BY (language)
    WITH (threshold := 0.93)
) c ON m.id = c.id
ORDER BY m.id;

-- Pairwise audit showing exact veto_reason = 'strict_conflict' for series ZEFYRA
SELECT a, b, round(record_score, 4) AS score, veto_reason, is_edge
FROM (
    TABULAR DEDUPE ON erp_materials_raw BY id (
        description AS material_text,
        series_code AS identifier
    )
    BLOCK BY (language)
    WITH (threshold := 0.93, output := 'pairs')
)
ORDER BY a, b;

-- ============================================================================
-- 4. Zero-Shot EN/DE Span Extraction (TABULAR EXTRACT — gliner2-multi-v1)
-- ============================================================================
CREATE TABLE po_notes (
    po_id INTEGER,
    note VARCHAR
);
INSERT INTO po_notes VALUES
    (1, 'Please ship 5 pcs. shaft seal FKM 120x135x7 mm to warehouse B.'),
    (2, 'Bestellung: 12 Stk. Edelstahlschrauben M10, Material A4, dringend.'),
    (3, 'Urgent replacement: 2 ea. centrifugal pump DN50 PN16 stainless steel.');

-- 4a. Offline SQL inspection (runs without loading GLiNER2 weights)
TABULAR EXTRACT SQL (quantity, unit, product, material)
FROM po_notes.note
WITH (threshold := 0.5);

-- 4b. Live extraction — default AS COLUMNS (one top-confidence column per label)
SELECT po_id, quantity, unit, product, material
FROM (
    TABULAR EXTRACT (quantity, unit, product, material)
    FROM po_notes.note
    WITH (threshold := 0.5)
)
ORDER BY po_id;

-- 4c. Live extraction — AS SPANS (unnested UTF-8 byte offsets and confidence)
SELECT po_id, type, text, start_pos, end_pos, round(confidence, 3) AS confidence
FROM (
    TABULAR EXTRACT (quantity, unit, product, material)
    FROM po_notes.note
    AS SPANS
    WITH (threshold := 0.5)
)
ORDER BY po_id, start_pos;
