-- Fresh matching gate: structural/shortcut checks only; no model evaluation.
.read tools/text_fixtures/match_heldout2_macros.sql
CREATE TEMP VIEW mh3 AS SELECT * FROM read_csv('test/data/text/materials_messy_heldout3.csv',all_varchar=true);
CREATE TEMP VIEW mc3 AS SELECT * FROM read_csv('test/data/text/materials_cases_heldout3.csv',all_varchar=true);
CREATE TEMP VIEW vh3 AS SELECT v.*,t.entity_id FROM read_csv('test/data/text/vendors_heldout3.csv',all_varchar=true) v
 JOIN read_csv('test/data/text/vendors_heldout3_truth.csv',all_varchar=true) t USING(record_id);
CREATE TEMP VIEW vhard3 AS SELECT * FROM read_csv('test/data/text/vendors_heldout3_hard_negatives.csv');
CREATE TEMP VIEW gh3 AS SELECT * FROM read_csv('test/data/text/gleif_de_sample_heldout3.csv',all_varchar=true);
CREATE TEMP VIEW gp3 AS SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout3.csv');
CREATE TEMP VIEW gs3 AS SELECT * FROM read_json('tools/text_fixtures/sources/gleif_de_heldout3.jsonl');

SELECT assert_ok(count(*)=600 AND count(DISTINCT record_id)=600 AND count(DISTINCT entity_id)=600
 AND bool_and(split='heldout3'),'fresh material requests',count(*)) FROM mh3;
SELECT assert_ok(count(*) FILTER(WHERE material_no IS NULL)=60 AND count(*) FILTER(WHERE cross_language::BOOLEAN)=162
 AND count(*) FILTER(WHERE language='EN')=290,'material language/null/cross-language proportions match original 600 rows',count(*)) FROM mh3;
SELECT assert_ok(count(*)=0,'exact original joint language/match/cross-language proportions',count(*)) FROM
 (SELECT language,material_no IS NULL no_match,cross_language,count(*) n FROM mh3 GROUP BY ALL) h FULL JOIN
 (SELECT language,material_no IS NULL no_match,cross_language,count(*) n FROM messy GROUP BY ALL) o
 USING(language,no_match,cross_language) WHERE h.n IS DISTINCT FROM o.n;
SELECT assert_ok(count(*) FILTER(WHERE language='DE' AND cross_language::BOOLEAN)>=90,
 'DE to EN cohort has a usable denominator',count(*) FILTER(WHERE language='DE' AND cross_language::BOOLEAN)) FROM mh3;
SELECT assert_ok(sha256(content)='fb6f40244ef24dcddaab2247d6ae9074443ea2705648aa4c95c46bd486905722',
 'material catalogue bytes frozen at PR 158') FROM read_blob('test/data/text/materials_catalogue.csv');
SELECT assert_ok(count(*)=0,'material request IDs and normalized query surfaces never reused',count(*)) FROM mh3 h JOIN (SELECT * FROM messy UNION ALL SELECT * FROM mh2) o
 ON h.record_id=o.record_id OR h.entity_id=o.entity_id OR match_surface(h.description)=match_surface(o.description);
-- All 300 target keys were used before: target novelty is impossible with this frozen catalogue.
-- entity_id here identifies a new request, NOT a novel matched catalogue entity.
SELECT assert_ok(count(*)=0,'fresh matched material targets resolve in unchanged catalogue',count(*)) FROM mh3 h
 LEFT JOIN catalogue c USING(material_no) WHERE h.material_no IS NOT NULL AND c.material_no IS NULL;
SELECT assert_ok(count(*)=0,'cross-language labels agree with exposed reference text',count(*)) FROM mh3 h
 LEFT JOIN catalogue c USING(material_no) WHERE h.cross_language::BOOLEAN IS DISTINCT FROM
 (h.material_no IS NOT NULL AND ((h.language='EN' AND c.canonical_en IS NULL) OR (h.language='DE' AND c.canonical_de IS NULL)));
SELECT assert_ok(count(*)=600 AND count(DISTINCT record_id)=600,'material case sidecar cardinality',count(*)) FROM mc3;
SELECT assert_ok(count(*)=0,'material sidecar covers exactly the requests',count(*)) FROM mc3 c FULL JOIN mh3 m USING(record_id)
 WHERE c.record_id IS NULL OR m.record_id IS NULL;
SELECT assert_ok(count(*)=0,'matched tuple truth agrees with original catalogue tuple truth',count(*)) FROM mc3 c JOIN mh3 m USING(record_id)
 WHERE m.material_no IS NOT NULL AND NOT EXISTS (SELECT 1 FROM cases x JOIN messy y USING(record_id)
 WHERE y.material_no=m.material_no AND (x.product_en,x.substance_en,x.dimension,x.spec)=(c.product_en,c.substance_en,c.dimension,c.spec));
SELECT assert_ok(count(*)=60 AND count(DISTINCT (product_en,substance_en,dimension,spec))=60,'60 distinct fresh missing specifications',count(*)) FROM mc3 WHERE family<>'matched';
SELECT assert_ok(count(*)=0,'missing tuples never used in any earlier split, nor present in catalogue',count(*)) FROM mc3 c JOIN (SELECT * FROM cases UNION ALL SELECT * FROM mc2) o
 USING(product_en,substance_en,dimension,spec) WHERE c.family<>'matched';
SELECT assert_ok(count(*)=0,'NULL mapping iff case is missing',count(*)) FROM mc3 c JOIN mh3 m USING(record_id)
 WHERE (m.material_no IS NULL)<>(c.family<>'matched');
SELECT assert_ok(count(*)=0,'no-match components individually familiar',count(*)) FROM mc3 c WHERE c.family<>'matched' AND (
 NOT EXISTS (SELECT 1 FROM cases o WHERE o.family='matched' AND o.product_en=c.product_en) OR
 NOT EXISTS (SELECT 1 FROM cases o WHERE o.family='matched' AND o.substance_en=c.substance_en) OR
 NOT EXISTS (SELECT 1 FROM cases o WHERE o.family='matched' AND o.dimension=c.dimension) OR
 NOT EXISTS (SELECT 1 FROM cases o WHERE o.family='matched' AND o.spec=c.spec));
SELECT assert_ok(count(*)=0,'fresh descriptions cannot have conflicting gold',count(*)) FROM
 (SELECT match_surface(description),count(DISTINCT coalesce(material_no,'<NULL>')) n FROM mh3 GROUP BY 1 HAVING n>1);

SELECT assert_ok(count(*)=400 AND count(*) FILTER(WHERE n>1)=60 AND min(n)=1 AND max(n)=4,
 '400 new vendors, exactly 15% have 1..3 additional observations',count(*)) FROM (SELECT entity_id,count(*) n FROM vh3 GROUP BY entity_id);
SELECT assert_ok(count(*)=count(DISTINCT record_id) AND bool_and(split='heldout3'),'unique vendor observation IDs',count(*)) FROM vh3;
SELECT assert_ok(count(*)=0,'vendor truth covers every record exactly',count(*)) FROM
 read_csv('test/data/text/vendors_heldout3.csv',all_varchar=true) v FULL JOIN
 read_csv('test/data/text/vendors_heldout3_truth.csv',all_varchar=true) t USING(record_id) WHERE v.record_id IS NULL OR t.entity_id IS NULL;
SELECT assert_ok(count(*)=0,'vendor entities, record IDs and normalized company-name surfaces disjoint',count(*)) FROM vh3 h JOIN (SELECT * FROM baseline_vendors UNION ALL BY NAME SELECT * FROM vh2) o
 ON h.entity_id=o.entity_id OR h.record_id=o.record_id OR match_surface(ascii_de(h.name))=match_surface(ascii_de(o.name));
SELECT assert_ok(count(DISTINCT country)=8 AND count(*) FILTER(WHERE country='DE')/count(*)::DOUBLE BETWEEN .55 AND .75,'fresh vendor country mix',count(*)) FROM vh3;
SELECT assert_ok(count(*)=2 AND min(n)>=2,'fresh near-name and same-name hard-negative groups',count(*)) FROM (SELECT kind,count(*) n FROM vhard3 GROUP BY kind);
SELECT assert_ok(count(*)=0,'fresh hard-negative entity keys and splits resolve',count(*)) FROM vhard3 h
 ANTI JOIN vh3 v USING(entity_id,split);
SELECT assert_ok(count(*)>0,'fresh same-name negatives have different cities',count(*)) FROM vhard3 x JOIN vhard3 y USING(group_id)
 JOIN vh3 a ON a.entity_id=x.entity_id JOIN vh3 b ON b.entity_id=y.entity_id
 WHERE x.kind='same-name-other-city' AND a.entity_id<b.entity_id AND a.name=b.name AND a.city<>b.city;
SELECT assert_ok(count(*)>0,'fresh near-name negatives include Pumpen versus Pumpenbau in same city',count(*)) FROM vhard3 x JOIN vhard3 y USING(group_id)
 JOIN vh3 a ON a.entity_id=x.entity_id JOIN vh3 b ON b.entity_id=y.entity_id
 WHERE x.kind='near-name' AND a.entity_id<>b.entity_id AND contains(a.name,' Pumpen ') AND contains(b.name,' Pumpenbau ') AND a.city=b.city;
SELECT assert_ok(count(*)=0,'fresh unplanned same-name/city collisions absent',count(*)) FROM vh3 a JOIN vh3 b
 ON a.entity_id<b.entity_id AND a.name=b.name AND a.city=b.city WHERE NOT EXISTS
 (SELECT 1 FROM vhard3 x JOIN vhard3 y USING(group_id) WHERE x.entity_id=a.entity_id AND y.entity_id=b.entity_id);
SELECT assert_ok(count(*)=0,'fresh mailboxes unique across companies and reserved',count(*)) FROM
 (SELECT email,count(DISTINCT entity_id) n FROM vh3 WHERE email IS NOT NULL GROUP BY email HAVING n>1 OR NOT ends_with(email,'.example'));
SELECT assert_ok(count(*)=0,'fresh IBAN lengths and checksums',count(*)) FROM vh3 WHERE iban IS NOT NULL AND
 (left(iban,2)<>country OR mod97(iban_numeric(substring(iban,5)||left(iban,4)))<>1 OR strlen(iban)<>
 CASE country WHEN 'DE' THEN 22 WHEN 'AT' THEN 20 WHEN 'CH' THEN 21 WHEN 'PL' THEN 28 WHEN 'CZ' THEN 24 WHEN 'IT' THEN 27 WHEN 'GB' THEN 22 END);
SELECT assert_ok(count(*)=0,'fresh DE VAT checksum',count(*)) FROM vh3 WHERE country='DE' AND vat IS NOT NULL AND
 (NOT regexp_full_match(vat,'DE[1-9][0-9]{8}') OR right(vat,1)::INTEGER<>de_vat_digit(substring(vat,3,8)));

SELECT assert_ok(count(*)=1000 AND count(DISTINCT lei)=1000 AND bool_and(split='heldout3'),'1000 fresh GLEIF references',count(*)) FROM gh3;
SELECT assert_ok(count(*)=0,'GLEIF entities disjoint from both earlier sources',count(*)) FROM gs3 JOIN read_json(['tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl']) USING(lei);
SELECT assert_ok(count(*)=1000 AND count(DISTINCT lei)=1000,'fresh source entity cardinality',count(*)) FROM gs3;
CREATE TEMP VIEW prior3_gleif_names AS SELECT match_surface(legal_name) surface FROM read_json(['tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl'])
 UNION SELECT match_surface(a.name) FROM read_json(['tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl']),unnest(other_names) u(a);
CREATE TEMP VIEW new3_gleif_names AS SELECT lei,match_surface(legal_name) surface FROM gs3
 UNION SELECT lei,match_surface(a.name) FROM gs3,unnest(other_names) u(a);
SELECT assert_ok(count(*)=0,'GLEIF legal and alias surfaces disjoint after NFC/case/punctuation normalization',count(*)) FROM new3_gleif_names JOIN prior3_gleif_names USING(surface);
SELECT assert_ok(count(*)=0,'new GLEIF sample is DE corporate allowlist',count(*)) FROM gs3 WHERE country<>'DE' OR category<>'GENERAL' OR legal_form NOT IN ('2HBR','6QQB');
SELECT assert_ok(count(*)=0,'GLEIF reference fields exactly replay source without aliases',count(*)) FROM
 (SELECT lei,legal_name,legal_address,city,postal_code FROM gs3 EXCEPT SELECT lei,legal_name,legal_address,city,postal_code FROM gh3);
SELECT assert_ok(list_sort(list(column_name))=list_sort(['lei','legal_name','legal_address','city','postal_code','split']),'fresh GLEIF reference schema excludes aliases',list(column_name)) FROM (DESCRIBE gh3);
SELECT assert_ok(count(*)=count(DISTINCT pair_id) AND count(*) FILTER(WHERE is_match)*2=count(*)
 AND count(*) FILTER(WHERE pair_kind='alias')>0 AND count(*) FILTER(WHERE pair_kind='rename')>0 AND bool_and(split='heldout3'),
 'unique balanced GLEIF pairs with aliases and renames',count(*)) FROM gp3;
SELECT assert_ok(count(*) FILTER(WHERE pair_kind='alias')>=30 AND count(DISTINCT lei) FILTER(WHERE pair_kind='alias')>=30,
 'at least 30 GLEIF alias positives across 30 entities',count(*)) FROM gp3;
SELECT assert_ok(count(*)=154 AND count(*) FILTER(WHERE pair_kind='rename')=45 AND count(*) FILTER(WHERE pair_kind='alias')=32,
 'frozen heldout3 GLEIF pair strata',count(*)) FROM gp3;
SELECT assert_ok(count(*)=count(DISTINCT (lei,other_lei,variant_name,name_type)),'no duplicate GLEIF pair observations',count(*)) FROM gp3;
SELECT assert_ok(count(*)=0,'fresh GLEIF pair IDs disjoint',count(*)) FROM gp3 JOIN (SELECT pair_id FROM gleif_pairs UNION ALL SELECT pair_id FROM gp2) USING(pair_id);
WITH targets AS (SELECT pair_id[4:]::INTEGER id,is_match gold FROM gp3),
 rules AS (SELECT 'threshold' rule,k,id>=k prediction,gold FROM targets,range((SELECT count(*)+1 FROM gp3)) r(k)
 UNION ALL SELECT 'mod10',k,id%10=k,gold FROM targets,range(10) r(k)),
 counts AS (SELECT rule,k,count(*) FILTER(WHERE gold AND prediction) tp,count(*) FILTER(WHERE NOT gold AND prediction) fp,
 count(*) FILTER(WHERE gold AND NOT prediction) fn,count(*) FILTER(WHERE NOT gold AND NOT prediction) tn FROM rules GROUP BY rule,k)
SELECT assert_ok(max(greatest(f1(tp,fp,fn),f1(fn,tn,tp)))<.75,'fresh GLEIF pair-ID thresholds/modulo rules fail',
 max(greatest(f1(tp,fp,fn),f1(fn,tn,tp)))) FROM counts;
SELECT assert_ok(count(*)=0,'both GLEIF pair endpoints resolve to fresh reference',count(*)) FROM gp3 p
 LEFT JOIN gh3 a ON a.lei=p.lei LEFT JOIN gh3 b ON b.lei=p.other_lei WHERE a.lei IS NULL OR b.lei IS NULL OR p.legal_name<>a.legal_name;
SELECT assert_ok(count(*)=0,'positive pairs exactly cover distinct source aliases',count(*)) FROM
 (SELECT DISTINCT lei,a.name variant_name,a.type name_type FROM gs3,unnest(other_names) u(a) WHERE a.name<>legal_name) e
 FULL JOIN (SELECT * FROM gp3 WHERE is_match) p USING(lei,variant_name,name_type) WHERE e.lei IS NULL OR p.lei IS NULL OR p.lei<>p.other_lei;
SELECT assert_ok(count(*)=0,'GLEIF alias versus rename labels and token overlap recompute',count(*)) FROM gp3 WHERE
 pair_kind<>CASE WHEN NOT is_match THEN 'negative' WHEN name_type='PREVIOUS_LEGAL_NAME' THEN 'rename' ELSE 'alias' END
 OR is_rename<>(is_match AND name_type='PREVIOUS_LEGAL_NAME') OR token_overlap IS DISTINCT FROM token_overlap(legal_name,variant_name);
SELECT assert_ok(count(*)=0,'negative pairs have different LEIs and no shared legal/alias surfaces',count(*)) FROM gp3 p WHERE NOT is_match AND
 (lei=other_lei OR EXISTS (SELECT 1 FROM new3_gleif_names a JOIN new3_gleif_names b USING(surface) WHERE a.lei=p.lei AND b.lei=p.other_lei));
SELECT assert_ok(count(*)=0,'negative names resolve and share city or legal form',count(*)) FROM gp3 p JOIN gs3 a ON a.lei=p.lei
 JOIN gs3 b ON b.lei=p.other_lei WHERE NOT is_match AND (p.variant_name<>b.legal_name OR (a.city<>b.city AND a.legal_form<>b.legal_form));
SELECT assert_ok(count(*)=1 AND bool_and(license='CC0-1.0' AND fetch_date='2026-12-12' AND len(query_urls)=45
 AND golden_copy::TIMESTAMPTZ=TIMESTAMPTZ '2026-12-12 08:00:00+00'
 AND snapshot_sha256='6b657be8d27b0faecb11e83734af80f0b7bd5ec9aa056e46507cbebd6a8c2cbb'
 AND snapshot_sha256=(SELECT sha256(content) FROM read_blob('tools/text_fixtures/sources/gleif_de_heldout3.jsonl'))),
 'fresh GLEIF provenance and source SHA-256',count(*)) FROM read_json('tools/text_fixtures/sources/gleif_heldout3_provenance.json');

-- Extend existing simple-shortcut guards, without running a learned model.
WITH targets AS (SELECT record_id[4:]::INTEGER id,material_no IS NULL gold FROM mh3),
 rules AS (SELECT 'threshold' rule,k,id>=k prediction,gold FROM targets,range(601) r(k)
 UNION ALL SELECT 'mod10',k,id%10=k,gold FROM targets,range(10) r(k)),
 counts AS (SELECT rule,k,prediction,gold,count(*) n FROM rules GROUP BY ALL),
 scores AS (SELECT rule,k,sum(n) FILTER(WHERE gold AND prediction) tp,sum(n) FILTER(WHERE NOT gold AND prediction) fp,
 sum(n) FILTER(WHERE gold AND NOT prediction) fn,sum(n) FILTER(WHERE NOT gold AND NOT prediction) tn FROM counts GROUP BY rule,k)
SELECT assert_ok(max(greatest(f1(coalesce(tp,0),coalesce(fp,0),coalesce(fn,0)),f1(coalesce(fn,0),coalesce(tn,0),coalesce(tp,0))))<.5,
 'fresh material ID thresholds and modulo rules fail') FROM scores;
SELECT assert_ok(count(*) FILTER(WHERE record_id[4:]::INTEGER=material_no[5:]::INTEGER)<10,
 'fresh material numeric row ID does not give target key',count(*) FILTER(WHERE record_id[4:]::INTEGER=material_no[5:]::INTEGER)) FROM mh3;
WITH words AS (SELECT DISTINCT record_id,material_no IS NULL gold,unnest(name_tokens(description)) token FROM mh3),
 counts AS (SELECT token,count(*) FILTER(WHERE gold) tp,count(*) FILTER(WHERE NOT gold) fp FROM words GROUP BY token)
SELECT assert_ok(max(f1(tp,fp,60-tp))<.65,'fresh no-match literal unigram shortcut fails',max(f1(tp,fp,60-tp))) FROM counts;
SELECT assert_ok(f1(count(*) FILTER(WHERE material_no IS NULL AND predicted),count(*) FILTER(WHERE material_no IS NOT NULL AND predicted),
 count(*) FILTER(WHERE material_no IS NULL AND NOT predicted))<.65,'fresh no-match old marker regex fails') FROM
 (SELECT *,regexp_matches(description,'DN250|110 kW|22220-E|245x260x12 mm') predicted FROM mh3);
WITH pairs AS (SELECT a.entity_id=b.entity_id gold,coalesce(regexp_replace(a.phone,'[^0-9]','','g')=regexp_replace(b.phone,'[^0-9]','','g'),false) predicted
 FROM vh3 a JOIN vh3 b ON a.record_id<b.record_id),
 counts AS (SELECT count(*) FILTER(WHERE gold AND predicted) tp,count(*) FILTER(WHERE NOT gold AND predicted) fp,
 count(*) FILTER(WHERE gold AND NOT predicted) fn FROM pairs)
SELECT assert_ok(fp>0 AND fn>0 AND f1(tp,fp,fn)<.8,'fresh vendor phone shortcut has false positives and negatives',struct_pack(fp:=fp,fn:=fn)) FROM counts;
SELECT assert_ok(count(*)=0,'fresh labels and audit fields never model inputs',count(*)) FROM read_csv('test/data/text/columns.csv')
 WHERE role='input' AND ("column" IN ('pair_kind','token_overlap') OR file IN ('materials_cases_heldout3.csv','vendors_heldout3_hard_negatives.csv'));

-- Check the complete pinned query, not merely its URL count.
WITH expected AS (SELECT list_concat(
 list_transform(range(26,41),lambda i:'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D='||i||'&sort=lei'),
 list_transform(range(1,31),lambda i:'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D='||i||'&sort=lei')) urls)
SELECT assert_ok(query_urls=urls,'heldout3 pinned primary and alias-enrichment query URLs')
FROM read_json('tools/text_fixtures/sources/gleif_heldout3_provenance.json'),expected;
