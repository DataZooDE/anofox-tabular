-- Same audit as heldout4, extended without altering earlier assertions.
-- Source-only construction audit. No embeddings, rerankers, or predictions.
-- Reconstruct the frozen ID permutations to recover the noise/layout selectors.
-- Token length counts Unicode letter/digit tokens WITH multiplicity.
CREATE OR REPLACE TEMP TABLE material_noise_rows AS
WITH id_map AS (
 SELECT 'original' batch,'I'||lpad(row_number() OVER(ORDER BY hash(20261211::BIGINT,i,'record-id'),i)::VARCHAR,4,'0') record_id,
 i slot,20261211::BIGINT seed FROM range(600) r(i)
 UNION ALL
 SELECT batch,prefix||lpad(row_number() OVER(PARTITION BY batch ORDER BY hash(seed,slot,'record-id'),slot)::VARCHAR,4,'0'),slot,seed
 FROM (VALUES ('heldout2','H2M',20261221::BIGINT,600),('heldout3','H3M',20261223::BIGINT,600),('heldout4','H4M',20261227::BIGINT,1260),('heldout5','H5M',20261231::BIGINT,1260)) b(batch,prefix,seed,n),range(1,n+1) r(slot)
 UNION ALL
 SELECT 'heldout4','H4M'||lpad((1260+row_number() OVER(ORDER BY hash(20261229::BIGINT,slot,'record-id'),slot))::VARCHAR,4,'0'),slot,20261229::BIGINT FROM range(1,481) r(slot)
 UNION ALL
 SELECT 'heldout5','H5M'||lpad((1260+row_number() OVER(ORDER BY hash(20270102::BIGINT,slot,'record-id'),slot))::VARCHAR,4,'0'),slot,20270102::BIGINT FROM range(1,481) r(slot)
), requests AS (
 SELECT 'original' batch,* FROM read_csv('test/data/text/materials_messy.csv',all_varchar=true)
 UNION ALL SELECT 'heldout2',* FROM read_csv('test/data/text/materials_messy_heldout2.csv',all_varchar=true)
 UNION ALL SELECT 'heldout3',* FROM read_csv('test/data/text/materials_messy_heldout3.csv',all_varchar=true)
 UNION ALL SELECT 'heldout4',* FROM read_csv('test/data/text/materials_messy_heldout4.csv',all_varchar=true)
 UNION ALL SELECT 'heldout5',* FROM read_csv('test/data/text/materials_messy_heldout5.csv',all_varchar=true)
), tuples AS (
 SELECT 'original' batch,* FROM read_csv('test/data/text/materials_cases.csv',all_varchar=true)
 UNION ALL SELECT 'heldout2',* FROM read_csv('test/data/text/materials_cases_heldout2.csv',all_varchar=true)
 UNION ALL SELECT 'heldout3',* FROM read_csv('test/data/text/materials_cases_heldout3.csv',all_varchar=true)
 UNION ALL SELECT 'heldout4',* FROM read_csv('test/data/text/materials_cases_heldout4.csv',all_varchar=true)
 UNION ALL SELECT 'heldout5',* FROM read_csv('test/data/text/materials_cases_heldout5.csv',all_varchar=true)
), selectors AS (
 SELECT r.*,slot,seed,CASE WHEN language='DE' THEN p.text_de ELSE p.text_en END product,
 pick(seed,slot,'noise',0,4) noise,
 pick(seed,slot,CASE WHEN batch='original' THEN 'order' ELSE 'layout' END,0,4) layout,
 pick(seed,slot,'suffix',0,4) suffix
 FROM requests r JOIN id_map USING(batch,record_id) JOIN tuples USING(batch,record_id)
 JOIN read_csv('tools/text_fixtures/vocab/products.csv') p ON p.text_en=tuples.product_en
)
SELECT *,CASE WHEN seed IN (20261229,20270102) THEN 'messy_specification' ELSE 'original' END audit_group,len(regexp_extract_all(description,'[\p{L}\p{N}]+')) token_count,
 noise=CASE WHEN batch='original' THEN 1 ELSE 0 END typo_selected,
 typo_selected AND CASE WHEN batch='heldout5' THEN h5_typo(product) ELSE typo(product) END<>product AND contains(description,CASE WHEN batch='heldout5' THEN h5_typo(product) ELSE typo(product) END) actual_typo,
 -- Reference tuple order is product, dimension, substance, specification.
 -- Original layout 0 preserves it; all later layouts reorder at least two fields.
 batch<>'original' OR layout<>0 reordered_fields,
 CASE WHEN batch='original' THEN layout IN (1,2) ELSE layout IN (1,3) END non_product_first
FROM selectors;
CREATE OR REPLACE TEMP TABLE material_noise_summary AS
SELECT split,audit_group,count(*) requests,round(avg(token_count),3) mean_tokens,median(token_count) median_tokens,
 quantile_disc(token_count,.1) p10_tokens,quantile_disc(token_count,.9) p90_tokens,
 round(avg(typo_selected::INTEGER),4) typo_selected_share,
 round(avg(actual_typo::INTEGER),4) actual_typo_share,
 round(avg(reordered_fields::INTEGER),4) reordered_fields_share,
 round(avg(non_product_first::INTEGER),4) non_product_first_share
FROM material_noise_rows GROUP BY split,audit_group;
