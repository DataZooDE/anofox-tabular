-- Source-only counts and construction audit. No matching scores.
.bail on
SET threads=4;
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/macros.sql
.read tools/text_fixtures/heldout5_macros.sql
.read tools/text_fixtures/materials_noise_audit_heldout5.sql
.mode markdown
SELECT CASE WHEN record_id[4:]::INTEGER<=1260 THEN 'original' ELSE 'messy_specification' END request_group,
 CASE WHEN material_no IS NULL THEN 'no-match '||language WHEN cross_language THEN CASE language WHEN 'EN' THEN 'EN -> DE' ELSE 'DE -> EN' END ELSE 'same '||language END direction,
 count(*) requests,count(DISTINCT material_no) unique_keys
FROM read_csv('test/data/text/materials_messy_heldout5.csv') GROUP BY ALL ORDER BY 1,2;
SELECT kind,count(*) requests FROM read_csv('test/data/text/materials_spec_heldout5_truth.csv') GROUP BY kind ORDER BY kind;
SELECT * FROM material_noise_summary ORDER BY split,audit_group;
WITH groups AS (SELECT entity_id,count(*) n FROM read_csv('test/data/text/vendors_heldout5_truth.csv') GROUP BY entity_id)
SELECT count(*) entities,sum(n) observations,count(*) FILTER(WHERE n>1) duplicate_entities,
 sum(n*(n-1)//2) positive_observation_pairs,sum(n)*(sum(n)-1)//2-sum(n*(n-1)//2) negative_observation_pairs FROM groups;
SELECT pair_kind,name_type,count(*) pairs,count(DISTINCT lei) entities FROM read_csv('test/data/text/gleif_de_pairs_heldout5.csv') GROUP BY ALL ORDER BY 1,2;
SELECT count(*) rows FROM read_csv('test/data/text/columns.csv');
