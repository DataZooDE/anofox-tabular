SET threads=8; SET memory_limit='8GB'; SET temp_directory='/home/jr/Projects/datazoo/anofox-tabular-text-g/bench/text/dedupe/selection/runs/dev_vendors_DE/k20/tmp';
SET anofox_tab_text_auto_download=false; SET anofox_tab_trace_level='info';
CREATE TABLE source AS SELECT * FROM read_csv('/home/jr/Projects/datazoo/anofox-tabular-text-g/test/data/text/dedupe_dev/dev_vendors.csv', header=true, all_varchar=true) WHERE report_only = 'false' AND language = 'DE';
CREATE TABLE pairs_20 AS SELECT a,b,record_score,record_status,veto_reason,candidate_sources,is_edge,threshold
FROM text_dedupe_clusters('source','row_id',['name', 'legal_form', 'street', 'city', 'postal_code'],kinds := MAP {'name':'company_name', 'legal_form':'free_text', 'street':'address', 'city':'address', 'postal_code':'address'},block_by := ['country'],block_k := 20,max_strict_group := 1000,retrieval := 'auto',threshold := 0.0, output := 'pairs');
CREATE TABLE clusters_20 AS SELECT id,cluster_id,cluster_size,candidate_count,threshold FROM text_dedupe_clusters('source','row_id',['name', 'legal_form', 'street', 'city', 'postal_code'],kinds := MAP {'name':'company_name', 'legal_form':'free_text', 'street':'address', 'city':'address', 'postal_code':'address'},block_by := ['country'],block_k := 20,max_strict_group := 1000,retrieval := 'auto',threshold := 0.0, output := 'clusters');
COPY pairs_20 TO '/home/jr/Projects/datazoo/anofox-tabular-text-g/bench/text/dedupe/selection/runs/dev_vendors_DE/k20/pairs.csv' (HEADER, DELIMITER ',');
COPY clusters_20 TO '/home/jr/Projects/datazoo/anofox-tabular-text-g/bench/text/dedupe/selection/runs/dev_vendors_DE/k20/clusters.csv' (HEADER, DELIMITER ',');
SELECT (SELECT count(*) FROM source) rows, (SELECT count(*) FROM pairs_20) pairs,
       (SELECT count(*) FROM pairs_20 WHERE is_edge) edges, (SELECT count(*) FROM clusters_20 WHERE cluster_size > 1) clustered;
