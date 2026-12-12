-- Regression checks for the reviewed shortcuts and related simple rules.
.read tools/text_fixtures/baselines.sql
SELECT assert_ok(count(*)=0,'phone baseline below .8 F1 with false positives and false negatives',list(struct_pack(split:=split,f1:=f1,fp:=fp,fn:=fn))) FROM baseline_report WHERE baseline='vendor_phone' AND (f1>=.8 OR fp=0 OR fn=0);
SELECT assert_ok(count(*)=0,'review marker and best single-token regex fail to separate no-matches',list(struct_pack(baseline:=baseline,f1:=f1))) FROM baseline_report WHERE baseline LIKE 'material_%' AND f1>=.65;
SELECT assert_ok(count(*) FILTER(WHERE substr(record_id,2)=substr(material_no,5))<10,'material numeric ID no longer gives gold',count(*) FILTER(WHERE substr(record_id,2)=substr(material_no,5))) FROM messy;
CREATE TEMP TABLE id_targets AS
SELECT 'material_null' task,substr(record_id,2)::INTEGER id,material_no IS NULL gold FROM messy
UNION ALL SELECT 'note_empty',substr(record_id,2)::INTEGER,len(spans)=0 FROM notes
UNION ALL SELECT 'note_long',substr(record_id,2)::INTEGER,is_long FROM notes;
CREATE TEMP TABLE id_scores AS
WITH rules AS (SELECT task,k,'threshold' rule,id>=k prediction,gold FROM id_targets,range(1001) r(k)
 UNION ALL SELECT task,k,'mod10',id%10=k,gold FROM id_targets,range(10) r(k)),
counts AS (SELECT task,rule,k,count(*) FILTER(WHERE gold AND prediction) tp,count(*) FILTER(WHERE NOT gold AND prediction) fp,count(*) FILTER(WHERE gold AND NOT prediction) fn,count(*) FILTER(WHERE NOT gold AND NOT prediction) tn FROM rules GROUP BY task,rule,k)
SELECT task,max(greatest(f1(tp,fp,fn),f1(fn,tn,tp))) best_f1 FROM counts GROUP BY task;
SELECT assert_ok(max(best_f1)<.5,'no ID threshold or modulo-10 rule predicts material null / note empty / long labels',list(struct_pack(task:=task,f1:=best_f1))) FROM id_scores;
SELECT assert_ok(count(*)=0,'Febrl IDs contain no original gold key',count(*)) FROM febrl WHERE NOT regexp_full_match(record_id,'F[0-9]{4}');
SELECT assert_ok(count(*)=0,'Febrl truth complete',count(*)) FROM febrl f FULL JOIN read_csv('test/data/text/febrl1_truth.csv',all_varchar=true) t USING(record_id) WHERE f.record_id IS NULL OR t.entity_id IS NULL;
SELECT assert_ok(count(*) FILTER(WHERE abs(a.record_id[2:]::INTEGER-b.record_id[2:]::INTEGER)=1)<20,'Febrl adjacent IDs do not identify duplicate pairs',count(*) FILTER(WHERE abs(a.record_id[2:]::INTEGER-b.record_id[2:]::INTEGER)=1)) FROM read_csv('test/data/text/febrl1_truth.csv',all_varchar=true) a JOIN read_csv('test/data/text/febrl1_truth.csv',all_varchar=true) b ON a.entity_id=b.entity_id AND a.record_id<b.record_id;
CREATE TEMP VIEW hard AS SELECT * FROM read_csv('test/data/text/vendors_hard_negatives.csv');
SELECT assert_ok(count(*)=4 AND min(n)>=2,'both kinds of hard-negative group in both splits',count(*)) FROM (SELECT split,kind,count(DISTINCT entity_id) n FROM hard GROUP BY split,kind);
SELECT assert_ok(count(*)=0,'hard-negative keys and split resolve',count(*)) FROM hard h LEFT JOIN (SELECT DISTINCT entity_id,split FROM baseline_vendors) v USING(entity_id,split) WHERE v.entity_id IS NULL;
SELECT assert_ok(count(*)=0,'unplanned name and city collisions absent',count(*)) FROM baseline_vendors a JOIN baseline_vendors b ON a.entity_id<b.entity_id AND a.name=b.name AND a.city=b.city WHERE NOT EXISTS (SELECT 1 FROM hard x JOIN hard y USING(group_id) WHERE x.entity_id=a.entity_id AND y.entity_id=b.entity_id);
SELECT assert_ok(count(*)=0,'email slugs never collide across companies',count(*)) FROM (SELECT email,count(DISTINCT entity_id) n FROM baseline_vendors WHERE email IS NOT NULL GROUP BY email HAVING n>1);
SELECT assert_ok(count(*)=0,'CZ first VAT digit restricted to corporate range',count(*)) FROM vendors WHERE country='CZ' AND vat IS NOT NULL AND NOT regexp_full_match(vat,'CZ[1-8][0-9]{7}');
CREATE TEMP VIEW cases AS SELECT * FROM read_csv('test/data/text/materials_cases.csv',all_varchar=true);
SELECT assert_ok(count(*)=600 AND count(DISTINCT record_id)=600,'material case truth complete',count(*)) FROM cases JOIN messy USING(record_id);
SELECT assert_ok(count(*)=0,'no-match tuples absent from matched catalogue tuples',count(*)) FROM cases a JOIN messy m USING(record_id) JOIN cases b ON a.product_en=b.product_en AND a.substance_en=b.substance_en AND a.dimension=b.dimension AND a.spec=b.spec AND b.family='matched' WHERE m.material_no IS NULL;
SELECT assert_ok(count(*)=0,'every no-match component is familiar',count(*)) FROM cases c WHERE family<>'matched' AND (
 NOT EXISTS(SELECT 1 FROM cases x WHERE x.family='matched' AND x.product_en=c.product_en) OR NOT EXISTS(SELECT 1 FROM cases x WHERE x.family='matched' AND x.substance_en=c.substance_en)
 OR NOT EXISTS(SELECT 1 FROM cases x WHERE x.family='matched' AND x.dimension=c.dimension) OR NOT EXISTS(SELECT 1 FROM cases x WHERE x.family='matched' AND x.spec=c.spec));
SELECT assert_ok(count(*)=2 AND min(n)=30 AND max(n)=30,'separate no-match families, 30 per split',count(*)) FROM (SELECT split,family,count(*) n FROM cases JOIN messy USING(record_id) WHERE family<>'matched' GROUP BY split,family HAVING (split='validation' AND family='dimension') OR (split='heldout' AND family='substance'));
SELECT assert_ok(count(*)=0,'negative note text never crosses splits',count(*)) FROM notes a JOIN notes b ON a.split<>b.split AND a.text=b.text WHERE len(a.spans)=0;
SELECT assert_ok(count(*)=0,'template IDs never cross splits',count(*)) FROM (SELECT template_id,count(DISTINCT split) n FROM notes GROUP BY template_id HAVING n>1);
-- Compare actual surfaces after NFC, so normalization alone cannot manufacture novelty.
SELECT assert_ok(count(*)=0,'held-out cities postcodes units materials unseen in validation',count(*)) FROM span_gold h JOIN span_gold v ON h.label=v.label AND nfc_normalize(h.surface)=nfc_normalize(v.surface) WHERE h.split='heldout' AND v.split='validation' AND h.label IN ('city','postal_code','unit','material');
SELECT assert_ok(count(*)=4 AND min(n)>50,'substantial unseen held-out surface coverage',count(*)) FROM (SELECT label,count(*) n FROM span_gold WHERE split='heldout' AND label IN ('city','postal_code','unit','material') GROUP BY label);
SELECT assert_ok(count(*)=2 AND min(n)>=3,'each split exercises different label orders',count(*)) FROM (SELECT split,count(DISTINCT list_transform(spans,lambda s:s.label)) n FROM notes WHERE len(spans)>0 AND NOT is_long GROUP BY split);
SELECT assert_ok(count(*)=2 AND min(front)>0 AND min(late)>0,'long addresses occur early and late in both splits',count(*)) FROM (SELECT split,count(*) FILTER(WHERE s.start<strlen(text)/4) front,count(*) FILTER(WHERE s.start>strlen(text)*.75) late FROM notes,unnest(spans) u(s) WHERE is_long AND s.label='street' GROUP BY split);
SELECT assert_ok(count(*)=0,'clean sentence spacing in notes',count(*)) FROM notes WHERE contains(text,'  ') OR regexp_matches(text,'benötigen wir [0-9]{2}\\.');
SELECT assert_ok(count(DISTINCT col_l)>=30,'customer notes have at least 30 values',count(DISTINCT col_l)) FROM customers;
CREATE TEMP VIEW customer_b AS SELECT * FROM read_csv('test/data/text/customers_heldout_b.csv',all_varchar=true);
CREATE TEMP VIEW customer_c AS SELECT * FROM read_csv('test/data/text/customers_heldout_c.csv',all_varchar=true);
SELECT assert_ok(count(*)=120 AND count(DISTINCT entity_id)=120 AND bool_and(split='heldout'),'two further held-out extracts',count(*)) FROM (SELECT entity_id,split FROM customer_b UNION ALL SELECT entity_id,split FROM customer_c);
SELECT assert_ok(count(*)=0,'customer batches disjoint',count(*)) FROM (SELECT entity_id FROM customers UNION ALL SELECT entity_id FROM customers_heldout UNION ALL SELECT entity_id FROM customer_b UNION ALL SELECT entity_id FROM customer_c) GROUP BY entity_id HAVING count(*)>1;
SELECT assert_ok(count(*)=0,'new batches share hash allocation',count(*)) FROM (SELECT entity_id,split FROM customer_b UNION ALL SELECT entity_id,split FROM customer_c) WHERE split<>entity_split('vendor',entity_id);
SELECT assert_ok(count(*)=0,'all customer languages agree with country',count(*)) FROM (SELECT col_f country,language FROM customers UNION ALL SELECT col_k,language FROM customers_heldout UNION ALL SELECT field_b,language FROM customer_b UNION ALL SELECT attr_10,language FROM customer_c) WHERE language<>country_language(country);
SELECT assert_ok(list_sort(list(column_name))=(SELECT list_sort(list(column_name)) FROM read_csv('test/data/text/customers_heldout_b_truth.csv')),'batch B truth complete',count(*)) FROM (DESCRIBE customer_b);
SELECT assert_ok(list_sort(list(column_name))=(SELECT list_sort(list(column_name)) FROM read_csv('test/data/text/customers_heldout_c_truth.csv')),'batch C truth complete',count(*)) FROM (DESCRIBE customer_c);
SELECT assert_ok(list_sort(list(column_name))=list_sort(['lei','legal_name','legal_address','city','postal_code','split']),'GLEIF reference has no aliases or person fields',list(column_name)) FROM (DESCRIBE gleif);
SELECT assert_ok(count(*)=0,'GLEIF reference split follows entity hash',count(*)) FROM gleif WHERE split<>entity_split('gleif',lei);
SELECT assert_ok(count(*)=0,'held-out alias answers absent from validation reference',count(*)) FROM gleif_pairs p JOIN gleif g ON lower(p.variant_name)=lower(g.legal_name) WHERE p.split='heldout' AND p.is_match::BOOLEAN AND g.split='validation';
SELECT assert_ok(count(*)=314 AND count(*) FILTER(WHERE is_match::BOOLEAN)=157 AND count(*) FILTER(WHERE is_rename::BOOLEAN)>0,'GLEIF positives negatives and renames',count(*)) FROM gleif_pairs;
SELECT assert_ok(count(*)=0,'both GLEIF pair members share split',count(*)) FROM gleif_pairs WHERE split<>entity_split('gleif',lei) OR split<>entity_split('gleif',other_lei);
SELECT assert_ok(count(*)=0,'GLEIF positive aliases exactly cover source',count(*)) FROM (SELECT lei,a.name variant_name,a.type name_type FROM read_json('tools/text_fixtures/sources/gleif_de.jsonl'),unnest(other_names) u(a) WHERE a.name<>legal_name) e FULL JOIN (SELECT * FROM gleif_pairs WHERE is_match::BOOLEAN) p USING(lei,variant_name,name_type) WHERE e.lei IS NULL OR p.lei IS NULL;
SELECT assert_ok(count(*)=0,'sampled negatives share city or legal form',count(*)) FROM gleif_pairs p JOIN read_json('tools/text_fixtures/sources/gleif_de.jsonl') a ON p.lei=a.lei JOIN read_json('tools/text_fixtures/sources/gleif_de.jsonl') b ON p.other_lei=b.lei WHERE NOT p.is_match::BOOLEAN AND (a.lei=b.lei OR (a.city<>b.city AND a.legal_form<>b.legal_form));
CREATE TEMP TABLE actual_columns AS SELECT regexp_extract(filename,'[^/]+$') file,c AS column_name FROM read_text('test/data/text/*.csv'),unnest(string_split(split_part(content,chr(10),1),',')) u(c) WHERE NOT ends_with(filename,'/columns.csv');
INSERT INTO actual_columns SELECT 'order_notes.jsonl',column_name FROM (DESCRIBE notes);
INSERT INTO actual_columns SELECT 'order_notes_windows.jsonl',column_name FROM (DESCRIBE windows);
INSERT INTO actual_columns SELECT 'order_notes_heldout2.jsonl',column_name FROM (DESCRIBE SELECT * FROM read_json('test/data/text/order_notes_heldout2.jsonl'));
INSERT INTO actual_columns SELECT 'order_notes_heldout2_windows.jsonl',column_name FROM (DESCRIBE SELECT * FROM read_json('test/data/text/order_notes_heldout2_windows.jsonl'));
SELECT assert_ok(count(*)=0,'role manifest complete and valid',count(*)) FROM actual_columns a FULL JOIN read_csv('test/data/text/columns.csv') c ON a.file=c.file AND a.column_name=c."column" WHERE a.file IS NULL OR c.file IS NULL OR c.role NOT IN ('input','label','metadata');
SELECT assert_ok(count(*)=0,'gold columns never exposed as input',count(*)) FROM read_csv('test/data/text/columns.csv') WHERE role='input' AND ("column" IN ('entity_id','cross_language','spans','is_match','is_rename','name_type','pair_kind','token_overlap') OR ends_with(file,'_truth.csv'));
SELECT * FROM baseline_report ORDER BY baseline,split,cohort;
SELECT * FROM id_scores ORDER BY task;
.read tools/text_fixtures/score_spans.sql
CREATE TEMP TABLE perfect_predictions AS SELECT record_id,label,start,"end" FROM span_gold WHERE split='heldout';
CREATE TEMP TABLE empty_predictions AS SELECT * FROM perfect_predictions LIMIT 0;
SELECT assert_ok(count(*)=3 AND min(f1)=1,'span scorer perfect predictions in all/seen/unseen cohorts',list(f1)) FROM score_span_predictions('perfect_predictions');
SELECT assert_ok(count(*)=3 AND max(f1)=0,'span scorer missing predictions in all/seen/unseen cohorts',list(f1)) FROM score_span_predictions('empty_predictions');
SELECT assert_ok(count(*)=2 AND min(n)=2,'hard-negative near-name challenge really appears on both sides',count(*)) FROM (
 SELECT h.split,count(DISTINCT CASE WHEN contains(v.name,'Pumpenbau') THEN 'Pumpenbau' WHEN contains(v.name,'Pumpen') THEN 'Pumpen' END) n FROM hard h JOIN baseline_vendors v USING(entity_id,split) WHERE kind='near-name' GROUP BY h.split);
SELECT assert_ok(count(*)=2 AND min(cities)=2 AND min(entities)=2,'same-name negatives are distinct cities in both splits',count(*)) FROM (
 SELECT h.split,count(DISTINCT v.city) cities,count(DISTINCT entity_id) entities FROM hard h JOIN baseline_vendors v USING(entity_id,split) WHERE kind='same-name-other-city' GROUP BY h.split);
SELECT assert_ok(count(*)=0,'all new customer city postcode tuples are real',count(*)) FROM (
 SELECT field_b country,field_w city,field_z postal_code FROM customer_b UNION ALL SELECT attr_10,attr_11,attr_05 FROM customer_c) c ANTI JOIN locations USING(country,city,postal_code);
SELECT assert_ok(count(*)=0,'new customer phones fit city prefix',count(*)) FROM customer_b b JOIN phone_areas a ON b.field_b=a.country AND b.field_w=a.city
WHERE NOT starts_with(regexp_replace(b.field_r,'[^0-9]','','g'),regexp_replace(a.international_prefix,'[^0-9]','','g'));
