LOAD '/home/jr/Projects/datazoo/anofox-tabular-text-g/build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension';
SET threads=8;
SET memory_limit='8GB';
SET temp_directory='/home/jr/Projects/datazoo/anofox-tabular-text-g/bench/text/dedupe/heldout9/runs/customers_EN_controls_report/tmp';
SET anofox_tab_text_auto_download=false;
SET anofox_tab_trace_level='info';
CREATE TABLE source AS
SELECT r.*
FROM read_csv('/home/jr/Projects/datazoo/anofox-tabular-text-g/test/data/text/dedupe_heldout9/customers.csv', header=true, all_varchar=true) r
JOIN read_csv('/home/jr/Projects/datazoo/anofox-tabular-text-g/test/data/text/dedupe_heldout9/metadata.csv', header=true, all_varchar=true) m
  ON r.row_id = m.row_id
WHERE m.cohort = 'customers' AND m.report_only = 'true' AND m.challenge LIKE 'ctl_%' AND m.language = 'EN';
CREATE TABLE clusters_out AS
SELECT id, cluster_id, cluster_size, candidate_count, threshold
FROM text_dedupe_clusters(
  'source',
  'row_id',
  ['person', 'company', 'street', 'unit', 'postal_code', 'city', 'email', 'phone', 'vat', 'iban'],
  kinds := MAP {'person':'person_name', 'company':'company_name', 'street':'address', 'unit':'address', 'postal_code':'address', 'city':'address', 'email':'email', 'phone':'phone', 'vat':'vat', 'iban':'iban'},
  block_by := ['country'],
  output := 'clusters'
);
COPY clusters_out TO '/home/jr/Projects/datazoo/anofox-tabular-text-g/bench/text/dedupe/heldout9/runs/customers_EN_controls_report/clusters.csv' (HEADER, DELIMITER ',');
SELECT
  (SELECT count(*) FROM source) AS input_rows,
  (SELECT count(*) FROM clusters_out) AS output_rows,
  (SELECT count(DISTINCT cluster_id) FROM clusters_out) AS clusters,
  (SELECT count(*) FROM clusters_out WHERE cluster_size > 1) AS clustered_rows,
  (SELECT min(threshold) FROM clusters_out) AS min_threshold,
  (SELECT max(threshold) FROM clusters_out) AS max_threshold;
