SET threads=8; SET memory_limit='8GB'; SET temp_directory='/home/jr/Projects/datazoo/anofox-tabular-text-g/bench/text/dedupe/selection/runs/confirm_vendors_EN/k50/tmp';
SET anofox_tab_text_auto_download=false; SET anofox_tab_trace_level='info';
CREATE TABLE source AS SELECT * FROM read_csv('/home/jr/Projects/datazoo/anofox-tabular-text-g/test/data/text/dedupe_dev/confirm_vendors.csv', header=true, all_varchar=true) WHERE report_only = 'false' AND language = 'EN';
CREATE TABLE pairs_50 AS SELECT a,b,record_score,record_status,veto_reason,candidate_sources,is_edge,threshold
FROM text_dedupe_clusters('source','row_id',['name', 'legal_form', 'street', 'city', 'postal_code'],kinds := MAP {'name':'company_name', 'legal_form':'free_text', 'street':'address', 'city':'address', 'postal_code':'address'},block_by := ['country'],block_k := 50,max_strict_group := 1000,threshold := 0.0, output := 'pairs');
CREATE TABLE clusters_50 AS SELECT id,cluster_id,cluster_size,candidate_count,threshold FROM text_dedupe_clusters('source','row_id',['name', 'legal_form', 'street', 'city', 'postal_code'],kinds := MAP {'name':'company_name', 'legal_form':'free_text', 'street':'address', 'city':'address', 'postal_code':'address'},block_by := ['country'],block_k := 50,max_strict_group := 1000,threshold := 0.0, output := 'clusters');
COPY pairs_50 TO '/home/jr/Projects/datazoo/anofox-tabular-text-g/bench/text/dedupe/selection/runs/confirm_vendors_EN/k50/pairs.csv' (HEADER, DELIMITER ',');
COPY clusters_50 TO '/home/jr/Projects/datazoo/anofox-tabular-text-g/bench/text/dedupe/selection/runs/confirm_vendors_EN/k50/clusters.csv' (HEADER, DELIMITER ',');
SELECT (SELECT count(*) FROM source) rows, (SELECT count(*) FROM pairs_50) pairs,
       (SELECT count(*) FROM pairs_50 WHERE is_edge) edges, (SELECT count(*) FROM clusters_50 WHERE cluster_size > 1) clustered;
