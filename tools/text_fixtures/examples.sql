-- Reproducible random-looking review sample; no random() and no generator rerun.
.bail on
.mode csv
.separator "," "\n"
.nullvalue ""
.headers on
.print vendors.csv (20 rows)
SELECT * FROM read_csv('test/data/text/vendors.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;
.print vendors_truth.csv (20 rows)
SELECT * FROM read_csv('test/data/text/vendors_truth.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;
.print materials_catalogue.csv (20 rows)
SELECT * FROM read_csv('test/data/text/materials_catalogue.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,material_no,'review',0::BIGINT),material_no LIMIT 20;
.print materials_messy.csv (20 rows)
SELECT * FROM read_csv('test/data/text/materials_messy.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;
.print order_notes.jsonl (20 rows, spans included)
SELECT record_id,entity_id,split,language,locale,is_long,unicode_form,text,to_json(spans) spans FROM read_json('test/data/text/order_notes.jsonl') ORDER BY hash(20261212::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;
.print customers_mixed.csv (20 rows)
SELECT * FROM read_csv('test/data/text/customers_mixed.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,col_a,'review',0::BIGINT),col_a,col_b LIMIT 20;
.print customers_mixed_truth.csv (all 16 rows; fewer than 20 exist)
SELECT * FROM read_csv('test/data/text/customers_mixed_truth.csv',all_varchar=true) ORDER BY column_name;
.print gleif_de_sample.csv (20 rows)
SELECT * FROM read_csv('test/data/text/gleif_de_sample.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,lei,'review',0::BIGINT),lei LIMIT 20;
.print gleif_de_pairs.csv (20 rows)
SELECT * FROM read_csv('test/data/text/gleif_de_pairs.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,lei,'review',0::BIGINT),lei,variant_name,name_type LIMIT 20;
.print febrl1.csv (20 rows)
SELECT * FROM read_csv('test/data/text/febrl1.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,rec_id,'review',0::BIGINT),rec_id LIMIT 20;
.print customers_heldout.csv (20 rows)
SELECT * FROM read_csv('test/data/text/customers_heldout.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,entity_id,'review',0::BIGINT),entity_id LIMIT 20;
.print customers_heldout_truth.csv (all 15 rows)
SELECT * FROM read_csv('test/data/text/customers_heldout_truth.csv',all_varchar=true) ORDER BY column_name;
.print order_notes_windows.jsonl (20 long-note rows)
SELECT record_id,split,language,token_count,crossing_span_count,to_json(crossing_spans) crossing_spans
FROM read_json('test/data/text/order_notes_windows.jsonl') WHERE is_long
ORDER BY hash(20261212::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;
