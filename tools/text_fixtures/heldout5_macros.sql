-- Fresh seed for heldout5 helper choices; earlier macros remain untouched.
-- Internal tooling only. All choice inputs have fixed types, including k.
-- Avalanche the combined hash once more: low-bit modulo of DuckDB's combined
-- hash alone correlates fields when vocabulary sizes are powers of two.
CREATE OR REPLACE MACRO h5_pick(seed, entity_id, field, k, n) AS
    (hash(hash(seed::BIGINT, entity_id::BIGINT, field::VARCHAR, k::BIGINT)) % n::UBIGINT)::BIGINT;
CREATE OR REPLACE MACRO h5_ascii_de(s) AS replace(replace(replace(replace(
    replace(replace(replace(s, 'Ä', 'Ae'), 'Ö', 'Oe'), 'Ü', 'Ue'),
    'ä', 'ae'), 'ö', 'oe'), 'ü', 'ue'), 'ß', 'ss');
CREATE OR REPLACE MACRO h5_slug(s) AS trim(regexp_replace(
    replace(strip_accents(lower(h5_ascii_de(s))), 'ł', 'l'), '[^a-z0-9]+', '-', 'g'), '-');
CREATE OR REPLACE MACRO h5_digits(seed, entity_id, field, n) AS
    list_aggregate(list_transform(range(n), lambda k:
        h5_pick(seed, entity_id, field, k, 10)::VARCHAR), 'string_agg', '');
CREATE OR REPLACE MACRO h5_tax_body(id, n) AS
    (1+h5_pick(20261231,id,'vat-first',0,9))::VARCHAR||h5_digits(20261231,id,'vat',n-1);
CREATE OR REPLACE MACRO h5_word(c, kind_arg, entity_id, field) AS (
    SELECT words[1 + h5_pick(20261231, entity_id, field, 0, len(words))]
    FROM vocab_words WHERE country = c AND kind = kind_arg
);
CREATE OR REPLACE MACRO h5_location(c, entity_id, field) AS (
    SELECT places[1 + h5_pick(20261231, entity_id, field, 0, len(places))]
    FROM vocab_locations WHERE country = c
);
-- ABAP iban_check: expand A..Z to 10..35, streaming modulo avoids huge integers.
CREATE OR REPLACE MACRO h5_iban_numeric(s) AS list_aggregate(
    list_transform(string_split(s, ''), lambda c:
        CASE WHEN c BETWEEN 'A' AND 'Z' THEN (ascii(c)-55)::VARCHAR ELSE c END),
    'string_agg', '');
CREATE OR REPLACE MACRO h5_mod97(s) AS list_reduce(
    list_transform(string_split(s, ''), lambda c: c::BIGINT),
    lambda remainder, digit: (remainder * 10 + digit) % 97, 0::BIGINT);
CREATE OR REPLACE MACRO h5_make_iban(country, bban) AS
    country || lpad((98-h5_mod97(h5_iban_numeric(bban || country || '00')))::VARCHAR, 2, '0') || bban;
CREATE OR REPLACE MACRO h5_de_vat_digit(body) AS
    (11 - list_reduce(list_transform(string_split(body, ''), lambda c: c::BIGINT),
        lambda product, digit: (2 * CASE WHEN (digit+product)%10=0 THEN 10 ELSE (digit+product)%10 END)%11,
        10::BIGINT)) % 10;
CREATE OR REPLACE MACRO h5_weighted(body, weights) AS
    list_sum(list_transform(range(len(weights)), lambda i: body[i+1]::INTEGER * weights[i+1]));
CREATE OR REPLACE MACRO h5_luhn_even(body) AS list_sum(list_transform(range(strlen(body)), lambda i:
    CASE WHEN i%2=0 THEN body[i+1]::INTEGER
         WHEN body[i+1]::INTEGER*2>9 THEN body[i+1]::INTEGER*2-9
         ELSE body[i+1]::INTEGER*2 END));
CREATE OR REPLACE MACRO h5_vat(country, id) AS CASE country
    WHEN 'DE' THEN 'DE' || h5_tax_body(id,8) || h5_de_vat_digit(h5_tax_body(id,8))::VARCHAR
    WHEN 'PL' THEN (SELECT 'PL' || body || (h5_weighted(body,[6,5,7,2,3,4,5,6,7])%11)::VARCHAR
        FROM (SELECT k, h5_digits(20261231,id,'vat-'||k,9) body FROM range(100) r(k))
        WHERE h5_weighted(body,[6,5,7,2,3,4,5,6,7])%11<10 ORDER BY k LIMIT 1)
    WHEN 'CZ' THEN (SELECT 'CZ'||body||(((11-h5_weighted(body,[8,7,6,5,4,3,2])%11)%10))::VARCHAR FROM (SELECT (1+h5_pick(20261231,id,'cz-first',0,8))::VARCHAR||h5_digits(20261231,id,'vat',6) body))
    WHEN 'IT' THEN 'IT' || h5_digits(20261231,id,'vat',7) || '100' ||
        ((10-h5_luhn_even(h5_digits(20261231,id,'vat',7)||'100')%10)%10)::VARCHAR
    WHEN 'AT' THEN 'ATU' || h5_digits(20261231,id,'vat',7) ||
        ((10-(h5_luhn_even(h5_digits(20261231,id,'vat',7))+4)%10)%10)::VARCHAR
    -- GB/CH are syntax fixtures, not a claim about domestic checksum/registration.
    WHEN 'CH' THEN 'CHE-'||h5_digits(20261231,id,'vat',3)||'.'||h5_digits(20261231,id,'vat2',3)||'.'||h5_digits(20261231,id,'vat3',3)||' MWST'
    WHEN 'GB' THEN 'GB'||h5_digits(20261231,id,'vat',9)
    ELSE h5_digits(20261231,id,'vat',2)||'-'||h5_digits(20261231,id,'vat2',7) END;
CREATE OR REPLACE MACRO h5_typo(s) AS (SELECT CASE WHEN length(s)<4 THEN s
    WHEN op=0 THEN s[:pos-1]||s[pos+1:pos+1]||s[pos:pos]||s[pos+2:]
    WHEN op=1 THEN s[:pos-1]||s[pos+1:]
    ELSE s[:pos]||s[pos:] END
    FROM (SELECT 2+h5_pick(20261231,(hash(s)%1000000)::BIGINT,'typo-position',0,greatest(1,length(s)-3)) pos,
        h5_pick(20261231,(hash(s)%1000000)::BIGINT,'typo-operation',0,3) op));
CREATE OR REPLACE MACRO h5_de_spec(s) AS replace(replace(regexp_replace(s,'([0-9])\.([0-9])','\1,\2','g'),'pole','polig'),'wall','Wand');
CREATE OR REPLACE MACRO h5_country_language(c) AS CASE WHEN c IN ('DE','AT','CH') THEN 'DE' WHEN c='CZ' THEN 'CS' WHEN c IN ('PL','IT') THEN c ELSE 'EN' END;
-- DuckDB 2.0.1 has no BLOB substring overload. This slices bytes, not codepoints.
-- start is zero-based; stop is exclusive, just like UTF-8 annotation offsets.
CREATE OR REPLACE MACRO h5_blob_slice(b, start_byte, stop_byte) AS
    unhex(substring(hex(b), start_byte*2+1, (stop_byte-start_byte)*2));
-- Shared business entities use the same domain/key across files. The threshold
-- is a 50/50 hash allocation, not an exact row quota that could split duplicates.
CREATE OR REPLACE MACRO h5_entity_split(domain, entity_key) AS
    CASE WHEN hash(hash(20261231::BIGINT,domain::VARCHAR,entity_key::VARCHAR,'split'))%2=0
        THEN 'validation' ELSE 'heldout' END;
CREATE OR REPLACE MACRO h5_city_phone(c, town, id) AS (
    SELECT international_prefix||' '||h5_digits(20261231,id,'phone',subscriber_digits::INTEGER)
    FROM read_csv('tools/text_fixtures/vocab/phone_areas.csv') WHERE country=c AND city=town
);
CREATE OR REPLACE MACRO h5_to_nfd(s) AS (
    SELECT string_agg(coalesce(m.decomposed,u.ch),'' ORDER BY ord)
    FROM unnest(string_split(s,'')) WITH ORDINALITY u(ch,ord)
    LEFT JOIN unicode_decomposition m ON m.character=u.ch
);
