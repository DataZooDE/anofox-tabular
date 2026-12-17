.bail on
SET threads=1;
SELECT CASE WHEN version()='v2.0.1' THEN true ELSE error('Pin DuckDB 2.0.1') END;
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/heldout7/heldout7_macros.sql
.read tools/text_fixtures/heldout7/customers_heldout7.sql
