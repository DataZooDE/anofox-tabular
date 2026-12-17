.bail on
SET threads=1;
.mode markdown
SELECT count(*) records,count(DISTINCT entity_id) entities,count(*) FILTER(WHERE n>1) duplicate_observations FROM
 (SELECT *,count(*) OVER(PARTITION BY entity_id) n FROM read_csv('test/data/text/match_dev_v3/customers_truth.csv'));
SELECT difficulty,is_match,count(*) pairs FROM read_csv('test/data/text/match_dev_v3/customer_pairs.csv') GROUP BY ALL ORDER BY ALL;
SELECT 'person' pair_set,is_match,count(*) pairs FROM read_csv('test/data/text/match_dev_v3/person_pairs.csv') GROUP BY is_match
 UNION ALL SELECT 'address',is_match,count(*) FROM read_csv('test/data/text/match_dev_v3/address_pairs.csv') GROUP BY is_match;
SELECT language,count(*) records,count(*) FILTER(WHERE phone IS NULL) missing_phone,count(*) FILTER(WHERE email IS NULL) missing_email,
 count(*) FILTER(WHERE unit IS NULL) missing_unit,count(*) FILTER(WHERE company IS NOT NULL) b2b,
 count(*) FILTER(WHERE iban IS NOT NULL) with_iban FROM read_csv('test/data/text/match_dev_v3/customers.csv') GROUP BY language ORDER BY language;
SELECT link_class,is_match,count(*) pairs,count(DISTINCT lei) left_entities FROM read_csv('test/data/text/match_dev_v3/company_pairs.csv')
 JOIN read_csv('test/data/text/match_dev_v3/company_link_truth.csv') USING(pair_id) GROUP BY ALL ORDER BY ALL;
SELECT difficulty,count(*) pairs FROM read_csv('test/data/text/match_dev_v3/company_difficulty.csv') GROUP BY difficulty ORDER BY difficulty;
SELECT entity_domain,count(*) entities FROM read_csv('test/data/text/match_dev_v3/exclusions.csv') GROUP BY entity_domain ORDER BY entity_domain;
.read tools/text_fixtures/summary_materials_dev_v3.sql
