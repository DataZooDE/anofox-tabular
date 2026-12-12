-- Offline replay only. The external snapshot has already been filtered for novelty.
CREATE OR REPLACE TEMP TABLE gh4_source AS SELECT * FROM read_json('tools/text_fixtures/sources/gleif_de_heldout4.jsonl');
COPY (SELECT lei,legal_name,legal_address,city,postal_code,'heldout4' split FROM gh4_source ORDER BY lei)
TO 'test/data/text/gleif_de_sample_heldout4.csv' (HEADER,NULL '',NEW_LINE '\n');
CREATE OR REPLACE TEMP TABLE gh4_names AS
SELECT lei,match_surface(legal_name) surface FROM gh4_source
UNION SELECT lei,match_surface(a.name) FROM gh4_source,unnest(other_names) u(a);
CREATE OR REPLACE TEMP TABLE gh4_positive AS
SELECT DISTINCT lei,legal_name,a.name variant_name,a.type name_type FROM gh4_source,unnest(other_names) u(a) WHERE a.name<>legal_name;
CREATE OR REPLACE TEMP TABLE gh4_pairs AS
WITH pairs AS (
 SELECT lei,lei other_lei,legal_name,variant_name,name_type,true is_match FROM gh4_positive
 UNION ALL
 SELECT p.lei,n.lei,p.legal_name,n.legal_name,'SAMPLED_NEGATIVE',false FROM gh4_positive p JOIN gh4_source g USING(lei),
 LATERAL (SELECT d.* FROM gh4_source d WHERE d.lei<>p.lei AND (d.city=g.city OR d.legal_form=g.legal_form)
 AND NOT EXISTS (SELECT 1 FROM gh4_names a JOIN gh4_names b USING(surface) WHERE a.lei=p.lei AND b.lei=d.lei)
 ORDER BY hash(20261227::BIGINT,p.variant_name,p.name_type,d.lei),d.lei LIMIT 1) n
)
SELECT 'H4G'||lpad(row_number() OVER(ORDER BY hash(20261227::BIGINT,lei,other_lei,variant_name,name_type),lei,other_lei,variant_name,name_type)::VARCHAR,4,'0') pair_id,
 *,is_match AND name_type='PREVIOUS_LEGAL_NAME' is_rename,'heldout4' split,
 CASE WHEN NOT is_match THEN 'negative' WHEN name_type='PREVIOUS_LEGAL_NAME' THEN 'rename' ELSE 'alias' END pair_kind,
 token_overlap(legal_name,variant_name) token_overlap FROM pairs;
COPY (SELECT * FROM gh4_pairs ORDER BY pair_id) TO 'test/data/text/gleif_de_pairs_heldout4.csv' (HEADER);
