-- Intentional online snapshot refresh. Never called by generate.sql.
-- Run at repo root: duckdb -no-agent < tools/text_fixtures/fetch_gleif_heldout3.sql
.bail on
LOAD json;
LOAD httpfs;
SET TimeZone = 'UTC';
-- Local primary and supplemental page lists can be supplied through
-- gleif_heldout3_input and gleif_heldout3_alias_input, respectively.
.read tools/text_fixtures/match_heldout2_macros.sql
SET VARIABLE gleif_heldout3_primary_query = [
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=26&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=27&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=28&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=29&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=30&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=31&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=32&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=33&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=34&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=35&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=36&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=37&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=38&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=39&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=40&sort=lei'
];
SET VARIABLE gleif_heldout3_alias_query = [
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=1&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=2&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=3&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=4&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=5&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=6&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=7&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=8&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=9&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=10&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=11&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=12&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=13&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=14&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=15&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=16&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=17&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=18&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=19&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=20&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=21&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=22&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=23&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=24&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=25&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=26&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=27&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=28&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=29&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.otherNames%5D=GmbH&page%5Bsize%5D=200&page%5Bnumber%5D=30&sort=lei'
];
SET VARIABLE gleif_heldout3_query = list_concat(getvariable('gleif_heldout3_primary_query'),getvariable('gleif_heldout3_alias_query'));
SET VARIABLE gleif_heldout3_input = coalesce(getvariable('gleif_heldout3_input'),getvariable('gleif_heldout3_primary_query'));
SET VARIABLE gleif_heldout3_alias_input = coalesce(getvariable('gleif_heldout3_alias_input'),getvariable('gleif_heldout3_alias_query'));
CREATE TEMP TABLE api_pages AS
SELECT 'primary' pool,* FROM read_json(getvariable('gleif_heldout3_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216)
UNION ALL BY NAME
SELECT 'alias' pool,* FROM read_json(getvariable('gleif_heldout3_alias_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216);
SELECT CASE WHEN count(*)=45 AND count(*) FILTER(WHERE pool='primary')=15 AND count(*) FILTER(WHERE pool='alias')=30
 AND min(len(data))=200 AND max(len(data))=200 THEN true ELSE error('Expected 15 primary and 30 alias-enrichment pages of 200 records') END FROM api_pages;
SELECT CASE WHEN count(DISTINCT meta.goldenCopy.publishDate)=1 THEN true
 ELSE error('Golden copy changed during pagination; retry snapshot refresh') END FROM api_pages;
CREATE TEMP TABLE entities AS SELECT pool,item.attributes.lei lei,item.attributes.entity entity FROM api_pages,unnest(data) u(item);
SELECT CASE WHEN count(*)=count(DISTINCT (pool,lei)) THEN true
 ELSE error('Repeated or missing LEIs within a pinned query') END FROM entities;
-- Restrict to DE corporations, with the same field allowlist as heldout2.
CREATE TEMP TABLE previous AS SELECT * FROM read_json(['tools/text_fixtures/sources/gleif_de.jsonl','tools/text_fixtures/sources/gleif_de_heldout2.jsonl']);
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
CREATE TEMP TABLE eligible AS
SELECT * FROM projected p WHERE NOT EXISTS (SELECT 1 FROM previous o WHERE o.lei=p.lei)
AND NOT EXISTS (SELECT 1 FROM previous_names o WHERE o.surface=match_surface(p.legal_name)
 OR list_contains(list_transform(p.other_names,lambda a:match_surface(a.name)),o.surface))
ORDER BY lei;
-- A source-only quota, fixed before any model use: first 30 alias-bearing entities
-- in LEI order, then fill from the unfiltered primary pool in LEI order.
CREATE TEMP TABLE alias_quota AS
SELECT * FROM eligible WHERE EXISTS (SELECT 1 FROM unnest(other_names) u(a)
 WHERE a.name<>legal_name AND a.type<>'PREVIOUS_LEGAL_NAME') ORDER BY lei LIMIT 30;
SELECT CASE WHEN count(*)=30 THEN true ELSE error('Need at least 30 fresh alias-bearing corporations') END FROM alias_quota;
CREATE TEMP TABLE snapshot AS SELECT * FROM alias_quota UNION ALL
(SELECT * FROM eligible e WHERE EXISTS (SELECT 1 FROM entities p WHERE p.pool='primary' AND p.lei=e.lei)
 AND NOT EXISTS (SELECT 1 FROM alias_quota a WHERE a.lei=e.lei) ORDER BY lei LIMIT 970);
SELECT CASE WHEN count(*)=1000 THEN true ELSE error('Need more API pages to obtain 1000 corporations') END FROM snapshot;
COPY (SELECT * FROM snapshot ORDER BY lei)
TO 'tools/text_fixtures/sources/gleif_de_heldout3.jsonl' (FORMAT JSON, ARRAY false);
COPY (SELECT current_date::VARCHAR fetch_date,
    sha256((SELECT content FROM read_blob('tools/text_fixtures/sources/gleif_de_heldout3.jsonl'))) snapshot_sha256,
    getvariable('gleif_heldout3_query') query_urls, min(meta.goldenCopy.publishDate)::VARCHAR golden_copy,
    'https://api.gleif.org/api/v1/lei-records' source, 'CC0-1.0' license,
    'DE, GENERAL, legalForm 2HBR or 6QQB; exclude both prior sources by LEI and normalized legal/other names; first 30 alias-bearing LEIs from union of primary pages 26..40 and otherNames=GmbH pages 1..30; fill 970 from primary in LEI order' selection
    FROM api_pages)
TO 'tools/text_fixtures/sources/gleif_heldout3_provenance.json' (FORMAT JSON, ARRAY true);
