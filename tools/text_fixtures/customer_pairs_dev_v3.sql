CREATE TEMP TABLE d3_pair_candidates AS
SELECT a.record_id left_id,b.record_id right_id,true is_match,'duplicate_'||CASE WHEN a.email IS NOT NULL AND b.email IS NOT NULL AND a.email<>b.email THEN 'changed_email'
 WHEN a.id%10=1 AND a.phone IS NOT NULL AND b.phone IS NOT NULL THEN 'changed_phone'
 WHEN a.variant=1 THEN a.noise ELSE b.noise END difficulty
 FROM d3_observations a JOIN d3_observations b USING(entity_id) WHERE a.record_id<b.record_id
UNION ALL
SELECT least(a.record_id,b.record_id),greatest(a.record_id,b.record_id),false,a.challenge
 FROM d3_observations a JOIN d3_observations b ON a.id+1=b.id
 WHERE a.id<200 AND a.id%2=0 AND a.variant=0 AND b.variant=0
UNION ALL
(SELECT a.record_id,b.record_id,false,'shared_city' FROM d3_observations a JOIN d3_observations b ON a.city=b.city AND a.country=b.country
 WHERE a.record_id<b.record_id AND a.entity_id<>b.entity_id AND a.variant=0 AND b.variant=0 AND NOT (a.id<200 AND b.id<200 AND a.group_key=b.group_key)
 ORDER BY hash(202612160302::BIGINT,a.record_id,b.record_id),a.record_id,b.record_id LIMIT 300)
UNION ALL
(SELECT a.record_id,b.record_id,false,'easy' FROM d3_observations a JOIN d3_observations b ON a.city<>b.city
 WHERE a.record_id<b.record_id AND a.entity_id<>b.entity_id AND a.variant=0 AND b.variant=0 AND NOT (a.id<200 AND b.id<200 AND a.group_key=b.group_key)
 ORDER BY hash(202612160302::BIGINT,a.record_id,b.record_id),a.record_id,b.record_id LIMIT 800);
CREATE TEMP TABLE d3_pairs AS SELECT 'D3P'||lpad(row_number() OVER(ORDER BY hash(202612160302::BIGINT,left_id,right_id),left_id,right_id)::VARCHAR,4,'0') pair_id,
 *, 'development_v3' split FROM d3_pair_candidates;
COPY (SELECT * FROM d3_pairs ORDER BY pair_id) TO 'test/data/text/match_dev_v3/customer_pairs.csv' (HEADER);
COPY (SELECT p.pair_id,p.left_id,p.right_id,a.person left_text,b.person right_text,p.is_match,
 CASE WHEN NOT p.is_match AND a.person=b.person THEN 'same_name_different_person'
 WHEN p.is_match AND a.person=b.person THEN 'unchanged_name' ELSE p.difficulty END difficulty,p.split
 FROM d3_pairs p JOIN d3_observations a ON a.record_id=p.left_id JOIN d3_observations b ON b.record_id=p.right_id ORDER BY pair_id)
 TO 'test/data/text/match_dev_v3/person_pairs.csv' (HEADER);
COPY (SELECT p.pair_id,p.left_id,p.right_id,
 concat_ws(', ',a.street,CASE WHEN a.unit IS NOT NULL THEN CASE WHEN a.country='DE' THEN 'Wohnung ' ELSE 'Flat ' END||a.unit END,a.postal_code,a.city,a.country) left_text,
 concat_ws(', ',b.street,CASE WHEN b.unit IS NOT NULL THEN CASE WHEN b.country='DE' THEN 'Wohnung ' ELSE 'Flat ' END||b.unit END,b.postal_code,b.city,b.country) right_text,
 a.address_entity_id=b.address_entity_id is_match,
 CASE WHEN a.address_entity_id=b.address_entity_id AND NOT p.is_match THEN 'shared_household'
 WHEN a.address_entity_id=b.address_entity_id AND a.street=b.street AND a.unit IS NOT DISTINCT FROM b.unit THEN 'unchanged_address'
 WHEN a.address_entity_id=b.address_entity_id AND (a.unit IS NULL OR b.unit IS NULL) THEN 'missing_unit'
 ELSE p.difficulty END difficulty,p.split
 FROM d3_pairs p JOIN d3_observations a ON a.record_id=p.left_id JOIN d3_observations b ON b.record_id=p.right_id ORDER BY pair_id)
 TO 'test/data/text/match_dev_v3/address_pairs.csv' (HEADER);
