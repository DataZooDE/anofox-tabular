-- Reuse the Faker-ported fixture helpers with a fresh DEVELOPMENT seed.
-- Internal tooling only. All choice inputs have fixed types, including k.
-- Avalanche the combined hash once more: low-bit modulo of DuckDB's combined
-- hash alone correlates fields when vocabulary sizes are powers of two.
CREATE OR REPLACE MACRO pick(seed, entity_id, field, k, n) AS
    (hash(hash(seed::BIGINT, entity_id::BIGINT, field::VARCHAR, k::BIGINT)) % n::UBIGINT)::BIGINT;
CREATE OR REPLACE MACRO ascii_de(s) AS replace(replace(replace(replace(
    replace(replace(replace(s, 'Ä', 'Ae'), 'Ö', 'Oe'), 'Ü', 'Ue'),
    'ä', 'ae'), 'ö', 'oe'), 'ü', 'ue'), 'ß', 'ss');
CREATE OR REPLACE MACRO slug(s) AS trim(regexp_replace(
    replace(strip_accents(lower(ascii_de(s))), 'ł', 'l'), '[^a-z0-9]+', '-', 'g'), '-');
CREATE OR REPLACE MACRO digits(seed, entity_id, field, n) AS
    list_aggregate(list_transform(range(n), lambda k:
        pick(seed, entity_id, field, k, 10)::VARCHAR), 'string_agg', '');
CREATE OR REPLACE MACRO tax_body(id, n) AS
    (1+pick(202612220801,id,'vat-first',0,9))::VARCHAR||digits(202612220801,id,'vat',n-1);
CREATE OR REPLACE MACRO word(c, kind_arg, entity_id, field) AS (
    SELECT words[1 + pick(202612220801, entity_id, field, 0, len(words))]
    FROM vocab_words WHERE country = c AND kind = kind_arg
);
CREATE OR REPLACE MACRO location(c, entity_id, field) AS (
    SELECT places[1 + pick(202612220801, entity_id, field, 0, len(places))]
    FROM vocab_locations WHERE country = c
);
-- ABAP iban_check: expand A..Z to 10..35, streaming modulo avoids huge integers.
CREATE OR REPLACE MACRO iban_numeric(s) AS list_aggregate(
    list_transform(string_split(s, ''), lambda c:
        CASE WHEN c BETWEEN 'A' AND 'Z' THEN (ascii(c)-55)::VARCHAR ELSE c END),
    'string_agg', '');
CREATE OR REPLACE MACRO mod97(s) AS list_reduce(
    list_transform(string_split(s, ''), lambda c: c::BIGINT),
    lambda remainder, digit: (remainder * 10 + digit) % 97, 0::BIGINT);
CREATE OR REPLACE MACRO make_iban(country, bban) AS
    country || lpad((98-mod97(iban_numeric(bban || country || '00')))::VARCHAR, 2, '0') || bban;
CREATE OR REPLACE MACRO de_vat_digit(body) AS
    (11 - list_reduce(list_transform(string_split(body, ''), lambda c: c::BIGINT),
        lambda product, digit: (2 * CASE WHEN (digit+product)%10=0 THEN 10 ELSE (digit+product)%10 END)%11,
        10::BIGINT)) % 10;
CREATE OR REPLACE MACRO weighted(body, weights) AS
    list_sum(list_transform(range(len(weights)), lambda i: body[i+1]::INTEGER * weights[i+1]));
CREATE OR REPLACE MACRO luhn_even(body) AS list_sum(list_transform(range(strlen(body)), lambda i:
    CASE WHEN i%2=0 THEN body[i+1]::INTEGER
         WHEN body[i+1]::INTEGER*2>9 THEN body[i+1]::INTEGER*2-9
         ELSE body[i+1]::INTEGER*2 END));
CREATE OR REPLACE MACRO vat(country, id) AS CASE country
    WHEN 'DE' THEN 'DE' || tax_body(id,8) || de_vat_digit(tax_body(id,8))::VARCHAR
    WHEN 'PL' THEN (SELECT 'PL' || body || (weighted(body,[6,5,7,2,3,4,5,6,7])%11)::VARCHAR
        FROM (SELECT k, digits(202612220801,id,'vat-'||k,9) body FROM range(100) r(k))
        WHERE weighted(body,[6,5,7,2,3,4,5,6,7])%11<10 ORDER BY k LIMIT 1)
    WHEN 'CZ' THEN (SELECT 'CZ'||body||(((11-weighted(body,[8,7,6,5,4,3,2])%11)%10))::VARCHAR FROM (SELECT (1+pick(202612220801,id,'cz-first',0,8))::VARCHAR||digits(202612220801,id,'vat',6) body))
    WHEN 'IT' THEN 'IT' || digits(202612220801,id,'vat',7) || '100' ||
        ((10-luhn_even(digits(202612220801,id,'vat',7)||'100')%10)%10)::VARCHAR
    WHEN 'AT' THEN 'ATU' || digits(202612220801,id,'vat',7) ||
        ((10-(luhn_even(digits(202612220801,id,'vat',7))+4)%10)%10)::VARCHAR
    -- GB/CH are syntax fixtures, not a claim about domestic checksum/registration.
    WHEN 'CH' THEN 'CHE-'||digits(202612220801,id,'vat',3)||'.'||digits(202612220801,id,'vat2',3)||'.'||digits(202612220801,id,'vat3',3)||' MWST'
    WHEN 'GB' THEN 'GB'||digits(202612220801,id,'vat',9)
    ELSE digits(202612220801,id,'vat',2)||'-'||digits(202612220801,id,'vat2',7) END;
CREATE OR REPLACE MACRO typo(s) AS (SELECT CASE WHEN length(s)<4 THEN s
    WHEN op=0 THEN s[:pos-1]||s[pos+1:pos+1]||s[pos:pos]||s[pos+2:]
    WHEN op=1 THEN s[:pos-1]||s[pos+1:]
    ELSE s[:pos]||s[pos:] END
    FROM (SELECT 2+pick(202612220801,(hash(s)%1000000)::BIGINT,'typo-position',0,greatest(1,length(s)-3)) pos,
        pick(202612220801,(hash(s)%1000000)::BIGINT,'typo-operation',0,3) op));
CREATE OR REPLACE MACRO de_spec(s) AS replace(replace(regexp_replace(s,'([0-9])\.([0-9])','\1,\2','g'),'pole','polig'),'wall','Wand');
CREATE OR REPLACE MACRO country_language(c) AS CASE WHEN c IN ('DE','AT','CH') THEN 'DE' WHEN c='CZ' THEN 'CS' WHEN c IN ('PL','IT') THEN c ELSE 'EN' END;
-- DuckDB 2.0.1 has no BLOB substring overload. This slices bytes, not codepoints.
-- start is zero-based; stop is exclusive, just like UTF-8 annotation offsets.
CREATE OR REPLACE MACRO blob_slice(b, start_byte, stop_byte) AS
    unhex(substring(hex(b), start_byte*2+1, (stop_byte-start_byte)*2));
-- Shared business entities use the same domain/key across files. The threshold
-- is a 50/50 hash allocation, not an exact row quota that could split duplicates.
CREATE OR REPLACE MACRO entity_split(domain, entity_key) AS
    CASE WHEN hash(hash(202612220801::BIGINT,domain::VARCHAR,entity_key::VARCHAR,'split'))%2=0
        THEN 'validation' ELSE 'heldout' END;
-- GB geographic area codes in this vocabulary admit seven-digit subscribers starting 2.
-- Validity is independently checked with metadata pin phonenumbers 9.0.43;
-- this is synthetic allocation, not a claim that a number is unassigned.
CREATE OR REPLACE MACRO city_phone(c, town, id) AS (
    SELECT international_prefix||' '||CASE WHEN c='GB' THEN
        '2'||substring(digits(202612220801,id,'phone',subscriber_digits::INTEGER),2)
        ELSE digits(202612220801,id,'phone',subscriber_digits::INTEGER) END
    FROM read_csv('tools/text_fixtures/vocab/phone_areas.csv') WHERE country=c AND city=town
);
CREATE OR REPLACE MACRO to_nfd(s) AS (
    SELECT string_agg(coalesce(m.decomposed,u.ch),'' ORDER BY ord)
    FROM unnest(string_split(s,'')) WITH ORDINALITY u(ch,ord)
    LEFT JOIN unicode_decomposition m ON m.character=u.ch
);
