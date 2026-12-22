-- ============================================================================
-- Example 04: Offline Pattern-Only PII Governance, Auditing & Pseudonymization
-- ============================================================================
-- Domain:         AlsterFinanz — DACH customer onboarding & billing compliance
-- Persona:        Privacy / Compliance Engineer validating sensitive IDs,
--                 scanning tables offline, and building joinable pseudonyms
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Offline Status: 100% offline — zero network, zero NER model downloads
-- Run Command:    scripts/duckdb-dev.sh < examples/04_pii_audit_and_masking.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET anofox_tab_phonenumber_default_region = 'DE';
SET current_dialect = 'tabular';

-- ============================================================================
-- 0. Sample Tables (regular tables so TABULAR SCAN PII / AUDIT PII work)
-- ============================================================================
CREATE TABLE onboarding_customers (
    customer_id INTEGER,
    email VARCHAR,
    phone VARCHAR,
    iban VARCHAR,
    de_tax_id VARCHAR,
    credit_card VARCHAR,
    ticket_note VARCHAR
);
INSERT INTO onboarding_customers VALUES
    (1001, 'anna.weber@alster.example.de', '+49 30 1234567',
     'DE89 3704 0044 0532 0130 00', '65929970489', '4111 1111 1111 1111',
     'VN geb. 12.03.1985, SV-Nr. 65 170839 J 003, Rückruf +49 30 1234567'),
    (1002, 'markus.klein@alster.example.de', '040 9876543',
     'DE89370400440532013001', '86095742719', '4111 1111 1111 1112',
     'KVNR A123456780, Ausweis-Nr. T220001293, keine Rückfragen'),
    (1003, 'claire.martin@alster.example.fr', '+44 20 7946 0958',
     'GB82 WEST 1234 5698 7654 32', '12345678900', '3782 822463 10005',
     'Wire payout to GB82 WEST 1234 5698 7654 32; portal https://pay.alster.de/case/88');

-- Separate billing ledger holding differently formatted copies of the same customer keys
CREATE TABLE billing_payouts (
    payout_id VARCHAR,
    contact_email VARCHAR,
    contact_phone VARCHAR,
    payout_iban VARCHAR,
    amount_eur DECIMAL(10, 2)
);
INSERT INTO billing_payouts VALUES
    ('PAY-901', 'ANNA.WEBER@ALSTER.EXAMPLE.DE', '030 1234567',      'DE89370400440532013000', 1420.50),
    ('PAY-902', 'Claire.Martin@Alster.Example.FR', '+442079460958', 'GB82WEST12345698765432',  875.00);

-- ============================================================================
-- 1. Checksum-Verified Identifier Validation (TABULAR VALIDATE)
-- ============================================================================
SELECT
    customer_id,
    TABULAR VALIDATE IBAN iban               AS iban_valid,
    TABULAR VALIDATE DE_TAX_ID de_tax_id     AS de_tax_id_valid,
    TABULAR VALIDATE CREDIT_CARD credit_card AS card_luhn_valid
FROM onboarding_customers
ORDER BY customer_id;

-- Additional offline identifier validators (SSN, UK NINO, Bitcoin/Ethereum)
SELECT
    TABULAR VALIDATE SSN '123-45-6789'                              AS ssn_ok,
    TABULAR VALIDATE SSN '000-12-3456'                              AS ssn_area_000_rejected,
    TABULAR VALIDATE NINO 'AB123456C'                               AS uk_nino_ok,
    TABULAR VALIDATE CRYPTO '1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa'    AS btc_checksum_ok;

-- ============================================================================
-- 2. Offline Pattern-Only Table Scan & Row-Level Audit (SCAN PII / AUDIT PII)
-- ============================================================================
-- Restrict session types to deterministic pattern recognizers so table scans
-- never invoke NER and checked_types explicitly documents exact audit scope.
-- NOTE: GDPR Art. 9 special categories (health diagnoses, religion, union membership)
-- are NOT detected by pattern recognizers and require policy/domain review.
SET anofox_pii_enabled_types = 'EMAIL,PHONE,IBAN,CREDIT_CARD,DE_TAX_ID,DATE_OF_BIRTH,DE_SVNR,DE_KVNR,DE_ID_CARD,URL';

SELECT column_name, pii_type, match_count, values_scanned, status, ner_model
FROM (TABULAR SCAN PII ON onboarding_customers)
ORDER BY column_name, pii_type;

-- Row-level audit selecting ONLY masked_value (omit raw original_value / matched_text on export)
SELECT customer_id, column_name, pii_type, masked_value, start_pos, end_pos, confidence
FROM (TABULAR AUDIT PII ON onboarding_customers (email, iban, ticket_note) BY customer_id)
ORDER BY customer_id, column_name, start_pos;

-- Reset enabled types to prove scoped TABULAR MASK never depends on global settings
RESET anofox_pii_enabled_types;

-- ============================================================================
-- 3. Comparing All Four Masking Strategies (redact, partial, asterisk, hash)
-- ============================================================================
-- Inline scoped TABULAR MASK targets explicit pattern types without loading NER.
SELECT
    customer_id,
    TABULAR MASK ticket_note (PHONE, IBAN, DATE_OF_BIRTH, DE_SVNR, DE_KVNR, DE_ID_CARD, URL) USING redact   AS strategy_redact,
    TABULAR MASK ticket_note (PHONE, IBAN, DATE_OF_BIRTH, DE_SVNR, DE_KVNR, DE_ID_CARD, URL) USING partial  AS strategy_partial,
    TABULAR MASK ticket_note (PHONE, IBAN, DATE_OF_BIRTH, DE_SVNR, DE_KVNR, DE_ID_CARD, URL) USING asterisk AS strategy_asterisk,
    TABULAR MASK ticket_note (PHONE, IBAN, DATE_OF_BIRTH, DE_SVNR, DE_KVNR, DE_ID_CARD, URL) USING hash     AS strategy_hash
FROM onboarding_customers
WHERE customer_id IN (1001, 1002)
ORDER BY customer_id;

-- Whole-table column masking via TABULAR MASK ON <table>
SELECT customer_id, email, iban, credit_card, ticket_note
FROM (
    TABULAR MASK ON onboarding_customers (
        email       AS EMAIL       USING partial,
        iban        AS IBAN        USING partial,
        credit_card AS CREDIT_CARD USING partial,
        ticket_note (PHONE, IBAN, DATE_OF_BIRTH, DE_SVNR, DE_KVNR, DE_ID_CARD, URL) USING redact
    )
)
ORDER BY customer_id;

-- ============================================================================
-- 4. Joinable Pseudonymization Across Systems (Normalized SHA-256 Hash)
-- ============================================================================
-- Hash masking normalizes case (EMAIL), E.164 (PHONE using default_region='DE'),
-- and whitespace/punctuation (IBAN) before taking the first 16 SHA-256 hex chars.
-- Downstream analytics can join CRM and Billing without ever seeing raw PII!
WITH crm_pseudo AS (
    TABULAR MASK ON onboarding_customers (
        email AS EMAIL USING hash,
        phone AS PHONE USING hash,
        iban  AS IBAN  USING hash
    )
),
billing_pseudo AS (
    TABULAR MASK ON billing_payouts (
        contact_email AS EMAIL USING hash,
        contact_phone AS PHONE USING hash,
        payout_iban   AS IBAN  USING hash
    )
)
SELECT
    c.customer_id,
    b.payout_id,
    c.email                 AS email_token,
    c.phone = b.contact_phone AS phone_token_matched,
    c.iban  = b.payout_iban   AS iban_token_matched,
    b.amount_eur
FROM crm_pseudo c
JOIN billing_pseudo b
  ON c.email = b.contact_email
 AND c.iban  = b.payout_iban
ORDER BY c.customer_id;

-- ============================================================================
-- 5. Audit Lowered Masking SQL Without Executing
-- ============================================================================
TABULAR MASK SQL ON onboarding_customers (
    email AS EMAIL USING hash,
    ticket_note (PHONE, IBAN, DATE_OF_BIRTH) USING redact
);
