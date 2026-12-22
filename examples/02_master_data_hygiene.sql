-- ============================================================================
-- Example 02: Master Data Hygiene (Email, Phone, VAT, Exact Money)
-- ============================================================================
-- Domain:         EuroParts Distribution — B2B customer & supplier master data
-- Persona:        MDM Specialist standardizing contact records, EU/UK VAT IDs,
--                 and multi-currency invoice amounts completely offline
-- DuckDB Version: DuckDB 2.0+ (uses SET current_dialect = 'tabular')
-- Offline Status: 100% offline — zero network, zero model downloads, zero libpostal
-- Run Command:    scripts/duckdb-dev.sh < examples/02_master_data_hygiene.sql
-- ============================================================================

LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';
SET anofox_tab_text_auto_download = false;
SET current_dialect = 'tabular';

-- ============================================================================
-- 1. Email Validation (Offline Regex Stage + Structured Failure Reasons)
-- ============================================================================
CREATE TABLE supplier_emails (
    id INTEGER,
    email VARCHAR,
    note VARCHAR
);
INSERT INTO supplier_emails VALUES
    (1, 'billing@europarts.de',                     'standard address'),
    (2, '  Sales+EU@Nordwind.DE  ',                 'surrounding whitespace + plus-tag'),
    (3, 'info@xn--mller-kva.de',                    'punycode IDN (valid)'),
    (4, 'info@müller.de',                           'raw non-ASCII domain (invalid)'),
    (5, 'bad..dots@europarts.de',                   'consecutive dots'),
    (6, 'ops@-europarts.de',                        'leading hyphen in domain'),
    (7, '   ',                                      'blank whitespace'),
    (8, repeat('a', 65) || '@europarts.de',         'local part > 64 chars (RFC 5321)');

SELECT
    id,
    note,
    TABULAR VALIDATE EMAIL email VIA regex AS is_valid,
    (email_validate(email, 'regex')).stage  AS stage,
    (email_validate(email, 'regex')).reason AS reason
FROM supplier_emails
ORDER BY id;

-- Inspect active email validation defaults
SELECT key, value FROM email_config() ORDER BY key;

-- ============================================================================
-- 2. Phone Validation, Parsing & Formatting (245 Libphonenumber Regions)
-- ============================================================================
CREATE TABLE supplier_phones (
    id INTEGER,
    raw_phone VARCHAR,
    country_hint VARCHAR
);
INSERT INTO supplier_phones VALUES
    (1, 'Tel.: 030 12345678',                'DE'),  -- leading label + DE national
    (2, '+49 (0)89 23456789 Durchwahl 215',  'DE'),  -- trunk digit after +49 + extension
    (3, '020 7946 0958',                     'UK'),  -- UK alias accepted for GB
    (4, '(650) 253-0000 ext. 42',            'US'),  -- NANP national + extension
    (5, '01 23 45 67 89',                    'FR'),  -- France national
    (6, '+81 3 1234 5678',                   NULL),  -- Japan international
    (7, '044 55 1234 5678',                  'MX'),  -- Mexico legacy 044 prefix normalized
    (8, '+800 1234 5678',                    NULL),  -- non-geographic freephone (region 001)
    (9, '030 12',                            'DE'),  -- too short / invalid_pattern
    (10, '01 5321234',                       'XX');  -- unsupported region -> NULL (unjudged)

-- Parse structured components and produce all 4 standard formats
SELECT
    id,
    raw_phone,
    country_hint,
    (phonenumber_parse(raw_phone, country_hint)).valid        AS valid,
    (phonenumber_parse(raw_phone, country_hint)).region       AS resolved_region,
    (phonenumber_parse(raw_phone, country_hint)).type         AS line_type,
    (phonenumber_parse(raw_phone, country_hint)).extension    AS ext,
    (phonenumber_parse(raw_phone, country_hint)).reason       AS reason,
    phonenumber_format(raw_phone, country_hint, 'E164')       AS e164
FROM supplier_phones
ORDER BY id;

-- Inline PEG TABULAR VALIDATE / PARSE PHONE across all 4 output formats (DE batch)
SELECT
    id,
    raw_phone,
    TABULAR VALIDATE PHONE raw_phone REGION 'DE'                       AS valid_de,
    TABULAR PARSE PHONE raw_phone REGION 'DE' FORMAT E164              AS fmt_e164,
    TABULAR PARSE PHONE raw_phone REGION 'DE' FORMAT INTERNATIONAL     AS fmt_intl,
    TABULAR PARSE PHONE raw_phone REGION 'DE' FORMAT NATIONAL          AS fmt_nat,
    TABULAR PARSE PHONE raw_phone REGION 'DE' FORMAT RFC3966           AS fmt_rfc3966
FROM supplier_phones
WHERE country_hint = 'DE'
ORDER BY id;

-- Pairwise phone equivalence via phonenumber_match (blanks/placeholders never match!)
SELECT
    case_label,
    phone_a,
    phone_b,
    region_hint,
    phonenumber_match(phone_a, phone_b, region_hint) AS match_result
FROM (VALUES
    ('DE national vs +49',      '030 12345678',      '+49 30 12345678',  'DE'),
    ('DE vs US trunk mismatch', '030 12345678',      '+49 30 12345678',  'US'),
    ('Different numbers',       '+49 30 12345678',   '+44 20 7946 0958', NULL),
    ('Two blanks (no false hit)', '',                '',                 'DE'),
    ('Placeholder vs valid',    'n/a',               '+49 30 12345678',  'DE')
) t(case_label, phone_a, phone_b, region_hint);

-- ============================================================================
-- 3. 28-Country European VAT Validation, Normalization & Parsing (Offline Only)
-- ============================================================================
-- NOTE: VAT validation is strictly offline (never calls live EU VIES).
-- Passing `TABULAR VALIDATE VAT vat_id VIA vies` intentionally raises a
-- ParserException; use VIA checksum (default), VIA syntax, or VIA prefix.

CREATE TABLE supplier_vats (
    id INTEGER,
    raw_vat VARCHAR,
    note VARCHAR
);
INSERT INTO supplier_vats VALUES
    (1, 'DE111111125',               'Valid German VAT (checksum passes)'),
    (2, 'de 111-111-125',            'Messy spacing/case (valid after normalize)'),
    (3, 'DE123456789',               'Valid syntax, WRONG check digit'),
    (4, 'GR123456783',               'Greece ISO prefix GR -> VIES EL'),
    (5, 'ATU13585627',               'Valid Austrian VAT with U prefix'),
    (6, 'NL804836951B01',            'Valid Dutch VAT with B-suffix'),
    (7, 'XI123456782',               'Northern Ireland protocol VAT'),
    (8, 'UK123456789',               'Unsupported prefix UK (must use GB or XI)'),
    (9, 'DE12',                      'Known prefix + digits, but invalid syntax'),
    (10, 'ＤＥ８１１　１２８　１３５', 'Full-width East Asian input folded to ASCII');

SELECT
    id,
    raw_vat,
    TABULAR VALIDATE VAT raw_vat VIA prefix   AS prefix_ok,
    TABULAR VALIDATE VAT raw_vat VIA syntax   AS syntax_ok,
    TABULAR VALIDATE VAT raw_vat VIA checksum AS checksum_ok,
    (vat_validate(raw_vat)).reason            AS fail_reason,
    vat_normalize(raw_vat)                    AS normalized,
    vat_format(raw_vat, 'iso')                AS iso_canonical,
    (TABULAR PARSE VAT raw_vat).country       AS parsed_country,
    (TABULAR PARSE VAT raw_vat).digits        AS parsed_digits,
    vat_is_eu_member((TABULAR PARSE VAT raw_vat).country) AS is_eu_member,
    vat_country_name((TABULAR PARSE VAT raw_vat).country) AS country_name
FROM supplier_vats
ORDER BY id;

-- ============================================================================
-- 4. Exact Currency-Aware Money (DECIMAL(18,3), Zero Floating-Point Drift)
-- ============================================================================
-- Compare DECIMAL(18,3) exactness against IEEE-754 DOUBLE rounding drift
SELECT
    money_amount(money(123456789012345.678, 'EUR'))          AS exact_decimal_eur,
    money_amount(money(123456789012345.678::DOUBLE, 'EUR'))  AS drifted_double_eur,
    money_from_cents(10050, 'EUR')                           AS eur_from_cents,
    money_from_cents(1000,  'JPY')                           AS jpy_zero_decimals,
    money_from_cents(1250,  'KWD')                           AS kwd_three_decimals,
    TRY(money(100.00, 'XYZ'))                                AS invalid_currency_null;

-- Currency-safe invoice line arithmetic and per-currency totals
CREATE TABLE supplier_invoices (
    invoice_no VARCHAR,
    net_val DECIMAL(18,3),
    shipping_val DECIMAL(18,3),
    ccy VARCHAR
);
INSERT INTO supplier_invoices VALUES
    ('INV-2026-001', 1250.500, 45.000, 'eur'),
    ('INV-2026-002', 7800.250, 95.000, 'EUR'),
    ('INV-2026-003', 2600.000, 60.000, 'CHF'),
    ('INV-2026-004',  480.750, 19.250, 'GBP'),
    ('INV-2026-005', 85000.000, 1500.000, 'JPY');

WITH line_totals AS (
    SELECT
        invoice_no,
        money_add(money(net_val, ccy), money(shipping_val, ccy)) AS gross_money
    FROM supplier_invoices
)
SELECT
    invoice_no,
    money_currency(gross_money)                  AS currency,
    currency_name(money_currency(gross_money))   AS currency_label,
    money_amount(gross_money)                    AS exact_amount,
    money_format(gross_money, 'symbol')          AS display_symbol,
    money_format(gross_money, 'code')            AS display_code
FROM line_totals
ORDER BY invoice_no;

-- Aggregate exact totals safely by currency (never summing across currencies)
WITH line_totals AS (
    SELECT money_add(money(net_val, ccy), money(shipping_val, ccy)) AS gross_money
    FROM supplier_invoices
)
SELECT
    money_currency(gross_money) AS currency,
    count(*)                    AS invoice_count,
    money_format(money(sum(money_amount(gross_money)), money_currency(gross_money)), 'symbol') AS total_formatted
FROM line_totals
GROUP BY money_currency(gross_money)
ORDER BY currency;
