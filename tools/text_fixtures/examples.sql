-- Hash-sampled review rows, independent seed 20261212.
.bail on
SET threads=4;
.mode csv
.separator "," "\n"
.nullvalue ""
.headers on
.print columns.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/columns.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"file","column","role"),"file","column","role" LIMIT 20;
.print customers_heldout.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/customers_heldout.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"col_a","col_b","col_c","col_d","col_e","col_f","col_g","col_h","col_i","col_j","col_k","col_l","entity_id","split","language"),"col_a","col_b","col_c","col_d","col_e","col_f","col_g","col_h","col_i","col_j","col_k","col_l","entity_id","split","language" LIMIT 20;
.print customers_heldout_b.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/customers_heldout_b.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"field_q","field_b","field_x","field_r","field_k","field_z","field_d","field_t","field_j","field_n","field_w","field_c","entity_id","split","language"),"field_q","field_b","field_x","field_r","field_k","field_z","field_d","field_t","field_j","field_n","field_w","field_c","entity_id","split","language" LIMIT 20;
.print customers_heldout_b_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/customers_heldout_b_truth.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"column_name","semantic_type"),"column_name","semantic_type" LIMIT 20;
.print customers_heldout_c.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/customers_heldout_c.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"attr_07","attr_12","attr_03","attr_09","attr_02","attr_11","attr_04","attr_08","attr_01","attr_06","attr_05","attr_10","entity_id","split","language"),"attr_07","attr_12","attr_03","attr_09","attr_02","attr_11","attr_04","attr_08","attr_01","attr_06","attr_05","attr_10","entity_id","split","language" LIMIT 20;
.print customers_heldout_c_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/customers_heldout_c_truth.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"column_name","semantic_type"),"column_name","semantic_type" LIMIT 20;
.print customers_heldout_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/customers_heldout_truth.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"column_name","semantic_type"),"column_name","semantic_type" LIMIT 20;
.print customers_mixed.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/customers_mixed.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"col_a","col_b","col_c","col_d","col_e","col_f","col_g","col_h","col_i","col_j","col_k","col_l","col_m","entity_id","split","language"),"col_a","col_b","col_c","col_d","col_e","col_f","col_g","col_h","col_i","col_j","col_k","col_l","col_m","entity_id","split","language" LIMIT 20;
.print customers_mixed_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/customers_mixed_truth.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"column_name","semantic_type"),"column_name","semantic_type" LIMIT 20;
.print febrl1.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/febrl1.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"record_id","given_name","surname","street_number","address_1","address_2","suburb","postcode","state","date_of_birth","soc_sec_id","split"),"record_id","given_name","surname","street_number","address_1","address_2","suburb","postcode","state","date_of_birth","soc_sec_id","split" LIMIT 20;
.print febrl1_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/febrl1_truth.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"record_id","entity_id"),"record_id","entity_id" LIMIT 20;
.print gleif_de_pairs.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/gleif_de_pairs.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"pair_id","lei","other_lei","legal_name","variant_name","name_type","is_match","is_rename","split"),"pair_id","lei","other_lei","legal_name","variant_name","name_type","is_match","is_rename","split" LIMIT 20;
.print gleif_de_sample.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/gleif_de_sample.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"lei","legal_name","legal_address","city","postal_code","split"),"lei","legal_name","legal_address","city","postal_code","split" LIMIT 20;
.print materials_cases.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/materials_cases.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"record_id","product_en","substance_en","dimension","spec","family"),"record_id","product_en","substance_en","dimension","spec","family" LIMIT 20;
.print materials_catalogue.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/materials_catalogue.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"material_no","canonical_en","canonical_de","material_group"),"material_no","canonical_en","canonical_de","material_group" LIMIT 20;
.print materials_messy.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/materials_messy.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"record_id","language","description","material_no","entity_id","split","cross_language"),"record_id","language","description","material_no","entity_id","split","cross_language" LIMIT 20;
.print vendors.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"record_id","name","legal_form","street","house_no","postal_code","city","country","vat","iban","phone","email","split"),"record_id","name","legal_form","street","house_no","postal_code","city","country","vat","iban","phone","email","split" LIMIT 20;
.print vendors_hard_negatives.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_hard_negatives.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"group_id","kind","entity_id","split"),"group_id","kind","entity_id","split" LIMIT 20;
.print vendors_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_truth.csv',all_varchar=true) ORDER BY hash(20261212::BIGINT,"record_id","entity_id"),"record_id","entity_id" LIMIT 20;
.print order_notes.jsonl (20 complete rows)
SELECT * FROM read_json('test/data/text/order_notes.jsonl') ORDER BY hash(20261212::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;
.print order_notes_windows.jsonl (20 complete rows)
SELECT * FROM read_json('test/data/text/order_notes_windows.jsonl') ORDER BY hash(20261212::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;
.print order_notes.jsonl (20 long-note rows)
SELECT * FROM read_json('test/data/text/order_notes.jsonl') WHERE is_long ORDER BY hash(20261212::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;

.print order_notes_heldout2.jsonl (20 complete rows; no model outputs)
SELECT * FROM read_json('test/data/text/order_notes_heldout2.jsonl') ORDER BY hash(20261220::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;
.print order_notes_heldout2_windows.jsonl (20 complete rows; tokenizer audit)
SELECT * FROM read_json('test/data/text/order_notes_heldout2_windows.jsonl') ORDER BY hash(20261220::BIGINT,record_id,'review',0::BIGINT),record_id LIMIT 20;

-- Fresh matching split review: independent seed 20261222; no model outputs.
.print materials_messy_heldout2.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/materials_messy_heldout2.csv',all_varchar=true) ORDER BY hash(20261222::BIGINT,"record_id","language","description","material_no","entity_id","split","cross_language"),"record_id","language","description","material_no","entity_id","split","cross_language" LIMIT 20;
.print materials_cases_heldout2.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/materials_cases_heldout2.csv',all_varchar=true) ORDER BY hash(20261222::BIGINT,"record_id","product_en","substance_en","dimension","spec","family"),"record_id","product_en","substance_en","dimension","spec","family" LIMIT 20;
.print vendors_heldout2.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout2.csv',all_varchar=true) ORDER BY hash(20261222::BIGINT,"record_id","name","legal_form","street","house_no","postal_code","city","country","vat","iban","phone","email","split"),"record_id","name","legal_form","street","house_no","postal_code","city","country","vat","iban","phone","email","split" LIMIT 20;
.print vendors_heldout2_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout2_truth.csv',all_varchar=true) ORDER BY hash(20261222::BIGINT,"record_id","entity_id"),"record_id","entity_id" LIMIT 20;
.print vendors_heldout2_hard_negatives.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout2_hard_negatives.csv',all_varchar=true) ORDER BY hash(20261222::BIGINT,"group_id","kind","entity_id","split"),"group_id","kind","entity_id","split" LIMIT 20;
.print gleif_de_sample_heldout2.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/gleif_de_sample_heldout2.csv',all_varchar=true) ORDER BY hash(20261222::BIGINT,"lei","legal_name","legal_address","city","postal_code","split"),"lei","legal_name","legal_address","city","postal_code","split" LIMIT 20;
.print gleif_de_pairs_heldout2.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout2.csv',all_varchar=true) ORDER BY hash(20261222::BIGINT,"pair_id","lei","other_lei","legal_name","variant_name","name_type","is_match","is_rename","split","pair_kind","token_overlap"),"pair_id","lei","other_lei","legal_name","variant_name","name_type","is_match","is_rename","split","pair_kind","token_overlap" LIMIT 20;

-- Fresh matching split review: independent seed 20261224; no model outputs.
.print materials_messy_heldout3.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/materials_messy_heldout3.csv',all_varchar=true) ORDER BY hash(20261224::BIGINT,"record_id","language","description","material_no","entity_id","split","cross_language"),"record_id","language","description","material_no","entity_id","split","cross_language" LIMIT 20;
.print materials_cases_heldout3.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/materials_cases_heldout3.csv',all_varchar=true) ORDER BY hash(20261224::BIGINT,"record_id","product_en","substance_en","dimension","spec","family"),"record_id","product_en","substance_en","dimension","spec","family" LIMIT 20;
.print vendors_heldout3.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout3.csv',all_varchar=true) ORDER BY hash(20261224::BIGINT,"record_id","name","legal_form","street","house_no","postal_code","city","country","vat","iban","phone","email","split"),"record_id","name","legal_form","street","house_no","postal_code","city","country","vat","iban","phone","email","split" LIMIT 20;
.print vendors_heldout3_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout3_truth.csv',all_varchar=true) ORDER BY hash(20261224::BIGINT,"record_id","entity_id"),"record_id","entity_id" LIMIT 20;
.print vendors_heldout3_hard_negatives.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout3_hard_negatives.csv',all_varchar=true) ORDER BY hash(20261224::BIGINT,"group_id","kind","entity_id","split"),"group_id","kind","entity_id","split" LIMIT 20;
.print gleif_de_sample_heldout3.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/gleif_de_sample_heldout3.csv',all_varchar=true) ORDER BY hash(20261224::BIGINT,"lei","legal_name","legal_address","city","postal_code","split"),"lei","legal_name","legal_address","city","postal_code","split" LIMIT 20;
.print gleif_de_pairs_heldout3.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout3.csv',all_varchar=true) ORDER BY hash(20261224::BIGINT,"pair_id","lei","other_lei","legal_name","variant_name","name_type","is_match","is_rename","split","pair_kind","token_overlap"),"pair_id","lei","other_lei","legal_name","variant_name","name_type","is_match","is_rename","split","pair_kind","token_overlap" LIMIT 20;

-- Fresh matching split review: independent seed 20261228; no model outputs.
.print materials_messy_heldout4.csv original group (20 rows)
SELECT * FROM read_csv('test/data/text/materials_messy_heldout4.csv',all_varchar=true) WHERE record_id[4:]::INTEGER<=1260 ORDER BY hash(20261228::BIGINT,"record_id","language","description","material_no","entity_id","split","cross_language"),"record_id","language","description","material_no","entity_id","split","cross_language" LIMIT 20;
.print materials_cases_heldout4.csv original group (20 rows)
SELECT * FROM read_csv('test/data/text/materials_cases_heldout4.csv',all_varchar=true) WHERE record_id[4:]::INTEGER<=1260 ORDER BY hash(20261228::BIGINT,"record_id","product_en","substance_en","dimension","spec","family"),"record_id","product_en","substance_en","dimension","spec","family" LIMIT 20;
.print vendors_heldout4.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout4.csv',all_varchar=true) ORDER BY hash(20261228::BIGINT,"record_id","name","legal_form","street","house_no","postal_code","city","country","vat","iban","phone","email","split"),"record_id","name","legal_form","street","house_no","postal_code","city","country","vat","iban","phone","email","split" LIMIT 20;
.print vendors_heldout4_truth.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout4_truth.csv',all_varchar=true) ORDER BY hash(20261228::BIGINT,"record_id","entity_id"),"record_id","entity_id" LIMIT 20;
.print vendors_heldout4_hard_negatives.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/vendors_heldout4_hard_negatives.csv',all_varchar=true) ORDER BY hash(20261228::BIGINT,"group_id","kind","entity_id","split"),"group_id","kind","entity_id","split" LIMIT 20;
.print gleif_de_sample_heldout4.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/gleif_de_sample_heldout4.csv',all_varchar=true) ORDER BY hash(20261228::BIGINT,"lei","legal_name","legal_address","city","postal_code","split"),"lei","legal_name","legal_address","city","postal_code","split" LIMIT 20;
.print gleif_de_pairs_heldout4.csv (20 rows, or all if smaller)
SELECT * FROM read_csv('test/data/text/gleif_de_pairs_heldout4.csv',all_varchar=true) ORDER BY hash(20261228::BIGINT,"pair_id","lei","other_lei","legal_name","variant_name","name_type","is_match","is_rename","split","pair_kind","token_overlap"),"pair_id","lei","other_lei","legal_name","variant_name","name_type","is_match","is_rename","split","pair_kind","token_overlap" LIMIT 20;

-- Amendment review seed 20261230; groups are never pooled.
.print materials_messy_heldout4.csv messy-specification group (20 rows)
SELECT * FROM read_csv('test/data/text/materials_messy_heldout4.csv',all_varchar=true) WHERE record_id[4:]::INTEGER>1260 ORDER BY hash(20261230::BIGINT,"record_id","language","description","material_no","entity_id","split","cross_language"),"record_id","language","description","material_no","entity_id","split","cross_language" LIMIT 20;
.print materials_cases_heldout4.csv messy-specification group (20 rows)
SELECT * FROM read_csv('test/data/text/materials_cases_heldout4.csv',all_varchar=true) WHERE record_id[4:]::INTEGER>1260 ORDER BY hash(20261230::BIGINT,"record_id","product_en","substance_en","dimension","spec","family"),"record_id","product_en","substance_en","dimension","spec","family" LIMIT 20;
.print materials_spec_heldout4_truth.csv (20 rows)
SELECT * FROM read_csv('test/data/text/materials_spec_heldout4_truth.csv',all_varchar=true) ORDER BY hash(20261230::BIGINT,record_id),record_id LIMIT 20;
