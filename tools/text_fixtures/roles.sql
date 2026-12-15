-- Actual generated schemas, not a second hand-maintained column list.
CREATE OR REPLACE TEMP TABLE fixture_columns AS SELECT regexp_extract(filename,'[^/]+$') file,c AS column_name
FROM read_text('test/data/text/*.csv'),unnest(string_split(split_part(content,chr(10),1),',')) u(c)
WHERE NOT ends_with(filename,'/columns.csv') AND NOT ends_with(filename,'/baseline_scores.csv');
INSERT INTO fixture_columns SELECT 'order_notes.jsonl',column_name FROM (DESCRIBE SELECT * FROM read_json('test/data/text/order_notes.jsonl'));
INSERT INTO fixture_columns SELECT 'order_notes_windows.jsonl',column_name FROM (DESCRIBE SELECT * FROM read_json('test/data/text/order_notes_windows.jsonl'));
INSERT INTO fixture_columns SELECT 'order_notes_heldout2.jsonl',column_name FROM (DESCRIBE SELECT * FROM read_json('test/data/text/order_notes_heldout2.jsonl'));
INSERT INTO fixture_columns SELECT 'order_notes_heldout2_windows.jsonl',column_name FROM (DESCRIBE SELECT * FROM read_json('test/data/text/order_notes_heldout2_windows.jsonl'));
COPY (SELECT file,column_name AS "column",CASE
 WHEN ends_with(file,'_truth.csv') OR file IN ('materials_cases.csv','materials_cases_heldout2.csv','materials_cases_heldout3.csv','materials_cases_heldout4.csv','materials_cases_heldout5.csv','vendors_hard_negatives.csv','vendors_heldout2_hard_negatives.csv','vendors_heldout3_hard_negatives.csv','vendors_heldout4_hard_negatives.csv','vendors_heldout5_hard_negatives.csv','order_notes_windows.jsonl','order_notes_heldout2_windows.jsonl') THEN 'label'
 WHEN column_name IN ('record_id','pair_id','split','language','locale','country','is_long','unicode_form','template_id') AND file IN ('order_notes.jsonl','order_notes_heldout2.jsonl') THEN 'metadata'
 WHEN column_name IN ('record_id','pair_id','split','language') THEN 'metadata'
 WHEN column_name IN ('pair_kind','token_overlap') THEN 'label'
 WHEN column_name IN ('entity_id','material_no','cross_language','spans','is_match','is_rename','name_type','lei','other_lei') AND file NOT IN ('materials_catalogue.csv','gleif_de_sample.csv','gleif_de_sample_heldout2.csv','gleif_de_sample_heldout3.csv','gleif_de_sample_heldout4.csv','gleif_de_sample_heldout5.csv') THEN 'label'
 ELSE 'input' END role FROM fixture_columns ORDER BY file,column_name)
TO 'test/data/text/columns.csv' (HEADER);
