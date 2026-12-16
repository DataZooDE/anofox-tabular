CREATE TEMP TABLE m3_hard_candidates AS
SELECT a.MATNR,b.MATNR other_matnr,'different_size' difficulty
 FROM m3_master a JOIN m3_master b ON a.g=b.g AND a.id<b.id
 WHERE a.g IN (0,5,7) AND a.size_index<>b.size_index AND a.spec_index=b.spec_index AND a.grade_index=b.grade_index
UNION ALL SELECT a.MATNR,b.MATNR,'different_pressure' FROM m3_master a JOIN m3_master b ON a.g=b.g AND a.id<b.id
 WHERE a.g IN (0,2,5,7) AND a.size_index=b.size_index AND a.spec_index<>b.spec_index AND a.grade_index=b.grade_index
UNION ALL SELECT a.MATNR,b.MATNR,'different_grade' FROM m3_master a JOIN m3_master b ON a.g=b.g AND a.id<b.id
 WHERE a.g IN (0,4,5,6,7) AND a.size_index=b.size_index AND a.spec_index=b.spec_index AND a.grade='1.4301' AND b.grade='1.4571'
UNION ALL SELECT a.MATNR,b.MATNR,'different_rubber' FROM m3_master a JOIN m3_master b ON a.g=b.g AND a.id<b.id
 WHERE a.g IN (2,3) AND a.size_index=b.size_index AND a.spec_index=b.spec_index AND
 ((a.rubber='NBR70' AND b.rubber='FKM75') OR (a.rubber='FKM75' AND b.rubber='NBR90'))
UNION ALL SELECT a.MATNR,b.IDNRK,'bom_parent_component' FROM m3_mast a JOIN m3_stpo b USING(STLNR)
UNION ALL SELECT a.MATNR,b.MATNR,'spare_vs_finished' FROM m3_master a JOIN m3_master b USING(n) WHERE a.g=0 AND b.g=8;
CREATE TEMP TABLE m3_hard AS SELECT * FROM m3_hard_candidates
 QUALIFY row_number() OVER(PARTITION BY difficulty ORDER BY hash(202612170402::BIGINT,MATNR,other_matnr,difficulty),MATNR,other_matnr)<=192;
CREATE TEMP TABLE m3_easy AS
SELECT a.MATNR,b.MATNR other_matnr FROM m3_master a JOIN m3_master b ON a.id<b.id AND a.g<>b.g
 WHERE NOT EXISTS (SELECT 1 FROM m3_hard_candidates h WHERE h.MATNR=a.MATNR AND h.other_matnr=b.MATNR)
 ORDER BY hash(202612170402::BIGINT,a.MATNR,b.MATNR,'easy'),a.MATNR,b.MATNR
 LIMIT (1728-(SELECT count(*) FROM m3_hard));
CREATE TEMP TABLE m3_pair_observations AS
SELECT a.record_id left_id,b.record_id right_id,true is_match,'duplicate_'||b.variant difficulty
 FROM m3_observations a JOIN m3_observations b USING(MATNR,SPRAS) WHERE a.variant='canonical' AND b.variant<>'canonical'
UNION ALL
(SELECT a.record_id,b.record_id,true,'cross_language' FROM m3_observations a JOIN m3_observations b USING(MATNR)
 WHERE a.variant='canonical' AND b.variant='canonical' AND a.SPRAS='D' AND b.SPRAS='E'
 ORDER BY hash(202612170402::BIGINT,a.MATNR,'cross'),a.MATNR LIMIT 192)
UNION ALL
SELECT a.record_id,b.record_id,false,h.difficulty FROM
 (SELECT * FROM m3_hard UNION ALL SELECT MATNR,other_matnr,'easy' FROM m3_easy) h
 JOIN m3_observations a ON a.MATNR=h.MATNR AND a.variant='canonical'
 JOIN m3_observations b ON b.MATNR=h.other_matnr AND b.SPRAS=a.SPRAS AND b.variant='canonical';
CREATE TEMP TABLE m3_pairs_export AS
WITH normalized AS (SELECT least(left_id,right_id) left_id,greatest(left_id,right_id) right_id,is_match,difficulty FROM m3_pair_observations)
SELECT 'D3MP'||lpad(row_number() OVER(ORDER BY hash(202612170402::BIGINT,left_id,right_id),left_id,right_id)::VARCHAR,5,'0') pair_id,
 n.*,a.MAKTX left_text,b.MAKTX right_text,a.MATNR left_matnr,b.MATNR right_matnr,
 CASE WHEN a.SPRAS<>b.SPRAS THEN 'DE_EN' WHEN a.SPRAS='D' THEN 'DE' ELSE 'EN' END language,
 a.SPRAS<>b.SPRAS cross_language,a.SPRAS<>b.SPRAS report_only,'development_v3' split
 FROM normalized n JOIN m3_observations a ON a.record_id=n.left_id JOIN m3_observations b ON b.record_id=n.right_id;
COPY (SELECT pair_id,left_id,right_id,left_text,right_text,is_match,difficulty,split FROM m3_pairs_export ORDER BY pair_id)
 TO 'test/data/text/match_dev_v3/material_pairs.csv' (HEADER);
COPY (SELECT pair_id,left_matnr,right_matnr,language,cross_language,report_only FROM m3_pairs_export ORDER BY pair_id)
 TO 'test/data/text/match_dev_v3/material_pair_cases.csv' (HEADER);
