-- Authored synthetic company roots (MIT), independent of all previous names.
CREATE OR REPLACE TEMP TABLE h5v_roots AS SELECT country,list(word ORDER BY word_id) words
FROM read_csv('tools/text_fixtures/vocab/heldout5_vendor_roots.csv') GROUP BY country;
CREATE OR REPLACE MACRO h5v_root(c,i) AS (SELECT words[1+h5_pick(20261231,i,'name',0,len(words))] FROM h5v_roots WHERE country=c);
-- Fresh business IDs and names. Reuse existing country/identifier and noise conventions.
-- Independent fresh ID range: all observations belong to the reserved heldout5 split.
CREATE OR REPLACE TEMP TABLE h5v_curated AS SELECT id,'heldout5' split,id-59999 slot FROM range(60000,60006) r(id);
CREATE OR REPLACE TEMP TABLE h5v_vendor_candidates AS
SELECT id,country,k,h5v_root(country,id+k*400)||' '||h5_word(country,'supplier_trade',id+k*400,'trade') base_name,
 h5_word(country,'legal',id,'legal') legal_form FROM
 (SELECT id,CASE WHEN id IN (SELECT id FROM h5v_curated) OR h5_pick(20261231,id,'country',0,100)<62 THEN 'DE'
 ELSE ['AT','CH','PL','CZ','IT','US','GB'][1+h5_pick(20261231,id,'country2',0,7)] END country FROM range(60000,60400) r(id)),range(100) r(k);
-- Greedy deterministic re-picking avoids accidental name collisions, including DE/AT/CH.
CREATE OR REPLACE TEMP TABLE h5v_chosen_names AS
WITH RECURSIVE chosen AS (
 SELECT 59999::BIGINT id,[]::VARCHAR[] used,''::VARCHAR base_name
 UNION ALL
 SELECT c.id+1,list_append(c.used,n.base_name),n.base_name FROM chosen c,
 LATERAL (SELECT base_name FROM h5v_vendor_candidates n WHERE n.id=c.id+1
 AND NOT list_contains(c.used,n.base_name) AND NOT regexp_matches(n.base_name,'^(Kastanienbogen|Quellkristall) ')
 AND NOT EXISTS (SELECT 1 FROM (SELECT base_name FROM vendor_base UNION ALL SELECT base_name FROM h2v_vendor_base UNION ALL SELECT base_name FROM h3v_vendor_base UNION ALL SELECT base_name FROM h4v_vendor_base) old WHERE match_surface(h5_ascii_de(old.base_name))=match_surface(h5_ascii_de(n.base_name))) ORDER BY k LIMIT 1) n
 WHERE c.id<60399
) SELECT id,base_name FROM chosen WHERE id>=60000;
CREATE OR REPLACE TEMP TABLE h5v_vendor_base AS
WITH fields AS (
 SELECT n.id,c.country,
 CASE WHEN h.slot<=4 THEN 'Kastanienbogen'||CASE WHEN h.slot=2 THEN ' Pumpenbau' ELSE ' Pumpen' END
 WHEN h.slot>4 THEN 'Quellkristall'||' Lagertechnik' ELSE n.base_name END base_name,
 CASE WHEN h.slot=2 THEN 'AG' WHEN h.slot IS NOT NULL THEN 'GmbH' ELSE c.legal_form END legal_form,
 h5_word(c.country,'street',n.id,'street') street,(1+h5_pick(20261231,n.id,'house',0,180))::VARCHAR house_no,
 CASE WHEN h.slot IN (1,2,5) THEN {'postal_code':'72764','city':'Reutlingen'} WHEN h.slot IN (3,6) THEN {'postal_code':'89073','city':'Ulm'}
 WHEN h.slot=4 THEN {'postal_code':'70173','city':'Stuttgart'} ELSE h5_location(c.country,n.id,'location') END addr
 FROM h5v_chosen_names n JOIN h5v_vendor_candidates c ON n.id=c.id AND c.k=0 LEFT JOIN h5v_curated h ON h.id=n.id
), bank AS (
 SELECT *,CASE country WHEN 'DE' THEN h5_digits(20261231,id,'bban',18) WHEN 'AT' THEN h5_digits(20261231,id,'bban',16)
 WHEN 'CH' THEN h5_digits(20261231,id,'bban',17) WHEN 'PL' THEN h5_digits(20261231,id,'bban',24) WHEN 'CZ' THEN h5_digits(20261231,id,'bban',20)
 WHEN 'IT' THEN 'A'||h5_digits(20261231,id,'bban',22) WHEN 'GB' THEN 'TEST'||h5_digits(20261231,id,'bban',14) END bban,
 row_number() OVER(PARTITION BY country,addr.city ORDER BY id) city_rank,min(id) OVER(PARTITION BY country,addr.city) switchboard_id FROM fields
)
SELECT id,base_name||' '||legal_form name,base_name,legal_form,street,house_no,addr.postal_code postal_code,addr.city city,country,h5_vat(country,id) vat,
 CASE WHEN bban IS NOT NULL THEN h5_make_iban(country,bban) END iban,
 h5_city_phone(country,addr.city,CASE WHEN city_rank<=3 THEN switchboard_id ELSE id END) phone,
 CASE country WHEN 'PL' THEN 'zakupy' WHEN 'CZ' THEN 'nakup' WHEN 'IT' THEN 'acquisti' WHEN 'US' THEN 'purchasing' WHEN 'GB' THEN 'purchasing' ELSE 'einkauf' END
 ||'@'||h5_slug(base_name)||'-'||h5_slug(addr.city)||'-'||id||'.example' email FROM bank;
COPY (SELECT split||'-'||CASE WHEN slot<=4 THEN 'near-name' ELSE 'same-name-other-city' END group_id,
 CASE WHEN slot<=4 THEN 'near-name' ELSE 'same-name-other-city' END kind,'H5V-'||sha256(id::VARCHAR) entity_id,split
 FROM h5v_curated ORDER BY split,slot) TO 'test/data/text/vendors_heldout5_hard_negatives.csv' (HEADER);

CREATE OR REPLACE TEMP TABLE h5v_vendor_observations AS
WITH versions AS (
    SELECT b.*, v.variant, CASE WHEN id=60000 AND v.variant=1 THEN 0
        WHEN id=60002 AND v.variant=1 THEN 1 ELSE h5_pick(20261231,id,'noise',v.variant,8) END noise
    FROM h5v_vendor_base b, range(CASE WHEN id<60060 THEN 2+h5_pick(20261231,id,'variants',0,3) ELSE 1 END) v(variant)
), changed AS (
    SELECT id, variant,
        CASE WHEN variant=0 THEN name
            WHEN noise=0 THEN base_name||' '||CASE legal_form WHEN 'GmbH' THEN 'Gesellschaft mit beschränkter Haftung' ELSE legal_form END
            WHEN noise=1 THEN h5_ascii_de(base_name)||' '||CASE legal_form WHEN 'GmbH' THEN 'G.m.b.H.' ELSE legal_form END
            WHEN noise=2 THEN upper(name) WHEN noise=3 THEN base_name
            WHEN noise=4 THEN list_aggregate(list_reverse(string_split(base_name,' ')), 'string_agg',' ')||' '||legal_form
            WHEN noise=5 THEN h5_typo(base_name)||' '||legal_form
            ELSE name END name,
        CASE WHEN variant=0 THEN legal_form WHEN noise=3 THEN NULL
            WHEN noise=0 AND legal_form='GmbH' THEN 'Gesellschaft mit beschränkter Haftung'
            WHEN noise=1 AND legal_form='GmbH' THEN 'G.m.b.H.' ELSE legal_form END legal_form,
        CASE WHEN variant>0 AND noise=6 THEN CASE country WHEN 'PL' THEN 'Przemysłowa'
            WHEN 'CZ' THEN 'Průmyslová' WHEN 'IT' THEN 'Via Industria' WHEN 'US' THEN 'Industrial Road'
            WHEN 'GB' THEN 'Industrial Road' ELSE 'Industriestraße' END
            WHEN variant>0 AND noise IN (0,1,4) THEN replace(replace(h5_ascii_de(street),'strasse','str.'),'Strasse','Str.')
            ELSE street END street,
        CASE WHEN variant>0 AND noise=6 THEN (house_no::VARCHAR||'b') ELSE house_no END house_no,
        postal_code, city, country,
        CASE WHEN variant>0 AND noise IN (3,5,6) THEN NULL ELSE vat END vat,
        CASE WHEN variant>0 AND noise IN (3,5,6) THEN NULL ELSE iban END iban,
        CASE WHEN variant>0 AND variant%3=1 THEN NULL WHEN variant>0 AND variant%3=2 THEN h5_city_phone(country,city,id+10000) ELSE phone END phone,
        CASE WHEN variant>0 AND noise IN (3,5,6) THEN NULL ELSE email END email
    FROM versions
)
SELECT 'H5V'||lpad(row_number() OVER (ORDER BY hash(20261231::BIGINT,id::BIGINT,'record-id',variant::BIGINT),id,variant)::VARCHAR,4,'0') record_id,
    'H5V-'||sha256(id::VARCHAR) entity_id, * EXCLUDE(id,variant) FROM changed;
COPY (SELECT * EXCLUDE(entity_id),'heldout5' split FROM h5v_vendor_observations ORDER BY record_id)
TO 'test/data/text/vendors_heldout5.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');
COPY (SELECT record_id,entity_id FROM h5v_vendor_observations ORDER BY record_id)
TO 'test/data/text/vendors_heldout5_truth.csv' (HEADER, DELIMITER ',', NULL '', NEW_LINE '\n');

