-- Run at repository root: duckdb -no-agent < tools/text_fixtures/generate.sql
.bail on
SELECT CASE WHEN version()='v2.0.1' THEN true ELSE error('Pin DuckDB v2.0.1') END;
LOAD json;
SET threads = 1;
SET TimeZone = 'UTC';
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/macros.sql

-- 620 entities, exactly 93 (15%) with 1..3 additional observations.
CREATE OR REPLACE TEMP TABLE vendor_base AS
WITH countries AS (
    SELECT id, CASE WHEN id<6 OR pick(20261211,id,'country',0,100)<62 THEN 'DE'
        ELSE ['AT','CH','PL','CZ','IT','US','GB'][1+pick(20261211,id,'country2',0,7)] END country
    FROM range(620) r(id)
), fields AS (
    SELECT *, CASE WHEN id IN (0,2,3) THEN 'Müller Pumpen' WHEN id=1 THEN 'Müller Pumpenbau'
        WHEN id IN (4,5) THEN 'Schneider Lagertechnik'
        ELSE word(country,'last',id,'name')||' '||word(country,'supplier_trade',id,'trade') END base_name,
        CASE WHEN id IN (0,2,3,4,5) THEN 'GmbH' WHEN id=1 THEN 'AG' ELSE word(country,'legal',id,'legal') END legal_form,
        CASE WHEN id<6 THEN 'Hauptstraße' ELSE word(country,'street',id,'street') END street,
        (1+pick(20261211,id,'house',0,180))::VARCHAR || CASE WHEN pick(20261211,id,'house_suffix',0,10)=0 THEN 'a' ELSE '' END house_no,
        CASE WHEN id IN (0,1,4) THEN {'postal_code':'72764','city':'Reutlingen'}
             WHEN id IN (2,5) THEN {'postal_code':'89073','city':'Ulm'}
             WHEN id=3 THEN {'postal_code':'70173','city':'Stuttgart'} ELSE location(country,id,'location') END addr,
        CASE country WHEN 'DE' THEN digits(20261211,id,'bban',18)
            WHEN 'AT' THEN digits(20261211,id,'bban',16) WHEN 'CH' THEN digits(20261211,id,'bban',17)
            WHEN 'PL' THEN digits(20261211,id,'bban',24) WHEN 'CZ' THEN digits(20261211,id,'bban',20)
            WHEN 'IT' THEN 'A'||digits(20261211,id,'bban',22)
            WHEN 'GB' THEN 'TEST'||digits(20261211,id,'bban',14) ELSE NULL END bban
    FROM countries
)
SELECT id, base_name||' '||legal_form name, base_name, legal_form, street, house_no,
    addr.postal_code postal_code, addr.city city, country, vat(country,id) vat,
    CASE WHEN bban IS NOT NULL THEN make_iban(country,bban) END iban,
    city_phone(country,addr.city,id) phone,
    'einkauf@'||slug(base_name)||'.example' email
FROM fields;

CREATE OR REPLACE TEMP TABLE vendor_observations AS
WITH versions AS (
    SELECT b.*, v.variant, CASE WHEN id=0 AND v.variant=1 THEN 0
        WHEN id=2 AND v.variant=1 THEN 1 ELSE pick(20261211,id,'noise',v.variant,8) END noise
    FROM vendor_base b, range(CASE WHEN id<93 THEN 2+pick(20261211,id,'variants',0,3) ELSE 1 END) v(variant)
), changed AS (
    SELECT id, variant,
        CASE WHEN variant=0 THEN name
            WHEN noise=0 THEN base_name||' '||CASE legal_form WHEN 'GmbH' THEN 'Gesellschaft mit beschränkter Haftung' ELSE legal_form END
            WHEN noise=1 THEN ascii_de(base_name)||' '||CASE legal_form WHEN 'GmbH' THEN 'G.m.b.H.' ELSE legal_form END
            WHEN noise=2 THEN upper(name) WHEN noise=3 THEN base_name
            WHEN noise=4 THEN list_aggregate(list_reverse(string_split(base_name,' ')), 'string_agg',' ')||' '||legal_form
            WHEN noise=5 THEN typo(base_name)||' '||legal_form
            ELSE name END name,
        CASE WHEN variant=0 THEN legal_form WHEN noise=3 THEN NULL
            WHEN noise=0 AND legal_form='GmbH' THEN 'Gesellschaft mit beschränkter Haftung'
            WHEN noise=1 AND legal_form='GmbH' THEN 'G.m.b.H.' ELSE legal_form END legal_form,
        CASE WHEN variant>0 AND noise=6 THEN CASE country WHEN 'PL' THEN 'Przemysłowa'
            WHEN 'CZ' THEN 'Průmyslová' WHEN 'IT' THEN 'Via Industria' WHEN 'US' THEN 'Industrial Road'
            WHEN 'GB' THEN 'Industrial Road' ELSE 'Industriestraße' END
            WHEN variant>0 AND noise IN (0,1,4) THEN replace(replace(ascii_de(street),'strasse','str.'),'Strasse','Str.')
            ELSE street END street,
        CASE WHEN variant>0 AND noise=6 THEN (house_no::VARCHAR||'b') ELSE house_no END house_no,
        postal_code, city, country,
        CASE WHEN variant>0 AND noise IN (3,5,6) THEN NULL ELSE vat END vat,
        CASE WHEN variant>0 AND noise IN (3,5,6) THEN NULL ELSE iban END iban,
        CASE WHEN variant>0 AND noise=7 THEN replace(phone,' ','') ELSE phone END phone,
        CASE WHEN variant>0 AND noise IN (3,5,6) THEN NULL ELSE email END email
    FROM versions
)
SELECT 'V'||lpad(row_number() OVER (ORDER BY hash(20261211::BIGINT,id::BIGINT,'record-id',variant::BIGINT),id,variant)::VARCHAR,4,'0') record_id,
    'E'||lpad(id::VARCHAR,4,'0') entity_id, * EXCLUDE(id,variant) FROM changed;
COPY (SELECT * EXCLUDE(entity_id),entity_split('vendor',entity_id) split FROM vendor_observations ORDER BY record_id)
TO 'test/data/text/vendors.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');
COPY (SELECT record_id,entity_id FROM vendor_observations ORDER BY record_id)
TO 'test/data/text/vendors_truth.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');

-- Fifty distinct specifications per group; retain attributes internally for span annotation.
CREATE OR REPLACE TEMP TABLE materials AS
WITH ids AS (
    SELECT id, id//50 g, id%50 n FROM range(300) r(id)
), specs AS (
    SELECT *, CASE g WHEN 0 THEN n%4 WHEN 1 THEN 4 WHEN 2 THEN 5+n%2
        WHEN 3 THEN 7 WHEN 4 THEN 8+n%2 ELSE 10+n%2 END product_id,
        CASE g WHEN 0 THEN CASE WHEN n//32=0 AND n%4<2 THEN 0 ELSE 1 END
            WHEN 1 THEN 5 WHEN 2 THEN 2+n%3 WHEN 3 THEN 6
            WHEN 4 THEN CASE WHEN n%2=0 THEN 8 ELSE 0 END ELSE CASE WHEN n%2=0 THEN 1 ELSE 7 END END substance_id,
        CASE g WHEN 0 THEN 'DN'||[32,40,50,65,80,100,125,150][1+(n//4)%8]
            WHEN 1 THEN [6000,6001,6002,6003,6004,6005,6006,6200,6201,6202,6203,6204,6205,6206,6207,6208,6209,6210,6301,6302,6303,6304,6305,6306,6307][1+n%25]::VARCHAR||CASE WHEN n<25 THEN '-2RS' ELSE '-C3' END
            WHEN 2 THEN CASE WHEN n%2=0 THEN (20+5*(n//2))||'x'||(35+5*(n//2))||'x7 mm' ELSE (10+5*(n//2))||'x3 mm' END
            WHEN 3 THEN ['0.75','1.1','2.2','3','4','5.5','7.5','11','15','22'][1+n%10]||' kW'
            WHEN 4 THEN 'DN'||[15,20,25,32,40,50,65,80,100,150][1+n%10]
            ELSE 'DN'||[15,20,25,32,40,50,65,80,100,150][1+n%10] END dimension,
        CASE g WHEN 0 THEN 'PN'||CASE WHEN n%4=3 THEN '40' ELSE '16' END||' '||CASE WHEN n//32=0 THEN 'S1' ELSE 'X1' END
            WHEN 1 THEN 'DIN 625'
            WHEN 2 THEN CASE WHEN n%2=0 THEN 'DIN 3760' ELSE 'ISO 3601' END
            WHEN 3 THEN ['230 V B3 2-pole','400 V B3 4-pole','400 V B5 4-pole','690 V B3 4-pole','400 V B14 6-pole'][1+n//10]
            WHEN 4 THEN 'PN'||[10,16,25,40,63][1+n//10]
            ELSE ['2.0','2.6','3.2','4.0','5.0'][1+n//10]||' mm wall, L=6000 mm' END spec
    FROM ids
)
SELECT s.id, 'MAT-'||lpad(s.id::VARCHAR,4,'0') material_no,
    p.material_group, p.text_en product_en, p.text_de product_de,
    sub.text_en substance_en, sub.text_de substance_de, s.dimension, s.spec,
    p.text_en||' '||dimension||', '||sub.text_en||', '||spec canonical_en,
    p.text_de||' '||replace(dimension,'.',',')||', '||sub.text_de||', '||replace(replace(spec,'pole','polig'),'wall','Wand') canonical_de
FROM specs s JOIN read_csv('tools/text_fixtures/vocab/products.csv') p USING(product_id)
JOIN read_csv('tools/text_fixtures/vocab/substances.csv') sub USING(substance_id);
-- Some catalogue entries are deliberately monolingual. The internal bilingual
-- vocabulary remains available to write opposite-language purchase requests.
COPY (SELECT material_no,CASE WHEN id%3<>2 THEN canonical_en END canonical_en,
    CASE WHEN id%3<>1 THEN canonical_de END canonical_de,material_group FROM materials ORDER BY material_no)
TO 'test/data/text/materials_catalogue.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');

CREATE OR REPLACE TEMP TABLE messy AS
WITH selection AS (
    SELECT i, CASE WHEN i<300 THEN i ELSE pick(20261211,i,'material',0,300) END material_id,
        CASE WHEN pick(20261211,i,'language',0,2)=0 THEN 'DE' ELSE 'EN' END language
    FROM range(600) r(i)
), parts AS (
    SELECT s.*, m.material_no, m.material_group,m.product_en canonical_product,m.substance_en canonical_substance,m.spec canonical_spec,
        CASE WHEN language='DE' THEN product_de ELSE product_en END product,
        CASE WHEN language='DE' THEN substance_de ELSE substance_en END substance,
        CASE WHEN i<540 THEN dimension ELSE CASE material_group
            WHEN 'pump' THEN 'DN250' WHEN 'valve' THEN 'DN250' WHEN 'pipe' THEN 'DN250'
            WHEN 'motor' THEN '110 kW' WHEN 'bearing' THEN '22220-E' ELSE '245x260x12 mm' END END dimension,
        CASE WHEN language='DE' THEN replace(replace(spec,'pole','polig'),'wall','Wand') ELSE spec END spec
    FROM selection s JOIN materials m ON m.id=s.material_id
), noise AS (
    SELECT *, CASE pick(20261211,i,'noise',0,4)
        WHEN 0 THEN replace(replace(replace(product,'Rillenkugellager','Rillenlager'),'Electric motor','Elec. motor'),'Elektromotor','E-Motor')
        WHEN 1 THEN typo(product) WHEN 2 THEN ascii_de(product) ELSE product END noisy_product,
        CASE WHEN language='DE' THEN replace(dimension,'.',',') ELSE dimension END dim
    FROM parts
)
SELECT 'I'||lpad(i::VARCHAR,4,'0') record_id, language,
    CASE pick(20261211,i,'order',0,4)
        WHEN 0 THEN noisy_product||' / '||dim||' / '||substance||' / '||spec
        WHEN 1 THEN dim||', '||noisy_product||', '||spec||', '||substance
        WHEN 2 THEN substance||' '||noisy_product||' '||dim||' ('||spec||')'
        ELSE noisy_product||' '||spec||' - '||dim||' - '||substance END ||
    CASE WHEN language='DE' THEN ['; lt. Angebot','; Ersatz benötigt','; bitte einzeln verpacken',''][1+pick(20261211,i,'suffix',0,4)]
        ELSE ['; per quotation','; replacement required','; pack separately',''][1+pick(20261211,i,'suffix',0,4)] END description,
    CASE WHEN i<540 THEN material_no END material_no,
    CASE WHEN i<540 THEN material_no ELSE 'OOC-'||sha256(canonical_product||'|'||canonical_substance||'|'||dimension||'|'||canonical_spec) END entity_id,
    entity_split('material',entity_id) split,
    i<540 AND ((language='DE' AND material_id%3=1) OR (language='EN' AND material_id%3=2)) cross_language
FROM noise;
COPY (SELECT * FROM messy ORDER BY record_id)
TO 'test/data/text/materials_messy.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');

.read tools/text_fixtures/notes.sql
.read tools/text_fixtures/token_windows.sql
.read tools/text_fixtures/customers.sql

-- Snapshot replay is offline. Explicit refresh lives in fetch_gleif.sql.
CREATE OR REPLACE TEMP TABLE gleif AS SELECT * FROM read_json('tools/text_fixtures/sources/gleif_de.jsonl');
COPY (SELECT lei,legal_name,to_json(other_names)::VARCHAR other_names,legal_address,city,postal_code FROM gleif ORDER BY lei)
TO 'test/data/text/gleif_de_sample.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');
COPY (SELECT lei,legal_name,alias.name variant_name,alias.type name_type,entity_split('gleif',lei) split
    FROM gleif, unnest(other_names) u(alias) WHERE alias.name<>legal_name
    ORDER BY lei,variant_name,name_type)
TO 'test/data/text/gleif_de_pairs.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');
COPY (SELECT nullif(trim(COLUMNS(*)),'') ,entity_split('febrl',split_part(rec_id,'-',2)) split FROM read_csv('tools/text_fixtures/sources/febrl_dataset1.csv',all_varchar=true, normalize_names=true)
    ORDER BY rec_id)
TO 'test/data/text/febrl1.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');
SELECT 'Fixtures generated; run tools/text_fixtures/check.sql' status;
