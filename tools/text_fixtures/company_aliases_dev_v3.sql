-- GLEIF legal-to-trading-name aliases only; previous legal names remain source
-- evidence in the exclusion snapshot but are not substituted for aliases.
CREATE TEMP TABLE d3_gleif AS SELECT * FROM read_json('tools/text_fixtures/sources/match_dev_v3/gleif_candidates.jsonl');
CREATE TEMP TABLE d3_gleif_names AS SELECT lei,match_surface(legal_name) surface FROM d3_gleif
 UNION SELECT lei,match_surface(a.name) FROM d3_gleif,unnest(other_names) u(a);
CREATE TEMP TABLE d3_aliases AS SELECT DISTINCT lei,legal_name,a.name variant_name,a.type name_type
 FROM d3_gleif,unnest(other_names) u(a) WHERE a.name<>legal_name AND a.type<>'PREVIOUS_LEGAL_NAME';
CREATE TEMP TABLE d3_sector_candidates AS
SELECT a.lei,b.lei other_lei,a.legal_name,b.legal_name variant_name,sector,
 row_number() OVER(PARTITION BY a.lei,b.lei ORDER BY sector) sector_rank
 FROM d3_gleif a JOIN d3_gleif b ON a.lei<b.lei AND a.country=b.country,
 (VALUES ('immobilien'),('verwaltungs'),('holding')) words(sector)
 WHERE contains(lower(a.legal_name),sector) AND contains(lower(b.legal_name),sector)
 AND NOT EXISTS (SELECT 1 FROM d3_gleif_names x JOIN d3_gleif_names y USING(surface) WHERE x.lei=a.lei AND y.lei=b.lei);
CREATE TEMP TABLE d3_company_hard AS SELECT lei,other_lei,legal_name,variant_name,'sector_'||sector difficulty
 FROM d3_sector_candidates WHERE sector_rank=1
 QUALIFY row_number() OVER(PARTITION BY sector ORDER BY hash(202612160303::BIGINT,lei,other_lei),lei,other_lei)<=100;
CREATE TEMP TABLE d3_company_easy AS SELECT a.lei,b.lei other_lei,a.legal_name,b.legal_name variant_name,'easy' difficulty
 FROM d3_gleif a JOIN d3_gleif b ON a.lei<b.lei AND a.country<>b.country
 WHERE NOT EXISTS (SELECT 1 FROM d3_gleif_names x JOIN d3_gleif_names y USING(surface) WHERE x.lei=a.lei AND y.lei=b.lei)
 ORDER BY hash(202612160303::BIGINT,a.lei,b.lei),a.lei,b.lei
 LIMIT (3*(SELECT count(*) FROM d3_aliases)-(SELECT count(*) FROM d3_company_hard));
CREATE TEMP TABLE d3_company_pairs AS
WITH pairs AS (
 SELECT lei,lei other_lei,legal_name,variant_name,name_type,true is_match,'source_alias' difficulty FROM d3_aliases
 UNION ALL SELECT lei,other_lei,legal_name,variant_name,'SAMPLED_NEGATIVE',false,difficulty FROM d3_company_hard
 UNION ALL SELECT lei,other_lei,legal_name,variant_name,'SAMPLED_NEGATIVE',false,difficulty FROM d3_company_easy
)
SELECT 'D3G'||lpad(row_number() OVER(ORDER BY hash(202612160303::BIGINT,lei,other_lei,variant_name,name_type),lei,other_lei,variant_name,name_type)::VARCHAR,5,'0') pair_id,
 *,false is_rename,'development_v3' split,CASE WHEN is_match THEN 'alias' ELSE 'negative' END pair_kind,NULL::DOUBLE token_overlap FROM pairs;
COPY (SELECT * EXCLUDE(difficulty) FROM d3_company_pairs ORDER BY pair_id)
 TO 'test/data/text/match_dev_v3/company_pairs.csv' (HEADER);
COPY (SELECT pair_id,difficulty FROM d3_company_pairs ORDER BY pair_id)
 TO 'test/data/text/match_dev_v3/company_difficulty.csv' (HEADER);
COPY (SELECT lei,legal_name,legal_address,city,postal_code,'development_v3' split FROM d3_gleif ORDER BY lei)
 TO 'test/data/text/match_dev_v3/company_reference.csv' (HEADER);
