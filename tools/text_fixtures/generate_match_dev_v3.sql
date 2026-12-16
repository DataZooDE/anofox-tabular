-- Development/practice data, not a blind exam. Run from repository root.
.bail on
SET threads=1;
SET TimeZone='UTC';
SELECT CASE WHEN version()='v2.0.1' THEN true ELSE error('Pin DuckDB 2.0.1') END;
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/dev_v3_macros.sql
.read tools/text_fixtures/match_heldout2_macros.sql
.read tools/text_fixtures/customers_dev_v3.sql
.read tools/text_fixtures/customer_pairs_dev_v3.sql
.read tools/text_fixtures/company_aliases_dev_v3.sql
.read tools/text_fixtures/materials_dev_v3.sql
.read tools/text_fixtures/material_pairs_dev_v3.sql
.read tools/text_fixtures/material_mapping_dev_v3.sql
.read tools/text_fixtures/vendors_en_dev_v3.sql
.read tools/text_fixtures/product_kind_dev_v3.sql
