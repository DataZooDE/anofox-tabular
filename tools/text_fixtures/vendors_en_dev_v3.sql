-- Authored synthetic English company names; development only. No public entities.
-- Two separate companies per root: similar brand, different business and IDs.
CREATE TEMP TABLE en_roots AS SELECT ord-1 root_row, root FROM unnest([
'Alderwick','Brackenmere','Cedarholt','Dunmere','Elmbridge','Fenwicke',
'Glenbrook','Hawkridge','Ironmere','Juniperford','Kestrelwick','Larchwell',
'Meadowcroft','Northcombe','Oakminster','Pinehaven','Quarryford','Ravensholt',
'Silvercombe','Thornhaven','Umberwick','Valehurst','Willowcombe','Yewridge',
'Ashbourne Vale','Birchwater','Copperholt','Driftwood Vale','Eastmarsh','Foxhaven',
'Granitewick','Heathercombe','Ivystone','Kingfisher Vale','Lindenbrook','Mossbridge',
'Newhaven Ridge','Ottercombe','Pebblewick','Redfern Vale','Stonehaven Brook','Timbermere',
'Upland Grove','Wrenbrook','Westhaven Vale','Yellowwood Ridge'
]) WITH ORDINALITY t(root,ord);
CREATE TEMP TABLE en_entities AS SELECT i, 'D3VEN'||lpad(i::VARCHAR,4,'0') entity_id,
 root_row,root, CASE WHEN i%2=0 THEN 'Industrial Services' ELSE 'Industrial Systems' END sector,
 ['Ltd','LLC','Inc','PLC','LLP'][1+pick(202612180501,i,'legal',0,5)] legal_form
 FROM (SELECT *,root_row*2+k i FROM en_roots CROSS JOIN range(2) t(k));
CREATE TEMP TABLE en_records AS SELECT 'D3VENR'||lpad((i*2+variant)::VARCHAR,4,'0') record_id,
 entity_id, root||' '||sector||' '||legal_form canonical_name,
 CASE WHEN variant=0 THEN root||' '||sector||' '||legal_form
 WHEN root_row%4=0 THEN root||' Ind. Services '||legal_form
 WHEN root_row%4=1 THEN upper(root||' '||sector||' '||legal_form)
 WHEN root_row%4=2 THEN root||' Industrial Servcies '||legal_form
 ELSE root||' '||sector||' '||CASE legal_form WHEN 'Ltd' THEN 'Limited' WHEN 'LLC' THEN 'Limited Liability Company'
 WHEN 'Inc' THEN 'Incorporated' WHEN 'PLC' THEN 'Public Limited Company' ELSE 'Limited Liability Partnership' END END name,
 legal_form,CASE WHEN variant=0 THEN 'canonical' ELSE ['abbreviation','case','typo','legal_form_expansion'][1+root_row%4] END noise,
 i,root_row,variant FROM en_entities CROSS JOIN range(2) t(variant) WHERE variant=0 OR i%2=0;
COPY (SELECT record_id,name,legal_form,'development_v3' split,'EN' language FROM en_records ORDER BY record_id)
 TO 'test/data/text/match_dev_v3/vendors_en.csv' (HEADER);
COPY (SELECT record_id,entity_id,noise FROM en_records ORDER BY record_id)
 TO 'test/data/text/match_dev_v3/vendors_en_truth.csv' (HEADER);
COPY (SELECT entity_id,root_row source_row,root authored_root,sector,legal_form,'202612180501' generation_seed FROM en_entities ORDER BY entity_id)
 TO 'test/data/text/match_dev_v3/vendor_en_entities.csv' (HEADER);
CREATE TEMP TABLE en_pairs AS
 SELECT a.record_id left_id,b.record_id right_id,true is_match,b.noise difficulty
 FROM en_records a JOIN en_records b ON a.entity_id=b.entity_id AND a.variant=0 AND b.variant=1
 UNION ALL
 SELECT a.record_id,b.record_id,false,
 CASE k WHEN 0 THEN 'similar_brand_different_business' WHEN 1 THEN 'shared_sector' ELSE 'easy' END
 FROM en_records a CROSS JOIN range(3) t(k) JOIN en_records b
 ON b.i=CASE k WHEN 0 THEN a.i+1 WHEN 1 THEN ((a.root_row+1)%46)*2 ELSE ((a.root_row+23)%46)*2+1 END AND b.variant=0
 WHERE a.variant=0 AND a.i%2=0;
COPY (SELECT 'D3VENP'||lpad(row_number() OVER(ORDER BY p.is_match DESC,p.difficulty,p.left_id)::VARCHAR,4,'0') pair_id,
 left_id,right_id,a.name left_text,b.name right_text,p.is_match,p.difficulty,'development_v3' split
 FROM en_pairs p JOIN en_records a ON a.record_id=p.left_id JOIN en_records b ON b.record_id=p.right_id
 ORDER BY pair_id) TO 'test/data/text/match_dev_v3/vendor_en_pairs.csv' (HEADER);
