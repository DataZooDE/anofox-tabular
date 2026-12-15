-- Run at repository root: duckdb -no-agent < tools/text_fixtures/generate.sql
.bail on
SELECT CASE WHEN version()='v2.0.1' THEN true ELSE error('Pin DuckDB v2.0.1') END;
LOAD json;
SET threads = 1;
SET TimeZone = 'UTC';
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/macros.sql

-- Select curated keys by their normal hash split; never override allocation.
CREATE OR REPLACE TEMP TABLE curated AS
SELECT id,split,row_number() OVER(PARTITION BY split ORDER BY id) slot FROM
 (SELECT id,entity_split('vendor','E'||lpad(id::VARCHAR,4,'0')) split FROM range(93) r(id))
QUALIFY slot<=6;
CREATE OR REPLACE TEMP TABLE vendor_candidates AS
SELECT id,country,k,word(country,'last',id+k*620,'name')||' '||word(country,'supplier_trade',id+k*620,'trade') base_name,
 word(country,'legal',id,'legal') legal_form FROM
 (SELECT id,CASE WHEN id IN (SELECT id FROM curated) OR pick(20261211,id,'country',0,100)<62 THEN 'DE'
 ELSE ['AT','CH','PL','CZ','IT','US','GB'][1+pick(20261211,id,'country2',0,7)] END country FROM range(620) r(id)),range(100) r(k);
-- Greedy deterministic re-picking avoids accidental name collisions, including DE/AT/CH.
CREATE OR REPLACE TEMP TABLE chosen_names AS
WITH RECURSIVE chosen AS (
 SELECT -1::BIGINT id,[]::VARCHAR[] used,''::VARCHAR base_name
 UNION ALL
 SELECT c.id+1,list_append(c.used,n.base_name),n.base_name FROM chosen c,
 LATERAL (SELECT base_name FROM vendor_candidates n WHERE n.id=c.id+1
 AND NOT list_contains(c.used,n.base_name) AND NOT regexp_matches(n.base_name,'^(Müller|Schneider|Schröder|Fischer) (Pumpen|Pumpenbau|Lagertechnik)$') ORDER BY k LIMIT 1) n
 WHERE c.id<619
) SELECT id,base_name FROM chosen WHERE id>=0;
CREATE OR REPLACE TEMP TABLE vendor_base AS
WITH fields AS (
 SELECT n.id,c.country,
 CASE WHEN h.slot<=4 THEN CASE h.split WHEN 'validation' THEN 'Müller' ELSE 'Schröder' END||CASE WHEN h.slot=2 THEN ' Pumpenbau' ELSE ' Pumpen' END
 WHEN h.slot>4 THEN CASE h.split WHEN 'validation' THEN 'Schneider' ELSE 'Fischer' END||' Lagertechnik' ELSE n.base_name END base_name,
 CASE WHEN h.slot=2 THEN 'AG' WHEN h.slot IS NOT NULL THEN 'GmbH' ELSE c.legal_form END legal_form,
 word(c.country,'street',n.id,'street') street,(1+pick(20261211,n.id,'house',0,180))::VARCHAR house_no,
 CASE WHEN h.slot IN (1,2,5) THEN {'postal_code':'72764','city':'Reutlingen'} WHEN h.slot IN (3,6) THEN {'postal_code':'89073','city':'Ulm'}
 WHEN h.slot=4 THEN {'postal_code':'70173','city':'Stuttgart'} ELSE location(c.country,n.id,'location') END addr
 FROM chosen_names n JOIN vendor_candidates c ON n.id=c.id AND c.k=0 LEFT JOIN curated h ON h.id=n.id
), bank AS (
 SELECT *,CASE country WHEN 'DE' THEN digits(20261211,id,'bban',18) WHEN 'AT' THEN digits(20261211,id,'bban',16)
 WHEN 'CH' THEN digits(20261211,id,'bban',17) WHEN 'PL' THEN digits(20261211,id,'bban',24) WHEN 'CZ' THEN digits(20261211,id,'bban',20)
 WHEN 'IT' THEN 'A'||digits(20261211,id,'bban',22) WHEN 'GB' THEN 'TEST'||digits(20261211,id,'bban',14) END bban,
 row_number() OVER(PARTITION BY country,addr.city ORDER BY id) city_rank,min(id) OVER(PARTITION BY country,addr.city) switchboard_id FROM fields
)
SELECT id,base_name||' '||legal_form name,base_name,legal_form,street,house_no,addr.postal_code postal_code,addr.city city,country,vat(country,id) vat,
 CASE WHEN bban IS NOT NULL THEN make_iban(country,bban) END iban,
 city_phone(country,addr.city,CASE WHEN city_rank<=3 THEN switchboard_id ELSE id END) phone,
 CASE country WHEN 'PL' THEN 'zakupy' WHEN 'CZ' THEN 'nakup' WHEN 'IT' THEN 'acquisti' WHEN 'US' THEN 'purchasing' WHEN 'GB' THEN 'purchasing' ELSE 'einkauf' END
 ||'@'||slug(base_name)||'-'||slug(addr.city)||'-'||id||'.example' email FROM bank;
COPY (SELECT split||'-'||CASE WHEN slot<=4 THEN 'near-name' ELSE 'same-name-other-city' END group_id,
 CASE WHEN slot<=4 THEN 'near-name' ELSE 'same-name-other-city' END kind,'E'||lpad(id::VARCHAR,4,'0') entity_id,split
 FROM curated ORDER BY split,slot) TO 'test/data/text/vendors_hard_negatives.csv' (HEADER);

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
        CASE WHEN variant>0 AND variant%3=1 THEN NULL WHEN variant>0 AND variant%3=2 THEN city_phone(country,city,id+10000) ELSE phone END phone,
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
    p.text_de||' '||replace(dimension,'.',',')||', '||sub.text_de||', '||de_spec(spec) canonical_de
FROM specs s JOIN read_csv('tools/text_fixtures/vocab/products.csv') p USING(product_id)
JOIN read_csv('tools/text_fixtures/vocab/substances.csv') sub USING(substance_id);
-- Some catalogue entries are deliberately monolingual. The internal bilingual
-- vocabulary remains available to write opposite-language purchase requests.
COPY (SELECT material_no,CASE WHEN id%3<>2 THEN canonical_en END canonical_en,
    CASE WHEN id%3<>1 THEN canonical_de END canonical_de,material_group FROM materials ORDER BY material_no)
TO 'test/data/text/materials_catalogue.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');

-- Out-of-catalogue tuples use familiar components, with disjoint corruption families.
CREATE OR REPLACE TEMP TABLE ooc AS
WITH candidates AS (
 SELECT m.*,d.dimension donor_dimension,d.substance_en donor_substance_en,d.substance_de donor_substance_de,
 family,CASE WHEN family='dimension' THEN d.dimension ELSE m.dimension END bad_dimension,
 CASE WHEN family='substance' THEN d.substance_en ELSE m.substance_en END bad_substance_en,
 CASE WHEN family='substance' THEN d.substance_de ELSE m.substance_de END bad_substance_de
 FROM materials m JOIN materials d ON m.material_group=d.material_group,
 (VALUES ('dimension'),('substance')) f(family)
), absent AS (
 SELECT *, 'OOC-'||sha256(product_en||'|'||bad_substance_en||'|'||bad_dimension||'|'||spec) entity_key FROM candidates c
 WHERE NOT EXISTS (SELECT 1 FROM materials x WHERE x.product_en=c.product_en AND x.substance_en=c.bad_substance_en AND x.dimension=c.bad_dimension AND x.spec=c.spec)
), unique_tuples AS (
 SELECT DISTINCT ON(entity_key) * FROM absent WHERE entity_split('material',entity_key)=CASE family WHEN 'dimension' THEN 'validation' ELSE 'heldout' END ORDER BY entity_key,id
)
SELECT *,row_number() OVER(PARTITION BY family ORDER BY hash(entity_key),entity_key) rank FROM unique_tuples QUALIFY rank<=30;
CREATE OR REPLACE TEMP TABLE messy_parts AS
SELECT i,m.id material_id,m.material_no,m.product_en,m.product_de,m.substance_en,m.substance_de,m.dimension,m.spec,m.material_no entity_id,'matched' family
 FROM range(540) r(i) JOIN materials m ON m.id=CASE WHEN i<300 THEN i ELSE pick(20261211,i,'material',0,300) END
UNION ALL SELECT 539+row_number() OVER(ORDER BY family,rank),id,NULL,product_en,product_de,bad_substance_en,bad_substance_de,bad_dimension,spec,entity_key,family FROM ooc;
CREATE OR REPLACE TEMP TABLE messy AS
WITH parts AS (
 SELECT *,CASE WHEN pick(20261211,i,'language',0,2)=0 THEN 'DE' ELSE 'EN' END language,
 CASE WHEN language='DE' THEN product_de ELSE product_en END product,
 CASE WHEN language='DE' THEN substance_de ELSE substance_en END substance,
 CASE WHEN language='DE' THEN de_spec(dimension) ELSE dimension END dim,
 CASE WHEN language='DE' THEN de_spec(spec) ELSE spec END local_spec FROM messy_parts
), noise AS (
 SELECT *,CASE pick(20261211,i,'noise',0,4) WHEN 0 THEN replace(replace(replace(product,'Rillenkugellager','Rillenlager'),'Electric motor','Elec. motor'),'Elektromotor','E-Motor')
 WHEN 1 THEN typo(product) WHEN 2 THEN ascii_de(product) ELSE product END noisy_product FROM parts
)
SELECT 'I'||lpad(row_number() OVER(ORDER BY hash(20261211::BIGINT,i,'record-id'),i)::VARCHAR,4,'0') record_id,language,
 CASE pick(20261211,i,'order',0,4) WHEN 0 THEN noisy_product||' / '||dim||' / '||substance||' / '||local_spec
 WHEN 1 THEN dim||', '||noisy_product||', '||local_spec||', '||substance WHEN 2 THEN substance||' '||noisy_product||' '||dim||' ('||local_spec||')'
 ELSE noisy_product||' '||local_spec||' - '||dim||' - '||substance END||
 CASE WHEN language='DE' THEN ['; lt. Angebot','; Ersatz benötigt','; bitte einzeln verpacken',''][1+pick(20261211,i,'suffix',0,4)]
 ELSE ['; per quotation','; replacement required','; pack separately',''][1+pick(20261211,i,'suffix',0,4)] END description,
 material_no,entity_id,entity_split('material',entity_id) split,
 material_no IS NOT NULL AND ((language='DE' AND material_id%3=1) OR (language='EN' AND material_id%3=2)) cross_language,
 product_en,substance_en,dimension,spec,family FROM noise;
COPY (SELECT * EXCLUDE(product_en,substance_en,dimension,spec,family) FROM messy ORDER BY record_id)
TO 'test/data/text/materials_messy.csv' (HEADER,NULL '',NEW_LINE '\n');
COPY (SELECT record_id,product_en,substance_en,dimension,spec,family FROM messy ORDER BY record_id)
TO 'test/data/text/materials_cases.csv' (HEADER);

.read tools/text_fixtures/notes.sql
.read tools/text_fixtures/token_windows.sql
.read tools/text_fixtures/heldout2.sql
.read tools/text_fixtures/customers.sql

.read tools/text_fixtures/snapshots.sql
.read tools/text_fixtures/match_heldout2_macros.sql
.read tools/text_fixtures/materials_heldout2.sql
.read tools/text_fixtures/vendors_heldout2.sql
.read tools/text_fixtures/gleif_heldout2.sql
.read tools/text_fixtures/materials_heldout3.sql
.read tools/text_fixtures/vendors_heldout3.sql
.read tools/text_fixtures/gleif_heldout3.sql
.read tools/text_fixtures/materials_heldout4.sql
.read tools/text_fixtures/vendors_heldout4.sql
.read tools/text_fixtures/gleif_heldout4.sql
.read tools/text_fixtures/heldout5_macros.sql
.read tools/text_fixtures/materials_heldout5.sql
.read tools/text_fixtures/vendors_heldout5.sql
.read tools/text_fixtures/gleif_heldout5.sql
.read tools/text_fixtures/roles.sql
SELECT 'Fixtures generated; run tools/text_fixtures/check.sql' status;
