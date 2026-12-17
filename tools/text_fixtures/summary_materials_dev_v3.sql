-- Source-only construction counts, not matcher performance.
.bail on
SET threads=1;
.mode markdown
SELECT MATKL,MTART,count(*) materials FROM read_csv('test/data/text/match_dev_v3/material_mara.csv',all_varchar=true) GROUP BY ALL ORDER BY MATKL;
SELECT c.language,c.cross_language,c.report_only,count(*) positive_pairs,count(DISTINCT c.left_matnr) unique_materials
 FROM read_csv('test/data/text/match_dev_v3/material_pairs.csv') p JOIN read_csv('test/data/text/match_dev_v3/material_pair_cases.csv') c USING(pair_id)
 WHERE p.is_match GROUP BY ALL ORDER BY language;
SELECT difficulty,c.language,count(*) pairs FROM read_csv('test/data/text/match_dev_v3/material_pairs.csv') p
 JOIN read_csv('test/data/text/match_dev_v3/material_pair_cases.csv') c USING(pair_id) WHERE NOT is_match GROUP BY ALL ORDER BY difficulty,language;
SELECT variant,SPRAS,count(*) observations,max(length(MAKTX)) max_short_characters
 FROM read_csv('test/data/text/match_dev_v3/material_observations.csv',all_varchar=true) GROUP BY ALL ORDER BY variant,SPRAS;
SELECT language,cross_language,count(*) requests,count(DISTINCT material_no) unique_targets FROM read_csv('test/data/text/match_dev_v3/materials_messy.csv') GROUP BY ALL ORDER BY language,cross_language;
SELECT entity_domain,count(*) entities FROM read_csv('test/data/text/match_dev_v3/exclusions.csv') GROUP BY entity_domain ORDER BY entity_domain;
