-- Run after SQL generation and frozen-rule annotation. All source candidates
-- are reserved, including references not selected into candidate pairs.
.bail on
SET threads=1;
COPY (SELECT * FROM (VALUES
 ('customer_generation','202612160301','1100 source entities; all vocabulary, identifiers and noise use this fresh seed'),
 ('customer_pair_sampling','202612160302','positive pairs, curated negatives, shared-city and easy candidates'),
 ('company_pair_sampling','202612160303','all source aliases; sector and easy negative sampling'),
 ('material_generation','202612170401','2050 SAP-style material masters, bilingual short/long texts and plant/system variants'),
 ('material_pair_sampling','202612170402','same-language, cross-language, six hard-negative kinds and easy negatives'),
 ('material_mapping','202612170403','800 order-line requests and language-projected catalogue targets'),
 ('vendor_en_generation','202612180501','92 fresh authored entities, 138 observations, 46 positive and 138 negative EN pairs'),
 ('product_kind_generation','202612180601','frozen product-kind templates, family folds and material identities'),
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
 UNION ALL
 SELECT 'material',MATNR,'202612170401','test/data/text/match_dev_v3/material_attributes.csv',
 row_number() OVER(ORDER BY MATNR),'generator_row:'||source_row,
 sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/material_attributes.csv')))
 FROM read_csv('test/data/text/match_dev_v3/material_attributes.csv',all_varchar=true)
 UNION ALL
 SELECT 'material_text_family',text_family_id,CASE kind WHEN 'product_series' THEN '202612170401' ELSE '202612170403' END,
 'test/data/text/match_dev_v3/material_text_families.csv',row_number() OVER(ORDER BY text_family_id),source_key,
 sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/material_text_families.csv')))
 FROM read_csv('test/data/text/match_dev_v3/material_text_families.csv',all_varchar=true)
 UNION ALL
 SELECT 'vendor',entity_id,'202612180501','test/data/text/match_dev_v3/vendor_en_entities.csv',
 row_number() OVER(ORDER BY entity_id),'authored_root_row:'||source_row||':'||authored_root||':'||sector,
 sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/vendor_en_entities.csv')))
 FROM read_csv('test/data/text/match_dev_v3/vendor_en_entities.csv',all_varchar=true)
 UNION ALL
 SELECT 'product_kind_material',MATNR,'202612180601','test/data/text/match_dev_v3/product_kind_entities.csv',
 row_number() OVER(ORDER BY MATNR),entity_key,
 sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/product_kind_entities.csv')))
 FROM read_csv('test/data/text/match_dev_v3/product_kind_entities.csv',all_varchar=true)
 UNION ALL
 SELECT 'product_kind_family',family_id,'202612180601','test/data/text/match_dev_v3/product_kind_families.csv',
 row_number() OVER(ORDER BY family_id),'family:'||family_id||':series:'||series,
 sha256((SELECT content FROM read_blob('test/data/text/match_dev_v3/product_kind_families.csv')))
 FROM read_csv('test/data/text/match_dev_v3/product_kind_families.csv',all_varchar=true)
 ) ORDER BY entity_domain,entity_id)
 TO 'test/data/text/match_dev_v3/exclusions.csv' (HEADER);
COPY (SELECT regexp_extract(filename,'[^/]+$') file,c AS "column",
 CASE WHEN ends_with(filename,'/material_observations.csv') THEN CASE WHEN c IN ('record_id','WERKS','source_system','SPRAS') THEN 'metadata' WHEN c IN ('MATNR','variant') THEN 'label' ELSE 'input' END
 WHEN ends_with(filename,'/material_makt.csv') THEN CASE WHEN c IN ('MATNR','SPRAS') THEN 'metadata' ELSE 'input' END
 WHEN ends_with(filename,'/material_mara.csv') THEN CASE WHEN c='MATNR' THEN 'metadata' ELSE 'input' END
 WHEN ends_with(filename,'/material_long_texts.csv') THEN CASE WHEN c='record_id' THEN 'metadata' ELSE 'input' END
 WHEN ends_with(filename,'/material_pairs.csv') THEN CASE WHEN c IN ('left_text','right_text') THEN 'input' WHEN c IN ('pair_id','left_id','right_id','split') THEN 'metadata' ELSE 'label' END
 WHEN ends_with(filename,'/materials_catalogue.csv') THEN 'input'
 WHEN ends_with(filename,'/materials_messy.csv') THEN CASE WHEN c='description' THEN 'input' WHEN c IN ('record_id','language','split') THEN 'metadata' ELSE 'label' END
 WHEN ends_with(filename,'/customers.csv') THEN CASE WHEN c IN ('record_id','language','split') THEN 'metadata' ELSE 'input' END
 WHEN ends_with(filename,'/company_reference.csv') THEN CASE WHEN c='split' THEN 'metadata' ELSE 'input' END
 WHEN ends_with(filename,'/company_pairs.csv') THEN CASE WHEN c IN ('legal_name','variant_name') THEN 'input' WHEN c IN ('pair_id','split') THEN 'metadata' ELSE 'label' END
 WHEN ends_with(filename,'/vendors_en.csv') THEN CASE WHEN c IN ('record_id','language','split') THEN 'metadata' ELSE 'input' END
 WHEN ends_with(filename,'/product_kind_undecidable.csv') THEN CASE WHEN c IN ('left_text','right_text') THEN 'input' WHEN c IN ('pair_id','left_id','right_id','split') THEN 'metadata' ELSE 'label' END
 WHEN ends_with(filename,'/product_kind_pairs.csv') OR ends_with(filename,'/vendor_en_pairs.csv') OR ends_with(filename,'/person_pairs.csv') OR ends_with(filename,'/address_pairs.csv') THEN CASE WHEN c IN ('left_text','right_text') THEN 'input' WHEN c IN ('pair_id','left_id','right_id','split') THEN 'metadata' ELSE 'label' END
 WHEN ends_with(filename,'/customer_pairs.csv') THEN CASE WHEN c IN ('pair_id','left_id','right_id','split') THEN 'metadata' ELSE 'label' END
 ELSE 'label' END role
 FROM read_text('test/data/text/match_dev_v3/*.csv'),unnest(string_split(split_part(content,chr(10),1),',')) u(c)
 WHERE NOT ends_with(filename,'/columns.csv') ORDER BY file,"column")
 TO 'test/data/text/match_dev_v3/columns.csv' (HEADER);
