.bail on
SET threads=4;
CREATE OR REPLACE MACRO assert_ok(c,m,o:=NULL) AS CASE WHEN coalesce(c,false) THEN true ELSE error(m||'; observed='||coalesce(o::VARCHAR,'NULL')) END;
SELECT assert_ok(version()='v2.0.1','pinned DuckDB 2.0.1');
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/macros.sql
.read tools/text_fixtures/heldout5_macros.sql
CREATE OR REPLACE TEMP VIEW messy AS SELECT * FROM read_csv('test/data/text/materials_messy.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW cases AS SELECT * FROM read_csv('test/data/text/materials_cases.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW catalogue AS SELECT * FROM read_csv('test/data/text/materials_catalogue.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW gleif_pairs AS SELECT * FROM read_csv('test/data/text/gleif_de_pairs.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW prior_vendors AS SELECT v.*,t.entity_id FROM read_csv('test/data/text/vendors.csv',all_varchar=true) v JOIN read_csv('test/data/text/vendors_truth.csv',all_varchar=true) t USING(record_id);
CREATE OR REPLACE TEMP VIEW mh2 AS SELECT * FROM read_csv('test/data/text/materials_messy_heldout2.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW mc2 AS SELECT * FROM read_csv('test/data/text/materials_cases_heldout2.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW vh2 AS SELECT v.*,t.entity_id FROM read_csv('test/data/text/vendors_heldout2.csv',all_varchar=true) v JOIN read_csv('test/data/text/vendors_heldout2_truth.csv',all_varchar=true) t USING(record_id);
CREATE OR REPLACE TEMP VIEW gp2 AS SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout2.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW mh3 AS SELECT * FROM read_csv('test/data/text/materials_messy_heldout3.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW mc3 AS SELECT * FROM read_csv('test/data/text/materials_cases_heldout3.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW vh3 AS SELECT v.*,t.entity_id FROM read_csv('test/data/text/vendors_heldout3.csv',all_varchar=true) v JOIN read_csv('test/data/text/vendors_heldout3_truth.csv',all_varchar=true) t USING(record_id);
CREATE OR REPLACE TEMP VIEW gp3 AS SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout3.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW mh4 AS SELECT * FROM read_csv('test/data/text/materials_messy_heldout4.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW mc4 AS SELECT * FROM read_csv('test/data/text/materials_cases_heldout4.csv',all_varchar=true);
CREATE OR REPLACE TEMP VIEW vh4 AS SELECT v.*,t.entity_id FROM read_csv('test/data/text/vendors_heldout4.csv',all_varchar=true) v JOIN read_csv('test/data/text/vendors_heldout4_truth.csv',all_varchar=true) t USING(record_id);
CREATE OR REPLACE TEMP VIEW gp4 AS SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout4.csv',all_varchar=true);
-- Fresh matching gate: structural checks only; no model evaluation.
.read tools/text_fixtures/match_heldout2_macros.sql
CREATE TEMP VIEW mh5 AS SELECT * FROM read_csv('test/data/text/materials_messy_heldout5.csv',all_varchar=true);
CREATE TEMP VIEW mc5 AS SELECT * FROM read_csv('test/data/text/materials_cases_heldout5.csv',all_varchar=true);
CREATE TEMP VIEW vh5 AS SELECT v.*,t.entity_id FROM read_csv('test/data/text/vendors_heldout5.csv',all_varchar=true) v
 JOIN read_csv('test/data/text/vendors_heldout5_truth.csv',all_varchar=true) t USING(record_id);
CREATE TEMP VIEW vhard5 AS SELECT * FROM read_csv('test/data/text/vendors_heldout5_hard_negatives.csv');
CREATE TEMP VIEW gh5 AS SELECT * FROM read_csv('test/data/text/gleif_de_sample_heldout5.csv',all_varchar=true);
CREATE TEMP VIEW gp5 AS SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout5.csv');
CREATE TEMP VIEW gs5 AS SELECT * FROM read_json('tools/text_fixtures/sources/gleif_de_heldout5.jsonl');

.read tools/text_fixtures/check_materials_spec_heldout5.sql
.read tools/text_fixtures/check_materials_heldout5.sql
SELECT assert_ok(sha256(content)='fb6f40244ef24dcddaab2247d6ae9074443ea2705648aa4c95c46bd486905722',
 'material catalogue bytes frozen at PR 158') FROM read_blob('test/data/text/materials_catalogue.csv');
CREATE TEMP TABLE old5_request_keys AS SELECT record_id,entity_id,match_surface(description) surface
FROM (SELECT * FROM messy UNION ALL SELECT * FROM mh2 UNION ALL SELECT * FROM mh3 UNION ALL SELECT * FROM mh4);
CREATE TEMP TABLE new5_request_keys AS SELECT record_id,entity_id,match_surface(description) surface FROM mh5;
SELECT assert_ok(count(*)=0,'material request IDs and normalized query surfaces never reused',count(*))
FROM new5_request_keys h JOIN old5_request_keys o ON h.record_id=o.record_id OR h.entity_id=o.entity_id OR h.surface=o.surface;
-- All 300 target keys were used before: target novelty is impossible with this frozen catalogue.
-- entity_id here identifies a new request, NOT a novel matched catalogue entity.
SELECT assert_ok(count(*)=0,'fresh matched material targets resolve in unchanged catalogue',count(*)) FROM mh5 h
 LEFT JOIN catalogue c USING(material_no) WHERE h.material_no IS NOT NULL AND c.material_no IS NULL;
SELECT assert_ok(count(*)=0,'cross-language labels agree with exposed reference text',count(*)) FROM mh5 h
 LEFT JOIN catalogue c USING(material_no) WHERE h.cross_language::BOOLEAN IS DISTINCT FROM
 (h.material_no IS NOT NULL AND ((h.language='EN' AND c.canonical_en IS NULL) OR (h.language='DE' AND c.canonical_de IS NULL)));
SELECT assert_ok(count(*)=1740 AND count(DISTINCT record_id)=1740,'material case sidecar cardinality',count(*)) FROM mc5;
SELECT assert_ok(count(*)=0,'material sidecar covers exactly the requests',count(*)) FROM mc5 c FULL JOIN mh5 m USING(record_id)
 WHERE c.record_id IS NULL OR m.record_id IS NULL;
SELECT assert_ok(count(*)=0,'matched tuple truth agrees with original catalogue tuple truth',count(*)) FROM mc5 c JOIN mh5 m USING(record_id)
 WHERE m.material_no IS NOT NULL AND NOT EXISTS (SELECT 1 FROM cases x JOIN messy y USING(record_id)
 WHERE y.material_no=m.material_no AND (x.product_en,x.substance_en,x.dimension,x.spec)=(c.product_en,c.substance_en,c.dimension,c.spec));
SELECT assert_ok(count(*)=60 AND count(DISTINCT (product_en,substance_en,dimension,spec))=60,'60 distinct fresh missing specifications',count(*)) FROM mc5 WHERE family<>'matched';
SELECT assert_ok(count(*)=0,'missing tuples never used in any earlier split, nor present in catalogue',count(*)) FROM mc5 c JOIN (SELECT * FROM cases UNION ALL SELECT * FROM mc2 UNION ALL SELECT * FROM mc3 UNION ALL SELECT * FROM mc4) o
 USING(product_en,substance_en,dimension,spec) WHERE c.family<>'matched';
SELECT assert_ok(count(*)=0,'NULL mapping iff case is missing',count(*)) FROM mc5 c JOIN mh5 m USING(record_id)
 WHERE (m.material_no IS NULL)<>(c.family<>'matched');
SELECT assert_ok(count(*)=0,'no-match components individually familiar',count(*)) FROM mc5 c WHERE c.family<>'matched' AND (
 NOT EXISTS (SELECT 1 FROM cases o WHERE o.family='matched' AND o.product_en=c.product_en) OR
 NOT EXISTS (SELECT 1 FROM cases o WHERE o.family='matched' AND o.substance_en=c.substance_en) OR
 NOT EXISTS (SELECT 1 FROM cases o WHERE o.family='matched' AND o.dimension=c.dimension) OR
 NOT EXISTS (SELECT 1 FROM cases o WHERE o.family='matched' AND o.spec=c.spec));
SELECT assert_ok(count(*)=0,'fresh descriptions cannot have conflicting gold',count(*)) FROM
 (SELECT match_surface(description),count(DISTINCT coalesce(material_no,'<NULL>')) n FROM mh5 GROUP BY 1 HAVING n>1);

SELECT assert_ok(count(*)=400 AND count(*) FILTER(WHERE n>1)=60 AND min(n)=1 AND max(n)=4,
 '400 new vendors, exactly 15% have 1..3 additional observations',count(*)) FROM (SELECT entity_id,count(*) n FROM vh5 GROUP BY entity_id);
SELECT assert_ok(count(*)=count(DISTINCT record_id) AND bool_and(split='heldout5'),'unique vendor observation IDs',count(*)) FROM vh5;
SELECT assert_ok(count(*)=0,'vendor truth covers every record exactly',count(*)) FROM
 read_csv('test/data/text/vendors_heldout5.csv',all_varchar=true) v FULL JOIN
 read_csv('test/data/text/vendors_heldout5_truth.csv',all_varchar=true) t USING(record_id) WHERE v.record_id IS NULL OR t.entity_id IS NULL;
CREATE TEMP TABLE old5_vendor_keys AS SELECT entity_id,record_id,match_surface(h5_ascii_de(name)) surface
FROM (SELECT * FROM prior_vendors UNION ALL BY NAME SELECT * FROM vh2 UNION ALL BY NAME SELECT * FROM vh3 UNION ALL BY NAME SELECT * FROM vh4);
CREATE TEMP TABLE new5_vendor_keys AS SELECT entity_id,record_id,match_surface(h5_ascii_de(name)) surface FROM vh5;
SELECT assert_ok(count(*)=0,'vendor entities, record IDs and normalized company-name surfaces disjoint',count(*))
FROM new5_vendor_keys h JOIN old5_vendor_keys o ON h.entity_id=o.entity_id OR h.record_id=o.record_id OR h.surface=o.surface;
SELECT assert_ok(count(DISTINCT country)=8 AND count(*) FILTER(WHERE country='DE')/count(*)::DOUBLE BETWEEN .55 AND .75,'fresh vendor country mix',count(*)) FROM vh5;
SELECT assert_ok(count(*)=2 AND min(n)>=2,'fresh near-name and same-name hard-negative groups',count(*)) FROM (SELECT kind,count(*) n FROM vhard5 GROUP BY kind);
SELECT assert_ok(count(*)=0,'fresh hard-negative entity keys and splits resolve',count(*)) FROM vhard5 h
 ANTI JOIN vh5 v USING(entity_id,split);
SELECT assert_ok(count(*)>0,'fresh same-name negatives have different cities',count(*)) FROM vhard5 x JOIN vhard5 y USING(group_id)
 JOIN vh5 a ON a.entity_id=x.entity_id JOIN vh5 b ON b.entity_id=y.entity_id
 WHERE x.kind='same-name-other-city' AND a.entity_id<b.entity_id AND a.name=b.name AND a.city<>b.city;
SELECT assert_ok(count(*)>0,'fresh near-name negatives include Pumpen versus Pumpenbau in same city',count(*)) FROM vhard5 x JOIN vhard5 y USING(group_id)
 JOIN vh5 a ON a.entity_id=x.entity_id JOIN vh5 b ON b.entity_id=y.entity_id
 WHERE x.kind='near-name' AND a.entity_id<>b.entity_id AND contains(a.name,' Pumpen ') AND contains(b.name,' Pumpenbau ') AND a.city=b.city;
SELECT assert_ok(count(*)=0,'fresh unplanned same-name/city collisions absent',count(*)) FROM vh5 a JOIN vh5 b
 ON a.entity_id<b.entity_id AND a.name=b.name AND a.city=b.city WHERE NOT EXISTS
 (SELECT 1 FROM vhard5 x JOIN vhard5 y USING(group_id) WHERE x.entity_id=a.entity_id AND y.entity_id=b.entity_id);
SELECT assert_ok(count(*)=0,'fresh mailboxes unique across companies and reserved',count(*)) FROM
 (SELECT email,count(DISTINCT entity_id) n FROM vh5 WHERE email IS NOT NULL GROUP BY email HAVING n>1 OR NOT ends_with(email,'.example'));
SELECT assert_ok(count(*)=0,'fresh IBAN lengths and checksums',count(*)) FROM vh5 WHERE iban IS NOT NULL AND
 (left(iban,2)<>country OR h5_mod97(h5_iban_numeric(substring(iban,5)||left(iban,4)))<>1 OR strlen(iban)<>
 CASE country WHEN 'DE' THEN 22 WHEN 'AT' THEN 20 WHEN 'CH' THEN 21 WHEN 'PL' THEN 28 WHEN 'CZ' THEN 24 WHEN 'IT' THEN 27 WHEN 'GB' THEN 22 END);
SELECT assert_ok(count(*)=0,'fresh DE VAT checksum',count(*)) FROM vh5 WHERE country='DE' AND vat IS NOT NULL AND
 (NOT regexp_full_match(vat,'DE[1-9][0-9]{8}') OR right(vat,1)::INTEGER<>h5_de_vat_digit(substring(vat,3,8)));

SELECT assert_ok(count(*)=1000 AND count(DISTINCT lei)=1000 AND bool_and(split='heldout5'),'1000 fresh GLEIF references',count(*)) FROM gh5;
SELECT assert_ok(count(*)=0,'GLEIF entities disjoint from all four earlier sources',count(*)) FROM gs5 JOIN read_json(['tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl','tools/text_fixtures/sources/gleif_de_heldout3.jsonl','tools/text_fixtures/sources/gleif_de_heldout4.jsonl']) USING(lei);
SELECT assert_ok(count(*)=1000 AND count(DISTINCT lei)=1000,'fresh source entity cardinality',count(*)) FROM gs5;
CREATE TEMP VIEW prior5_gleif_names AS SELECT match_surface(legal_name) surface FROM read_json(['tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl','tools/text_fixtures/sources/gleif_de_heldout3.jsonl','tools/text_fixtures/sources/gleif_de_heldout4.jsonl'])
 UNION SELECT match_surface(a.name) FROM read_json(['tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl','tools/text_fixtures/sources/gleif_de_heldout3.jsonl','tools/text_fixtures/sources/gleif_de_heldout4.jsonl']),unnest(other_names) u(a);
CREATE TEMP VIEW new5_gleif_names AS SELECT lei,match_surface(legal_name) surface FROM gs5
 UNION SELECT lei,match_surface(a.name) FROM gs5,unnest(other_names) u(a);
SELECT assert_ok(count(*)=0,'GLEIF legal and alias surfaces disjoint after NFC/case/punctuation normalization',count(*)) FROM new5_gleif_names JOIN prior5_gleif_names USING(surface);
SELECT assert_ok(count(*)=0,'new GLEIF sample is DE corporate allowlist',count(*)) FROM gs5 WHERE country<>'DE' OR category<>'GENERAL' OR legal_form NOT IN ('2HBR','6QQB');
SELECT assert_ok(count(*)=0,'GLEIF reference fields exactly replay source without aliases',count(*)) FROM
 (SELECT lei,legal_name,legal_address,city,postal_code FROM gs5 EXCEPT SELECT lei,legal_name,legal_address,city,postal_code FROM gh5);
SELECT assert_ok(list_sort(list(column_name))=list_sort(['lei','legal_name','legal_address','city','postal_code','split']),'fresh GLEIF reference schema excludes aliases',list(column_name)) FROM (DESCRIBE gh5);
SELECT assert_ok(count(*)=count(DISTINCT pair_id) AND count(*) FILTER(WHERE is_match)*2=count(*)
 AND count(*) FILTER(WHERE pair_kind='alias')>0 AND count(*) FILTER(WHERE pair_kind='rename')>0 AND bool_and(split='heldout5'),
 'unique balanced GLEIF pairs with aliases and renames',count(*)) FROM gp5;
SELECT assert_ok(count(*) FILTER(WHERE pair_kind='alias')>=60,
 'at least 60 GLEIF alias positives',count(*)) FROM gp5;
SELECT assert_ok(count(*)=count(DISTINCT (lei,other_lei,variant_name,name_type)),'no duplicate GLEIF pair observations',count(*)) FROM gp5;
SELECT assert_ok(count(*)=0,'fresh GLEIF pair IDs disjoint',count(*)) FROM gp5 JOIN (SELECT pair_id FROM gleif_pairs UNION ALL SELECT pair_id FROM gp2 UNION ALL SELECT pair_id FROM gp3 UNION ALL SELECT pair_id FROM gp4) USING(pair_id);
SELECT assert_ok(count(*)=0,'both GLEIF pair endpoints resolve to fresh reference',count(*)) FROM gp5 p
 LEFT JOIN gh5 a ON a.lei=p.lei LEFT JOIN gh5 b ON b.lei=p.other_lei WHERE a.lei IS NULL OR b.lei IS NULL OR p.legal_name<>a.legal_name;
SELECT assert_ok(count(*)=0,'positive pairs exactly cover distinct source aliases',count(*)) FROM
 (SELECT DISTINCT lei,a.name variant_name,a.type name_type FROM gs5,unnest(other_names) u(a) WHERE a.name<>legal_name) e
 FULL JOIN (SELECT * FROM gp5 WHERE is_match) p USING(lei,variant_name,name_type) WHERE e.lei IS NULL OR p.lei IS NULL OR p.lei<>p.other_lei;
SELECT assert_ok(count(*)=0,'GLEIF labels reflect source name types only',count(*)) FROM gp5 WHERE
 pair_kind<>CASE WHEN NOT is_match THEN 'negative' WHEN name_type='PREVIOUS_LEGAL_NAME' THEN 'rename' ELSE 'alias' END
 OR is_rename<>(is_match AND name_type='PREVIOUS_LEGAL_NAME') OR token_overlap IS NOT NULL;
SELECT assert_ok(count(*)=0,'negative pairs have different LEIs and no shared legal/alias surfaces',count(*)) FROM gp5 p WHERE NOT is_match AND
 (lei=other_lei OR EXISTS (SELECT 1 FROM new5_gleif_names a JOIN new5_gleif_names b USING(surface) WHERE a.lei=p.lei AND b.lei=p.other_lei));
SELECT assert_ok(count(*)=0,'negative names resolve and share city or legal form',count(*)) FROM gp5 p JOIN gs5 a ON a.lei=p.lei
 JOIN gs5 b ON b.lei=p.other_lei WHERE NOT is_match AND (p.variant_name<>b.legal_name OR (a.city<>b.city AND a.legal_form<>b.legal_form));
SELECT assert_ok(count(*)=0,'fresh labels and audit fields never model inputs',count(*)) FROM read_csv('test/data/text/columns.csv')
 WHERE role='input' AND ("column" IN ('pair_kind','token_overlap') OR file IN ('materials_cases_heldout5.csv','vendors_heldout5_hard_negatives.csv'));

-- Authored wording is checked against every previous request surface.
CREATE TEMP TABLE h5_phrases AS SELECT unnest([
 'Für den kommenden Einsatz','geforderte Norm','bestehend aus','Anforderung aus Werkstatt',
 'angegebener Werkstoff','Maßvorgabe','Ausführungsnorm','Zum Austausch bitte anfordern',
 'Requested for planned replacement','specified requirement','manufactured using','Maintenance requisition',
 'required material','quoted dimensions','reference specification','Order for scheduled replacement',
 'im Wareneingang zuordnen','Datenblatt zum Abgleich','Abholung nach Freigabe',
 'note on dispatch paperwork','confirm catalogue details','reserve for maintenance team',
 'Bestellmenge','order quantity','Belegposition','document position','Bedarfsdatum','requisition date']) phrase;
SELECT assert_ok(count(*)=0,'heldout5 authored template and suffix phrases absent from all earlier requests',count(*))
FROM h5_phrases JOIN (SELECT description FROM messy UNION ALL SELECT description FROM mh2 UNION ALL SELECT description FROM mh3 UNION ALL SELECT description FROM mh4) old
ON contains(match_surface(old.description),match_surface(phrase));
SELECT assert_ok(count(*)=0,'every heldout5 description uses fresh authored wording',count(*)) FROM mh5
WHERE NOT EXISTS (SELECT 1 FROM h5_phrases WHERE contains(match_surface(description),match_surface(phrase)));
SELECT assert_ok(count(*)=0,'heldout5 vendor roots absent from earlier authored roots',count(*))
FROM read_csv('tools/text_fixtures/vocab/heldout5_vendor_roots.csv') n
JOIN read_csv(['tools/text_fixtures/vocab/heldout3_vendor_roots.csv','tools/text_fixtures/vocab/heldout4_vendor_roots.csv']) o ON match_surface(h5_ascii_de(n.word))=match_surface(h5_ascii_de(o.word));
.read tools/text_fixtures/materials_noise_audit_heldout5.sql
SELECT assert_ok(count(*)=5280 AND count(*) FILTER(WHERE split='heldout5')=1740,
 'noise audit reconstructs every material request',count(*)) FROM material_noise_rows;
SELECT assert_ok(count(*)=0,'typo selectors agree with visible product corruption',count(*)) FROM material_noise_rows
WHERE typo_selected AND CASE WHEN batch='heldout5' THEN h5_typo(product) ELSE typo(product) END<>product AND NOT actual_typo;
-- Bounds fixed before measuring heldout5: same 4-way selectors, <=5 percentage
-- points difference in typo/non-product-first rates, <=3 tokens mean-length shift.
SELECT assert_ok(abs(n.mean_tokens-o.mean_tokens)<=3 AND abs(n.typo_selected_share-o.typo_selected_share)<=.05
 AND abs(n.actual_typo_share-o.actual_typo_share)<=.05 AND abs(n.non_product_first_share-o.non_product_first_share)<=.05
 AND n.reordered_fields_share=o.reordered_fields_share,
 'heldout5 preserves heldout4 construction noise strength in each group',struct_pack(new:=n,previous:=o))
FROM material_noise_summary n,material_noise_summary o WHERE n.split='heldout5' AND n.audit_group=o.audit_group AND o.split='heldout4';
SELECT assert_ok(count(*)=32 AND min(n)>0,'all four noise and layout choices occur in every matched cohort',count(*)) FROM (
 SELECT language,cross_language,'noise' selector,noise choice,count(*) n FROM material_noise_rows WHERE split='heldout5' AND audit_group='original' AND material_no IS NOT NULL GROUP BY ALL
 UNION ALL SELECT language,cross_language,'layout',layout,count(*) n FROM material_noise_rows WHERE split='heldout5' AND audit_group='original' AND material_no IS NOT NULL GROUP BY ALL);

WITH expected AS (SELECT replace(file,'heldout4','heldout5') file,"column",role FROM read_csv('test/data/text/columns.csv') WHERE contains(file,'heldout4')),
 actual AS (SELECT * FROM read_csv('test/data/text/columns.csv') WHERE contains(file,'heldout5'))
SELECT assert_ok(count(*)=0,'heldout5 schemas and column roles exactly mirror heldout4',count(*))
FROM actual a FULL JOIN expected e USING(file,"column") WHERE a.role IS DISTINCT FROM e.role;
SELECT assert_ok(count(*)=0,'all authored heldout5 phrases are exercised',count(*)) FROM h5_phrases
WHERE NOT EXISTS (SELECT 1 FROM mh5 WHERE contains(match_surface(description),match_surface(phrase)));

.read tools/text_fixtures/gleif_heldout5_queries.sql
SELECT assert_ok(count(*)=1 AND bool_and(fetch_date='2026-12-15' AND golden_copy='2026-12-15 00:00:00+00'
 AND license='CC0-1.0' AND source='https://api.gleif.org/api/v1/lei-records'
 AND query_urls=getvariable('gleif_heldout5_query') AND len(query_urls)=144
 AND snapshot_sha256='060dfb63f99037fbda253d2b22f4c4b352c837f4f6ff9f3c33d428e15596fae1'), 'pinned GLEIF retrieval provenance',count(*))
FROM read_json('tools/text_fixtures/sources/gleif_heldout5_provenance.json');
SELECT assert_ok(sha256(content)='060dfb63f99037fbda253d2b22f4c4b352c837f4f6ff9f3c33d428e15596fae1','pinned GLEIF projected source hash')
FROM read_blob('tools/text_fixtures/sources/gleif_de_heldout5.jsonl');
SELECT assert_ok(count(*)=53 AND max(size)<=2000000 AND min(size)>0,
 '53 nonempty payload files, each <= 2 MB',count(*)) FROM read_blob(['test/data/text/*.csv','test/data/text/*.jsonl']);
SELECT assert_ok(count(*)=2 AND max(size)<=2000000 AND min(size)>0,
 'new GLEIF source files each <= 2 MB',count(*)) FROM read_blob('tools/text_fixtures/sources/*heldout5*');
-- Structural shortcut guards, deliberately without predictions or F1 scores.
SELECT assert_ok(EXISTS (SELECT 1 FROM vh5 WHERE phone IS NOT NULL GROUP BY phone HAVING count(DISTINCT entity_id)>1),
 'vendor switchboards are shared across distinct companies');
SELECT assert_ok(EXISTS (SELECT 1 FROM vh5 GROUP BY entity_id HAVING count(*)>1
 AND (count(DISTINCT phone)>1 OR count(phone)<count(*))),
 'duplicate vendor observations contain changed or missing phones');
SELECT assert_ok(count(*) FILTER(WHERE record_id[4:]::INTEGER=material_no[5:]::INTEGER)<10,
 'request IDs do not encode catalogue keys') FROM mh5 WHERE material_no IS NOT NULL;
WITH originals AS (SELECT * FROM material_noise_rows WHERE split='heldout5' AND audit_group='original'),
 choices AS (SELECT language,material_no IS NULL no_match,'noise' selector,noise choice FROM originals
 UNION ALL SELECT language,material_no IS NULL,'layout',layout FROM originals
 UNION ALL SELECT language,material_no IS NULL,'suffix',suffix FROM originals)
SELECT assert_ok(count(*)=12 AND bool_and(n=4),'matched and no-match rows use all four noise/layout/suffix choices in each language',count(*))
FROM (SELECT language,no_match,selector,count(DISTINCT choice) n FROM choices GROUP BY ALL);
WITH actual AS (SELECT replace(filename,'heldout5','heldout4') old_filename,split_part(content,chr(10),1) header
 FROM read_text('test/data/text/*heldout5*.csv')),
 expected AS (SELECT filename old_filename,split_part(content,chr(10),1) header FROM read_text('test/data/text/*heldout4*.csv'))
SELECT assert_ok(count(*)=8 AND bool_and(a.header=e.header),'all eight heldout5 CSV schemas exactly mirror heldout4',count(*))
FROM actual a FULL JOIN expected e USING(old_filename);
SELECT 'All heldout5 structural assertions passed; no scores computed' status;
