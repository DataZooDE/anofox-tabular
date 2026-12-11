-- Offline replay; upstream provenance and licenses remain in sources/ and licenses/.
CREATE OR REPLACE TEMP TABLE gleif AS SELECT *,entity_split('gleif',lei) split FROM read_json('tools/text_fixtures/sources/gleif_de.jsonl');
COPY (SELECT lei,legal_name,legal_address,city,postal_code,split FROM gleif ORDER BY lei)
TO 'test/data/text/gleif_de_sample.csv' (HEADER,NULL '',NEW_LINE '\n');
CREATE OR REPLACE TEMP TABLE gleif_positive AS
SELECT lei,legal_name,alias.name variant_name,alias.type name_type,split FROM gleif,unnest(other_names) u(alias) WHERE alias.name<>legal_name;
CREATE OR REPLACE TEMP TABLE gleif_pairs AS
WITH pairs AS (
 SELECT lei,lei other_lei,legal_name,variant_name,name_type,true is_match,name_type='PREVIOUS_LEGAL_NAME' is_rename,split FROM gleif_positive
 UNION ALL
 SELECT p.lei,n.lei,p.legal_name,n.legal_name,'SAMPLED_NEGATIVE',false,false,p.split FROM gleif_positive p JOIN gleif g USING(lei),
 LATERAL (SELECT d.* FROM gleif d WHERE d.split=p.split AND d.lei<>p.lei AND (d.city=g.city OR d.legal_form=g.legal_form)
 AND d.legal_name<>p.legal_name AND NOT EXISTS (SELECT 1 FROM gleif_positive a WHERE a.lei=p.lei AND a.variant_name=d.legal_name)
 ORDER BY hash(20261211::BIGINT,p.variant_name,d.lei),d.lei LIMIT 1) n
)
SELECT 'G'||lpad(row_number() OVER(ORDER BY hash(lei,other_lei,variant_name,name_type),lei,other_lei,variant_name,name_type)::VARCHAR,4,'0') pair_id,* FROM pairs;
COPY (SELECT * FROM gleif_pairs ORDER BY pair_id) TO 'test/data/text/gleif_de_pairs.csv' (HEADER);
CREATE OR REPLACE TEMP TABLE febrl AS
SELECT 'F'||lpad(row_number() OVER(ORDER BY hash(20261211::BIGINT,rec_id,'record-id'),rec_id)::VARCHAR,4,'0') record_id,
 split_part(rec_id,'-',2) entity_id,* EXCLUDE(rec_id),entity_split('febrl',split_part(rec_id,'-',2)) split
FROM (SELECT nullif(trim(COLUMNS(*)),'') FROM read_csv('tools/text_fixtures/sources/febrl_dataset1.csv',all_varchar=true,normalize_names=true));
COPY (SELECT * EXCLUDE(entity_id) FROM febrl ORDER BY record_id) TO 'test/data/text/febrl1.csv' (HEADER,NULL '',NEW_LINE '\n');
COPY (SELECT record_id,entity_id FROM febrl ORDER BY record_id) TO 'test/data/text/febrl1_truth.csv' (HEADER);
