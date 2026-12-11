-- Optional integration: load a compatible local anofox_tabular build first.
-- DATAZOO_DISABLE_TELEMETRY=1 duckdb -unsigned -cmd "LOAD 'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension';" < tools/text_fixtures/check_extension.sql
.bail on
SELECT CASE WHEN count(*)=0 THEN true ELSE error('Generated EU VAT failed anofox syntax validation') END
FROM read_csv('test/data/text/vendors.csv',all_varchar=true)
WHERE country IN ('DE','AT','PL','CZ','IT') AND vat IS NOT NULL AND NOT coalesce(vat_is_valid_syntax(vat),false);
-- There is no public IBAN validation SQL function in the current extension.
-- check.sql therefore verifies IBAN length and MOD 97 directly in plain SQL.
