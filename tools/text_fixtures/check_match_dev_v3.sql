.bail on
SET threads=4;
CREATE OR REPLACE MACRO demand(c,m) AS CASE WHEN coalesce(c,false) THEN true ELSE error(m) END;
SELECT demand(version()='v2.0.1','DuckDB 2.0.1 required');
CREATE TEMP TABLE customers AS SELECT * FROM read_csv('test/data/text/match_dev_v3/customers.csv',all_varchar=true);
CREATE TEMP TABLE truth AS SELECT * FROM read_csv('test/data/text/match_dev_v3/customers_truth.csv',all_varchar=true);
CREATE TEMP TABLE pairs AS SELECT * FROM read_csv('test/data/text/match_dev_v3/customer_pairs.csv');
SELECT demand(count(*)=1500 AND count(DISTINCT record_id)=1500,'1500 unique customer records') FROM customers;
SELECT demand(count(*)=1100 AND count(*) FILTER(WHERE n=2)=400 AND max(n)=2,'400 duplicate clusters and 700 singletons') FROM (SELECT entity_id,count(*) n FROM truth GROUP BY entity_id);
SELECT demand(count(*)=0,'complete one-to-one customer truth') FROM customers c FULL JOIN truth t USING(record_id) WHERE c.record_id IS NULL OR t.entity_id IS NULL;
SELECT demand(count(*)=1600 AND count(*) FILTER(WHERE is_match)=400 AND count(DISTINCT (left_id,right_id))=1600,'400 positive and 1200 unique negative candidate pairs') FROM pairs;
SELECT demand(count(*)=0,'candidate gold resolves to cluster membership') FROM pairs p LEFT JOIN truth a ON p.left_id=a.record_id LEFT JOIN truth b ON p.right_id=b.record_id WHERE a.entity_id IS NULL OR b.entity_id IS NULL OR p.is_match<>(a.entity_id=b.entity_id) OR p.left_id>=p.right_id;
SELECT demand(count(*) FILTER(WHERE phone IS NULL)=450 AND count(*) FILTER(WHERE email IS NULL)=300 AND count(*) FILTER(WHERE unit IS NULL)=900,'exact missing phone/email/unit rates') FROM customers;
SELECT demand(count(*) FILTER(WHERE regexp_full_match(phone,'\+[1-9][0-9]{6,14}'))>=300 AND count(*) FILTER(WHERE starts_with(phone,'0'))>=300,'strict E.164 and national phone formats both exercised') FROM customers;
SELECT demand(count(*)=0,'reserved emails only') FROM customers WHERE email IS NOT NULL AND NOT ends_with(email,'.example');
SELECT demand(count(*)=0,'fresh entity IDs disjoint from prior vendor/customer entities') FROM truth JOIN
 (SELECT entity_id FROM read_csv('test/data/text/vendors*_truth.csv',union_by_name=true,all_varchar=true) UNION SELECT entity_id FROM read_csv('test/data/text/customers_mixed.csv',all_varchar=true)) old USING(entity_id);
SELECT demand(count(*)=0,'fresh record IDs disjoint from every earlier vendor split') FROM customers JOIN read_csv('test/data/text/vendors*.csv',union_by_name=true,all_varchar=true) old USING(record_id);
SELECT demand(count(*)=0,'all development rows marked as practice') FROM customers WHERE split<>'development_v3';
SELECT demand(count(*)=4 AND min(n)=25,'25 curated negatives for each hard type') FROM (SELECT difficulty,count(*) n FROM pairs WHERE difficulty IN ('same_name_different_person','same_address_different_unit','family_members','lookalike_company') GROUP BY difficulty);
CREATE TEMP TABLE cases AS SELECT * FROM read_csv('test/data/text/match_dev_v3/customer_cases.csv');
CREATE TEMP TABLE entities AS SELECT * FROM read_csv('test/data/text/match_dev_v3/customer_entities.csv',all_varchar=true);
CREATE TEMP TABLE names AS SELECT * FROM read_csv('test/data/text/match_dev_v3/person_pairs.csv');
CREATE TEMP TABLE addresses AS SELECT * FROM read_csv('test/data/text/match_dev_v3/address_pairs.csv');
SELECT demand(count(*)=1500 AND count(DISTINCT record_id)=1500,'one construction audit per observation') FROM cases;
SELECT demand(count(*)=1100 AND count(DISTINCT entity_id)=1100 AND bool_and(generation_seed='202612160301'),'complete source-row exclusion registry') FROM entities;
SELECT demand(count(*)=0,'all source rows and entity IDs resolve') FROM cases c LEFT JOIN entities e USING(entity_id) WHERE e.entity_id IS NULL OR c.source_row::VARCHAR<>e.source_row;
SELECT demand(count(*)=0,'name pairs preserve underlying person gold and exact source text') FROM names p
 JOIN customers a ON a.record_id=p.left_id JOIN customers b ON b.record_id=p.right_id
 JOIN truth x ON x.record_id=p.left_id JOIN truth y ON y.record_id=p.right_id
 WHERE p.left_text<>a.person OR p.right_text<>b.person OR p.is_match<>(x.entity_id=y.entity_id);
SELECT demand(count(*)=1600 AND count(*) FILTER(WHERE is_match)>=200,'at least 200 person-name positives') FROM names;
SELECT demand(count(*)=1600 AND count(*) FILTER(WHERE is_match)>=200,'at least 200 address positives') FROM addresses;
SELECT demand(count(*)=0,'address gold is location membership, not person membership') FROM addresses p
 JOIN cases a ON a.record_id=p.left_id JOIN cases b ON b.record_id=p.right_id WHERE p.is_match<>(a.address_entity_id=b.address_entity_id);
SELECT demand(count(*)>=25,'shared-household address positives are retained') FROM addresses WHERE difficulty='shared_household' AND is_match;
SELECT demand(count(*)=25,'different apartments are explicit address negatives') FROM addresses WHERE difficulty='same_address_different_unit' AND NOT is_match;
SELECT demand(count(*)=25,'canonical same-name people have different addresses') FROM pairs p JOIN customers a ON p.left_id=a.record_id JOIN customers b ON p.right_id=b.record_id
 WHERE p.difficulty='same_name_different_person' AND a.person=b.person AND (a.street<>b.street OR a.postal_code<>b.postal_code);
SELECT demand(count(*)=25,'apartment challenge has shared street and different visible units') FROM pairs p JOIN customers a ON p.left_id=a.record_id JOIN customers b ON p.right_id=b.record_id
 WHERE p.difficulty='same_address_different_unit' AND a.street=b.street AND a.postal_code=b.postal_code AND a.unit<>b.unit;
SELECT demand(count(*) BETWEEN 1 AND 100,'minority of true duplicates have observed changed email') FROM pairs p JOIN customers a ON p.left_id=a.record_id JOIN customers b ON p.right_id=b.record_id
 WHERE p.is_match AND a.email IS NOT NULL AND b.email IS NOT NULL AND a.email<>b.email;
SELECT demand(count(DISTINCT language)=2 AND count(DISTINCT country)=2,'EN/DE customer coverage') FROM customers;
SELECT demand(list_sort(list(column_name))=list_sort(['record_id','person','company','street','unit','postal_code','city','country','email','phone','vat','iban','split','language']), 'customer loader schema') FROM (DESCRIBE customers);
SELECT demand(list_sort(list(column_name))=list_sort(['pair_id','left_id','right_id','is_match','difficulty','split']), 'candidate-pair loader schema') FROM (DESCRIBE pairs);
SELECT demand(list_sort(list(column_name))=list_sort(['pair_id','left_id','right_id','left_text','right_text','is_match','difficulty','split']), 'name-pair loader schema') FROM (DESCRIBE names);
SELECT demand(list_sort(list(column_name))=list_sort(['pair_id','left_id','right_id','left_text','right_text','is_match','difficulty','split']), 'address-pair loader schema') FROM (DESCRIBE addresses);
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/dev_v3_macros.sql
SELECT demand(count(*)=0,'IBAN syntax and mod97 checksums') FROM customers WHERE iban IS NOT NULL AND mod97(iban_numeric(substring(iban,5)||left(iban,4)))<>1;
SELECT demand(count(*)=0,'DE VAT checksum and B2B scope') FROM customers WHERE vat IS NOT NULL AND (company IS NULL OR (country='DE' AND right(vat,1)::INTEGER<>de_vat_digit(substring(vat,3,8))));
SELECT demand(count(*)=0,'all payloads nonempty and <=2 MB') FROM read_blob('test/data/text/match_dev_v3/*.csv') WHERE size=0 OR size>2000000;
CREATE TEMP TABLE companies AS SELECT * FROM read_csv('test/data/text/match_dev_v3/company_pairs.csv');
CREATE TEMP TABLE links AS SELECT * FROM read_csv('test/data/text/match_dev_v3/company_link_truth.csv');
CREATE TEMP TABLE company_cases AS SELECT * FROM read_csv('test/data/text/match_dev_v3/company_difficulty.csv');
CREATE TEMP TABLE source_entities AS SELECT * FROM read_json('tools/text_fixtures/sources/match_dev_v3/gleif_candidates.jsonl');
SELECT demand(count(*)>=60,'at least 60 visible-link alias positives') FROM companies JOIN links USING(pair_id) WHERE is_match AND link_class='visible_link';
SELECT demand(count(*)>0,'no-visible-link aliases separately labelled') FROM companies JOIN links USING(pair_id) WHERE is_match AND link_class='no_visible_link';
SELECT demand(count(*)=1032 AND count(DISTINCT pair_id)=1032 AND count(*) FILTER(WHERE is_match)=258,'258 source aliases and 774 negative company pairs') FROM companies;
SELECT demand(count(*)=0,'all source alias pairs represented exactly, no previous-name substitution') FROM
 (SELECT DISTINCT lei,a.name variant_name,a.type name_type FROM source_entities,unnest(other_names) u(a) WHERE a.name<>legal_name AND a.type<>'PREVIOUS_LEGAL_NAME') s
 FULL JOIN (SELECT * FROM companies WHERE is_match) c USING(lei,variant_name,name_type)
 WHERE s.lei IS NULL OR c.lei IS NULL OR c.lei<>c.other_lei OR c.pair_kind<>'alias' OR c.is_rename;
SELECT demand(count(*)=0,'company endpoints resolve with exact source strings') FROM companies c
 LEFT JOIN source_entities a ON c.lei=a.lei LEFT JOIN source_entities b ON c.other_lei=b.lei
 WHERE a.lei IS NULL OR b.lei IS NULL OR c.legal_name<>a.legal_name OR (NOT c.is_match AND (c.lei=c.other_lei OR c.variant_name<>b.legal_name OR c.name_type<>'SAMPLED_NEGATIVE'));
SELECT demand(count(*)=0,'all fresh GLEIF entities disjoint from every earlier source') FROM source_entities JOIN read_json([
 'tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl',
 'tools/text_fixtures/sources/gleif_de_heldout3.jsonl','tools/text_fixtures/sources/gleif_de_heldout4.jsonl',
 'tools/text_fixtures/sources/gleif_de_heldout5.jsonl']) old USING(lei);
SELECT demand(count(*)=3 AND min(n)=100,'100 negative pairs for each requested sector word') FROM
 (SELECT difficulty,count(*) n FROM company_cases JOIN companies USING(pair_id)
 WHERE difficulty LIKE 'sector_%' AND NOT is_match GROUP BY difficulty);
SELECT demand(count(*)=0,'hard-negative labels match shared literal sector words') FROM company_cases JOIN companies USING(pair_id)
 WHERE difficulty LIKE 'sector_%' AND (NOT contains(lower(legal_name),substring(difficulty,8)) OR NOT contains(lower(variant_name),substring(difficulty,8)) OR is_match);
SELECT demand(count(*)=0,'one frozen-rule label per company pair') FROM companies c FULL JOIN links l USING(pair_id)
 WHERE c.pair_id IS NULL OR l.pair_id IS NULL OR l.rule_version<>'round6-v1' OR l.link_class NOT IN ('visible_link','no_visible_link');
SELECT demand(count(*)=0,'all new company data marked practice and no overlap score supplied') FROM companies WHERE split<>'development_v3' OR token_overlap IS NOT NULL;
SELECT demand(split_part(a.content,chr(10),1)=split_part(b.content,chr(10),1),'GLEIF pair schema exactly matches heldout5')
 FROM read_text('test/data/text/match_dev_v3/company_pairs.csv') a,read_text('test/data/text/gleif_de_pairs_heldout5.csv') b;
SELECT demand(split_part(a.content,chr(10),1)=split_part(b.content,chr(10),1),'GLEIF reference schema exactly matches heldout5')
 FROM read_text('test/data/text/match_dev_v3/company_reference.csv') a,read_text('test/data/text/gleif_de_sample_heldout5.csv') b;
SELECT demand(count(*)=6447 AND count(DISTINCT (entity_domain,entity_id))=6447,'all 1100 customers, 1074 addresses and 4273 GLEIF source entities reserved for heldout6') FROM read_csv('test/data/text/match_dev_v3/exclusions.csv') WHERE entity_domain IN ('customer','address','gleif');
SELECT demand(count(*)=0,'exclusion ledger exactly covers source LEIs') FROM source_entities s FULL JOIN
 (SELECT * FROM read_csv('test/data/text/match_dev_v3/exclusions.csv') WHERE entity_domain='gleif') e ON s.lei=e.entity_id
 WHERE s.lei IS NULL OR e.entity_id IS NULL;
SELECT demand(count(*)=0,'all source files <=2 MB') FROM read_blob('tools/text_fixtures/sources/match_dev_v3/*') WHERE size>2000000;
SELECT demand(sha256(content)='7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511','frozen visible-link rule is byte-identical') FROM read_blob('tools/text_fixtures/frozen_alias_rule.py');
SELECT demand(license='CC0-1.0' AND fetch_date='2026-12-16' AND golden_copy='2026-12-16 00:00:00+00'
 AND len(query_urls)=23 AND snapshot_sha256=sha256(content),'pinned GLEIF provenance and source hash')
 FROM read_json('tools/text_fixtures/sources/match_dev_v3/gleif_provenance.json'),read_blob('tools/text_fixtures/sources/match_dev_v3/gleif_candidates.jsonl');
SELECT 'Development v3 structural checks passed; also run classify_aliases_dev_v3.py --check' status;

SELECT demand(count(*)=0,'address exclusion ledger exactly covers canonical locations') FROM
 (SELECT DISTINCT address_entity_id FROM entities) a FULL JOIN
 (SELECT * FROM read_csv('test/data/text/match_dev_v3/exclusions.csv') WHERE entity_domain='address') e ON a.address_entity_id=e.entity_id
 WHERE a.address_entity_id IS NULL OR e.entity_id IS NULL;

.read tools/text_fixtures/check_materials_dev_v3.sql
.read tools/text_fixtures/check_vendors_en_dev_v3.sql
.read tools/text_fixtures/check_product_kind_dev_v3.sql
