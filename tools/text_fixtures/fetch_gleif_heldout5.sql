-- Intentional online snapshot refresh. Never called by generate.sql.
-- Run at repo root: duckdb -no-agent < tools/text_fixtures/fetch_gleif_heldout5.sql
.bail on
LOAD json;
LOAD httpfs;
SET TimeZone = 'UTC';
SET threads=1;
-- Local primary and supplemental page lists can be supplied through
-- gleif_heldout5_input and gleif_heldout5_alias_input, respectively.
.read tools/text_fixtures/match_heldout2_macros.sql
.read tools/text_fixtures/gleif_heldout5_queries.sql
SET VARIABLE gleif_heldout5_input = coalesce(getvariable('gleif_heldout5_input'),getvariable('gleif_heldout5_primary_query'));
SET VARIABLE gleif_heldout5_alias_input = coalesce(getvariable('gleif_heldout5_alias_input'),getvariable('gleif_heldout5_alias_query'));
SET VARIABLE gleif_heldout5_ag_input = coalesce(getvariable('gleif_heldout5_ag_input'),getvariable('gleif_heldout5_ag_query'));
SET VARIABLE gleif_heldout5_terms_input = coalesce(getvariable('gleif_heldout5_terms_input'),getvariable('gleif_heldout5_terms_query'));
SET VARIABLE gleif_heldout5_alpha_input = coalesce(getvariable('gleif_heldout5_alpha_input'),getvariable('gleif_heldout5_alpha_query'));
CREATE TEMP TABLE api_pages AS
SELECT 'primary' pool,* FROM read_json(getvariable('gleif_heldout5_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216)
UNION ALL BY NAME
SELECT 'alias' pool,* FROM read_json(getvariable('gleif_heldout5_alias_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216)
UNION ALL BY NAME
SELECT 'ag' pool,* FROM read_json(getvariable('gleif_heldout5_ag_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216)
UNION ALL SELECT 'terms' pool,* FROM read_json(getvariable('gleif_heldout5_terms_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216)
UNION ALL SELECT 'alpha' pool,* FROM read_json(getvariable('gleif_heldout5_alpha_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216);
SELECT CASE WHEN count(*)=144 AND count(*) FILTER(WHERE pool='primary')=35 AND count(*) FILTER(WHERE pool='alias')=39
 AND count(*) FILTER(WHERE pool='ag')=3 AND count(*) FILTER(WHERE pool='terms')=17 AND count(*) FILTER(WHERE pool='alpha')=50
 AND bool_and(CASE WHEN pool='terms' THEN len(data)=least(200,meta.pagination.total-(meta.pagination.currentPage-1)*200) WHEN pool='ag' THEN len(data)=CASE WHEN meta.pagination.currentPage=3 THEN 86 ELSE 200 END ELSE len(data)=200 END) THEN true ELSE error('Expected 144 pinned pages: 35 primary, 39 GmbH, 3 AG, 17 term pages, 50 alphabetical') END FROM api_pages;
SELECT CASE WHEN count(DISTINCT meta.goldenCopy.publishDate)=1 THEN true
 ELSE error('Golden copy changed during pagination; retry snapshot refresh') END FROM api_pages;
CREATE TEMP TABLE entities AS SELECT pool,item.attributes.lei lei,item.attributes.entity entity FROM api_pages,unnest(data) u(item);
SELECT CASE WHEN count(*) FILTER(WHERE pool<>'terms')=count(DISTINCT (pool,lei)) FILTER(WHERE pool<>'terms') THEN true
 ELSE error('Repeated or missing LEIs within a pinned query') END FROM entities;
-- Restrict to DE corporations, with the same field allowlist as heldout2.
CREATE TEMP TABLE previous AS SELECT * FROM read_json(['tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl','tools/text_fixtures/sources/gleif_de_heldout3.jsonl','tools/text_fixtures/sources/gleif_de_heldout4.jsonl']);
CREATE TEMP TABLE previous_names AS
SELECT match_surface(legal_name) surface FROM previous
UNION SELECT match_surface(a.name) FROM previous,unnest(other_names) u(a);
CREATE TEMP TABLE projected AS
SELECT lei, entity.legalName.name legal_name,
    list_transform(entity.otherNames, lambda a: struct_pack(name:=a.name,type:=a.type)) other_names,
    list_aggregate(entity.legalAddress.addressLines,'string_agg',', ') legal_address,
    entity.legalAddress.city city, entity.legalAddress.postalCode postal_code,
    entity.legalAddress.country country, entity.legalForm.id legal_form,
    entity.category category
FROM entities WHERE entity.legalAddress.country='DE' AND entity.category='GENERAL'
    AND entity.legalForm.id IN ('2HBR','6QQB')
QUALIFY row_number() OVER (PARTITION BY lei ORDER BY lei)=1
ORDER BY lei;
CREATE TEMP TABLE projected_names AS
SELECT lei,match_surface(legal_name) surface FROM projected
UNION SELECT lei,match_surface(a.name) FROM projected,unnest(other_names) u(a);
CREATE TEMP TABLE reused_names AS SELECT DISTINCT lei FROM projected_names JOIN previous_names USING(surface);
CREATE TEMP TABLE eligible AS SELECT p.* FROM projected p ANTI JOIN previous o USING(lei) ANTI JOIN reused_names n USING(lei) ORDER BY lei;
SELECT count(DISTINCT lei) available_alias_entities,count(*) available_alias_pairs FROM
 (SELECT DISTINCT lei,a.name,a.type FROM eligible,unnest(other_names) u(a) WHERE a.name<>legal_name AND a.type<>'PREVIOUS_LEGAL_NAME');
-- Source-only quota: LEI order until at least 60 distinct alias pairs; keep
-- every recorded name on those entities and fill to 1000 from primary.
CREATE TEMP TABLE alias_counts AS SELECT lei,count(*) n FROM
 (SELECT DISTINCT lei,a.name,a.type FROM eligible,unnest(other_names) u(a)
 WHERE a.name<>legal_name AND a.type<>'PREVIOUS_LEGAL_NAME') GROUP BY lei;
CREATE TEMP TABLE alias_quota AS SELECT e.* FROM eligible e JOIN
 (SELECT lei,sum(n) OVER(ORDER BY lei)-n previous_pairs FROM alias_counts) q USING(lei)
 WHERE previous_pairs<60;
SELECT CASE WHEN sum(n)>=60 THEN true ELSE error('Need at least 60 fresh alias positives') END
 FROM alias_counts JOIN alias_quota USING(lei);
CREATE TEMP TABLE snapshot AS SELECT * FROM alias_quota UNION ALL
(SELECT * FROM eligible e WHERE EXISTS (SELECT 1 FROM entities p WHERE p.pool='primary' AND p.lei=e.lei)
 AND NOT EXISTS (SELECT 1 FROM alias_quota a WHERE a.lei=e.lei) ORDER BY lei LIMIT (1000-(SELECT count(*) FROM alias_quota)));
SELECT CASE WHEN count(*)=1000 THEN true ELSE error('Need more API pages to obtain 1000 corporations') END FROM snapshot;
COPY (SELECT * FROM snapshot ORDER BY lei)
TO 'tools/text_fixtures/sources/gleif_de_heldout5.jsonl' (FORMAT JSON, ARRAY false);
COPY (SELECT current_date::VARCHAR fetch_date,
    sha256((SELECT content FROM read_blob('tools/text_fixtures/sources/gleif_de_heldout5.jsonl'))) snapshot_sha256,
    getvariable('gleif_heldout5_query') query_urls, min(meta.goldenCopy.publishDate)::VARCHAR golden_copy,
    'https://api.gleif.org/api/v1/lei-records' source, 'CC0-1.0' license,
    'DE, GENERAL, legalForm 2HBR or 6QQB; exclude all four prior sources by LEI and normalized legal/other names; first alias-bearing LEIs reaching 60 distinct alias pairs from union of primary pages 16..50 sort=-lei and otherNames=GmbH pages 1..39 sort=lei and otherNames=AG pages 1..3 sort=lei, plus Limited/Company/G.m.b.H./Gesellschaft/Germany/Services/International/Technik/Deutschland/Industrie/Verwaltung/Holding name queries and DE pages 1..50 sort=entity.legalName,lei; fill to 1000 from primary in LEI order' selection
    FROM api_pages)
TO 'tools/text_fixtures/sources/gleif_heldout5_provenance.json' (FORMAT JSON, ARRAY true);
