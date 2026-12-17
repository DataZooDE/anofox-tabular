.bail on
SET threads=1;
CREATE OR REPLACE MACRO demand(ok,msg) AS CASE WHEN coalesce(ok,false) THEN 'ok: '||msg ELSE error(msg) END;
CREATE TEMP TABLE pk_pairs_check AS FROM read_csv('test/data/text/match_dev_v3/product_kind_pairs.csv',all_varchar=true);
CREATE TEMP TABLE pk_cases_check AS FROM read_csv('test/data/text/match_dev_v3/product_kind_cases.csv',all_varchar=true);
SELECT demand(count(*)=6 AND min(n)>=200,'six scored language/cohort groups each have at least 200 pairs') FROM
 (SELECT cohort,language,count(*) n FROM pk_cases_check WHERE cohort<>'d' GROUP BY ALL);
SELECT demand(count(*)=1570 AND count(DISTINCT pair_id)=1570,'1570 unique scored product-kind pairs') FROM pk_pairs_check;
SELECT demand(count(*)=0,'undecidable pairs excluded from AUC') FROM pk_pairs_check JOIN pk_cases_check USING(pair_id) WHERE cohort='d' OR include_in_auc<>'true';
CREATE TEMP TABLE pk_unknown_check AS FROM read_csv('test/data/text/match_dev_v3/product_kind_undecidable.csv',all_varchar=true);
CREATE TEMP TABLE pk_entities_check AS FROM read_csv('test/data/text/match_dev_v3/product_kind_entities.csv',all_varchar=true);
CREATE TEMP TABLE pk_families_check AS FROM read_csv('test/data/text/match_dev_v3/product_kind_families.csv',all_varchar=true);
CREATE TEMP TABLE pk_all_check AS SELECT pair_id,left_id,right_id,left_text,right_text FROM pk_pairs_check UNION ALL SELECT pair_id,left_id,right_id,left_text,right_text FROM pk_unknown_check;
SELECT demand(count(*)=1610 AND count(DISTINCT pair_id)=1610,'1610 cases cover scored and report-only cohorts') FROM pk_cases_check;
SELECT demand(count(*)=0,'all product-kind cases resolve uniquely') FROM pk_cases_check c FULL JOIN pk_all_check p USING(pair_id) WHERE c.pair_id IS NULL OR p.pair_id IS NULL;
SELECT demand(list(column_name ORDER BY column_index)=['pair_id','left_id','right_id','left_text','right_text','is_match','difficulty','split'],'product-kind pair loader schema') FROM duckdb_columns() WHERE table_name='pk_pairs_check';
SELECT demand(count(*)=1570 AND bool_and((p.is_match='true')=(c.cohort='c') AND (c.left_matnr=c.right_matnr)=(c.cohort='c') AND p.split='development_v3'),'product-kind gold agrees with identity') FROM pk_pairs_check p JOIN pk_cases_check c USING(pair_id);
SELECT demand(count(*)=40 AND bool_and(u.left_text=u.right_text AND u.left_mtart='ERSA' AND u.right_mtart='FERT' AND u.label='undecidable_from_text' AND c.label=u.label AND c.left_matnr<>c.right_matnr AND c.include_in_auc='false' AND c.report_only='true'),'identical-text MTART conflicts are report only') FROM pk_unknown_check u JOIN pk_cases_check c USING(pair_id);
SELECT demand(count(*)=0,'same series and exact attributes on both sides of every pair') FROM pk_all_check p JOIN pk_cases_check c USING(pair_id)
 WHERE NOT contains(p.left_text,c.series) OR NOT contains(p.right_text,c.series)
 OR regexp_extract(p.left_text,'DN[0-9]+')<>'DN'||c.dn OR regexp_extract(p.right_text,'DN[0-9]+')<>'DN'||c.dn
 OR regexp_extract(p.left_text,'PN[0-9]+')<>'PN'||c.pn OR regexp_extract(p.right_text,'PN[0-9]+')<>'PN'||c.pn
 OR NOT contains(p.left_text,c.grade) OR NOT contains(p.right_text,c.grade);
SELECT demand(count(*)=2 AND min(families)>=15 AND min(n)>=200,'assembly negatives have fifteen component families per language') FROM (SELECT language,count(DISTINCT family_id) families,count(*) n FROM pk_cases_check WHERE cohort='a' GROUP BY language);
SELECT demand(count(*)=2 AND min(families)>=10 AND min(n)>=200,'role negatives have at least ten semantic families per language') FROM (SELECT language,count(DISTINCT family_id) families,count(*) n FROM pk_cases_check WHERE cohort='b' GROUP BY language);
SELECT demand(count(*)=0,'semantic families never cross folds even across languages and cohorts') FROM (SELECT family_id FROM pk_cases_check GROUP BY family_id HAVING count(DISTINCT fold)<>1);
SELECT demand(count(*)=0,'digits-masked templates never cross folds') FROM (SELECT template_id FROM pk_cases_check GROUP BY template_id HAVING count(DISTINCT fold)<>1);
SELECT demand(count(*)=0,'frozen template hashes recompute from text') FROM pk_all_check p JOIN pk_cases_check c USING(pair_id)
 WHERE c.template_id<>sha256(regexp_replace(p.left_text,'[0-9]+','#','g')||chr(9)||regexp_replace(p.right_text,'[0-9]+','#','g'));
SELECT demand(count(*)=0,'family hash folds and seed are frozen') FROM pk_cases_check c JOIN pk_families_check f USING(family_id)
 WHERE c.fold<>f.fold OR c.fold::INTEGER<>(hash(202612180601::BIGINT,c.family_id::VARCHAR)%5)::INTEGER OR f.generation_seed<>'202612180601';
SELECT demand(count(*)=0,'all material endpoints have provenance') FROM
 (SELECT left_matnr MATNR FROM pk_cases_check UNION SELECT right_matnr FROM pk_cases_check) m ANTI JOIN pk_entities_check e USING(MATNR);
SELECT demand(count(*)=0,'material identifiers are new and SAP shaped') FROM pk_entities_check e WHERE NOT regexp_full_match(MATNR,'[0-9]{18}') OR MATNR IN (SELECT MATNR FROM read_csv('test/data/text/match_dev_v3/material_mara.csv',all_varchar=true));
SELECT demand(count(*)=0,'new IDs exclude every earlier material catalogue') FROM pk_entities_check e JOIN read_csv('test/data/text/materials_catalogue*.csv',union_by_name=true,all_varchar=true) old ON e.MATNR=old.material_no;
CREATE TEMP TABLE pk_expected_audit AS SELECT cohort,language,count(*) pair_count,count(DISTINCT template_id) distinct_templates,
 count(DISTINCT family_id) distinct_families,count(DISTINCT left_matnr) left_materials,count(DISTINCT right_matnr) right_materials,cohort<>'d' include_in_auc
 FROM pk_cases_check GROUP BY cohort,language;
SELECT demand(count(*)=0,'published row and template audit matches payload') FROM (
 (SELECT * FROM pk_expected_audit EXCEPT SELECT * FROM read_csv('test/data/text/match_dev_v3/product_kind_audit.csv'))
 UNION ALL (SELECT * FROM read_csv('test/data/text/match_dev_v3/product_kind_audit.csv') EXCEPT SELECT * FROM pk_expected_audit));
SELECT demand(count(*)=0,'new entities and families are reserved for heldout6') FROM
 (SELECT 'product_kind_material' entity_domain,MATNR entity_id FROM pk_entities_check UNION ALL SELECT 'product_kind_family',family_id FROM pk_families_check) expected
 FULL JOIN (SELECT * FROM read_csv('test/data/text/match_dev_v3/exclusions.csv',all_varchar=true) WHERE starts_with(entity_domain,'product_kind_')) e USING(entity_domain,entity_id)
 WHERE expected.entity_id IS NULL OR e.entity_id IS NULL OR e.generation_seed<>'202612180601'
 OR e.source_sha256<>CASE e.entity_domain WHEN 'product_kind_material' THEN sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/product_kind_entities.csv'))) ELSE sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/product_kind_families.csv'))) END;
SELECT demand(count(*)=1 AND min(seed)='202612180601','product-kind seed reserved') FROM read_csv('test/data/text/match_dev_v3/seeds.csv',all_varchar=true) WHERE component='product_kind_generation';
SELECT demand(count(*)=0,'product-kind truth and MTART never leak into text inputs') FROM read_csv('test/data/text/match_dev_v3/columns.csv') WHERE starts_with(file,'product_kind_') AND role='input' AND "column" NOT IN ('left_text','right_text');
SELECT demand(list(column_name ORDER BY column_index)=['pair_id','left_id','right_id','left_text','right_text','left_mtart','right_mtart','label','split'],'undecidable schema has no binary match label') FROM duckdb_columns() WHERE table_name='pk_unknown_check';
SELECT demand(count(*)=0,'all endpoints have consistent MTART by material identity') FROM (
 SELECT matnr FROM (SELECT left_matnr matnr,left_mtart mtart FROM pk_cases_check UNION ALL SELECT right_matnr,right_mtart FROM pk_cases_check) GROUP BY matnr HAVING count(DISTINCT mtart)<>1);
SELECT demand(count(*)=1610 AND count(DISTINCT (left_text,right_text))=1610,'no duplicate text pairs inflate the cohort size') FROM pk_all_check;
SELECT demand(count(*)=275 AND count(DISTINCT MATNR)=275 AND count(DISTINCT entity_key)=275,'275 unique product-kind material identities') FROM pk_entities_check;
SELECT demand(count(*)=38 AND count(DISTINCT family_id)=38,'38 semantic families in the reservation registry') FROM pk_families_check;
SELECT demand(count(DISTINCT series)=1 AND min(series)='VARO','series cannot identify the positive or negative cohort') FROM pk_cases_check;
