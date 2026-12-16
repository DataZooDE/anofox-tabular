-- Run after SQL generation and frozen-rule annotation. All source candidates
-- are reserved, including references not selected into candidate pairs.
.bail on
SET threads=1;
COPY (SELECT * FROM (VALUES
 ('customer_generation','202612160301','1100 source entities; all vocabulary, identifiers and noise use this fresh seed'),
 ('customer_pair_sampling','202612160302','positive pairs, curated negatives, shared-city and easy candidates'),
 ('company_pair_sampling','202612160303','all source aliases; sector and easy negative sampling'),
 ('vocabulary_upstream','42','Faker 40.6.0 upstream vocabulary only; shared reference, not new entity sampling')
 ) s(component,seed,purpose) ORDER BY component)
 TO 'test/data/text/match_dev_v3/seeds.csv' (HEADER);
COPY (SELECT * FROM (
 SELECT 'customer' entity_domain,entity_id,'202612160301' generation_seed,
 'test/data/text/match_dev_v3/customer_entities.csv' source_file,
 row_number() OVER(ORDER BY entity_id) source_row,
 'generator_row:'||source_row::VARCHAR source_key,
 sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/customer_entities.csv'))) source_sha256
 FROM read_csv('test/data/text/match_dev_v3/customer_entities.csv',all_varchar=true)
 UNION ALL
 SELECT 'address',address_entity_id,'202612160301',
 'test/data/text/match_dev_v3/customer_entities.csv',min(data_row),
 'first_customer_generator_row:'||arg_min(source_row,data_row),
 sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/customer_entities.csv')))
 FROM (SELECT *,row_number() OVER(ORDER BY entity_id) data_row FROM read_csv('test/data/text/match_dev_v3/customer_entities.csv',all_varchar=true))
 GROUP BY address_entity_id
 UNION ALL
 SELECT 'gleif',lei,'202612160303','tools/text_fixtures/sources/match_dev_v3/gleif_candidates.jsonl',
 row_number() OVER(ORDER BY lei),source_query||':page='||source_page||':row='||source_row,
 sha256((SELECT content FROM read_blob('tools/text_fixtures/sources/match_dev_v3/gleif_candidates.jsonl')))
 FROM read_json('tools/text_fixtures/sources/match_dev_v3/gleif_candidates.jsonl')
 ) ORDER BY entity_domain,entity_id)
 TO 'test/data/text/match_dev_v3/exclusions.csv' (HEADER);
COPY (SELECT regexp_extract(filename,'[^/]+$') file,c AS "column",
 CASE WHEN ends_with(filename,'/customers.csv') THEN CASE WHEN c IN ('record_id','language','split') THEN 'metadata' ELSE 'input' END
 WHEN ends_with(filename,'/company_reference.csv') THEN CASE WHEN c='split' THEN 'metadata' ELSE 'input' END
 WHEN ends_with(filename,'/company_pairs.csv') THEN CASE WHEN c IN ('legal_name','variant_name') THEN 'input' WHEN c IN ('pair_id','split') THEN 'metadata' ELSE 'label' END
 WHEN ends_with(filename,'/person_pairs.csv') OR ends_with(filename,'/address_pairs.csv') THEN CASE WHEN c IN ('left_text','right_text') THEN 'input' WHEN c IN ('pair_id','left_id','right_id','split') THEN 'metadata' ELSE 'label' END
 WHEN ends_with(filename,'/customer_pairs.csv') THEN CASE WHEN c IN ('pair_id','left_id','right_id','split') THEN 'metadata' ELSE 'label' END
 ELSE 'label' END role
 FROM read_text('test/data/text/match_dev_v3/*.csv'),unnest(string_split(split_part(content,chr(10),1),',')) u(c)
 WHERE NOT ends_with(filename,'/columns.csv') ORDER BY file,"column")
 TO 'test/data/text/match_dev_v3/columns.csv' (HEADER);
