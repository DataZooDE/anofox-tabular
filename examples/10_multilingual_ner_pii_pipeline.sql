-- ============================================================================
-- Example 10: Multilingual EN/DE NER PII Pipeline (Local CPU ggml bert-multi)
-- ============================================================================
-- Domain:         EuroCare Support Operations — multilingual customer support
--                 ticket redaction prior to analytics / BI warehouse export
-- Persona:        Privacy Engineer demonstrating why pattern-only masking leaks
--                 person names, organizations, and locations, and verifying
--                 residual PII reduction using local CPU ggml bert-multi NER
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Model Status:   Local CPU ggml NER model: bert-multi (161 MiB, cached)
--                 All inference runs 100% locally in-process on CPU.
-- Run Command:    scripts/duckdb-dev.sh < examples/10_multilingual_ner_pii_pipeline.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_ner_model = 'bert-multi';
SET current_dialect = 'tabular';

-- ============================================================================
-- 0. Inspect NER Model Status Before Inference
-- ============================================================================
SELECT model, task, status, round(size_mb, 1) AS size_mb, backend, active
FROM (SHOW TABULAR MODELS)
WHERE task = 'ner'
ORDER BY model;

SELECT onnx_available, model_status, backend, status_message
FROM anofox_ner_status();

-- ============================================================================
-- 1. Bilingual EN/DE Customer Support Notes (regular table for SCAN/AUDIT)
-- ============================================================================
CREATE TABLE support_notes (
    ticket_id INTEGER,
    lang VARCHAR,
    note VARCHAR
);
INSERT INTO support_notes VALUES
    (1, 'DE', 'Mit freundlichen Grüßen Jürgen Schäfer, Allianz Versicherungs-AG, München. Rückruf +49 89 5550100.'),
    (2, 'DE', 'Kundin Dr. Katrin Hoffmann (katrin.hoffmann@example.de) meldet Adressänderung nach Frankfurt am Main.'),
    (3, 'DE', 'Erstattung für Thomas Müller auf IBAN DE89 3704 0044 0532 0130 00 bei Deutsche Bank AG in Hamburg.'),
    (4, 'DE', 'VN Marcus Lindner, geb. 12.03.1985, SV-Nr. 65 170839 J 003, KVNR A123456780, wohnhaft in Stuttgart.'),
    (5, 'EN', 'Customer Sarah Jenkins at Barclays Bank in Manchester requested refund to sarah.j@example.co.uk.'),
    (6, 'EN', 'Escalated by David Miller from Siemens Energy in London; callback +44 20 7946 0958.'),
    (7, 'EN', 'Robert Chen confirmed card 4111 1111 1111 1111 dispute from Zurich office.');

-- ============================================================================
-- 2. Side-by-Side Comparison: Pattern-Only Masking vs Full Local bert-multi NER
-- ============================================================================
-- Pattern-only scoped masking strips emails, phones, IBANs, cards, DOBs, SVNR, KVNR,
-- but leaves person names, company names, and cities exposed in free text.
-- Unscoped TABULAR MASK invokes local CPU ggml bert-multi NER to mask NAME,
-- ORGANIZATION, and LOCATION in addition to all pattern types.
CREATE TABLE support_notes_compared AS
SELECT
    ticket_id,
    lang,
    note AS original_note,
    TABULAR MASK note (EMAIL, PHONE, IBAN, CREDIT_CARD, DATE_OF_BIRTH, DE_SVNR, DE_KVNR) USING redact   AS pattern_only_redact,
    TABULAR MASK note (EMAIL, PHONE, IBAN, CREDIT_CARD, DATE_OF_BIRTH, DE_SVNR, DE_KVNR) USING asterisk AS pattern_only_asterisk,
    TABULAR MASK note USING redact   AS full_ner_redact,
    TABULAR MASK note USING partial  AS full_ner_partial,
    TABULAR MASK note USING asterisk AS full_ner_asterisk
FROM support_notes;

SELECT ticket_id, lang, pattern_only_redact, full_ner_redact
FROM support_notes_compared
ORDER BY ticket_id;

-- Partial masking preserves utility hints (initials/domain TLD/year) while masking entities
SELECT ticket_id, full_ner_partial
FROM support_notes_compared
WHERE ticket_id IN (1, 3, 4, 5)
ORDER BY ticket_id;

-- ============================================================================
-- 3. Quantify Residual PII Exposure via pii_detect() (Raw vs Pattern vs NER)
-- ============================================================================
-- Run full detection (patterns + bert-multi NER) across all three stages.
-- Using the asterisk-masked outputs avoids second-pass NER re-tagging uppercase
-- redaction labels like [NAME] or [DE_SVNR], giving exact residual PII counts!
WITH staged AS (
    SELECT '1_raw'          AS stage, ticket_id, original_note         AS txt FROM support_notes_compared
    UNION ALL
    SELECT '2_pattern_only' AS stage, ticket_id, pattern_only_asterisk AS txt FROM support_notes_compared
    UNION ALL
    SELECT '3_full_ner'     AS stage, ticket_id, full_ner_asterisk     AS txt FROM support_notes_compared
),
per_row AS (
    SELECT stage, ticket_id, pii_detect(txt) AS hits
    FROM staged
)
SELECT
    stage,
    count(*)                              AS tickets_checked,
    sum(len(hits))                        AS total_detected_pii_spans,
    count(*) FILTER (WHERE len(hits) > 0) AS tickets_with_residual_pii
FROM per_row
GROUP BY stage
ORDER BY stage;

-- Breakdown of residual PII types still detected after pattern-only masking
WITH pattern_hits AS (
    SELECT ticket_id, unnest(pii_detect(pattern_only_asterisk)) AS hit
    FROM support_notes_compared
)
SELECT
    hit.type AS residual_pii_type,
    count(*) AS leaked_span_count,
    list(hit.text ORDER BY ticket_id, hit.start_pos) AS leaked_examples
FROM pattern_hits
GROUP BY hit.type
ORDER BY leaked_span_count DESC, hit.type;

-- ============================================================================
-- 4. Table-Wide Discovery & Row-Level Audit with Local bert-multi NER
-- ============================================================================
-- TABULAR SCAN PII records ner_model = 'bert-multi' and status = 'scanned'
SELECT column_name, pii_type, match_count, round(confidence, 3) AS avg_conf, status, ner_model
FROM (TABULAR SCAN PII ON support_notes (note))
ORDER BY match_count DESC, pii_type;

-- Row-level audit showing masked_value only (safe for governance reports)
SELECT ticket_id, pii_type, start_pos, end_pos, round(confidence, 3) AS confidence, masked_value
FROM (TABULAR AUDIT PII ON support_notes (note) BY ticket_id)
WHERE ticket_id IN (1, 5)
ORDER BY ticket_id, start_pos;

-- ============================================================================
-- 5. Governance Note: Cased NER & GDPR Art. 9 Residual Risk Awareness
-- ============================================================================
-- bert-multi is cased (relying on capitalization for names) and does NOT classify
-- GDPR Art. 9 special categories (health diagnoses, religion, union membership).
-- Always combine automated NER masking with column-level policy controls.
SELECT
    note,
    TABULAR MASK note USING redact AS auto_masked,
    pii_count(note)                AS detected_spans
FROM (VALUES
    ('Patient klaus fischer — Diagnose: Diabetes Typ 2, Gewerkschaftsmitglied')
) t(note);

-- Confirm bert-multi is loaded on local ggml CPU backend after inference
SELECT onnx_available, model_status, backend, max_batch_size, status_message
FROM anofox_ner_status();
