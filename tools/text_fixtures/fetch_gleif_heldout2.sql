-- Intentional online snapshot refresh. Never called by generate.sql.
-- Run at repo root: duckdb -no-agent < tools/text_fixtures/fetch_gleif_heldout2.sql
.bail on
LOAD json;
LOAD httpfs;
SET TimeZone = 'UTC';
-- A local list of downloaded pages may be supplied with SET VARIABLE gleif_heldout2_input.
.read tools/text_fixtures/match_heldout2_macros.sql
SET VARIABLE gleif_heldout2_query = [
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=11&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=12&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=13&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=14&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=15&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=16&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=17&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=18&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=19&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=20&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=21&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=22&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=23&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=24&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=25&sort=lei'
];
SET VARIABLE gleif_heldout2_input = coalesce(getvariable('gleif_heldout2_input'), getvariable('gleif_heldout2_query'));
CREATE TEMP TABLE api_pages AS SELECT * FROM read_json(getvariable('gleif_heldout2_input'),
    format='unstructured', union_by_name=true, maximum_object_size=16777216);
SELECT CASE WHEN count(*)=15 AND min(len(data))=200 AND max(len(data))=200 THEN true
    ELSE error('Expected all fifteen pinned 200-record pages (11..25)') END FROM api_pages;
SELECT CASE WHEN count(DISTINCT meta.goldenCopy.publishDate)=1 THEN true
    ELSE error('Golden copy changed during pagination; retry snapshot refresh') END FROM api_pages;
CREATE TEMP TABLE entities AS
SELECT item.attributes.lei lei, item.attributes.entity entity FROM api_pages, unnest(data) u(item);
SELECT CASE WHEN count(*)=3000 AND count(DISTINCT lei)=3000 THEN true
    ELSE error('Repeated or missing LEIs across pinned API pages') END FROM entities;
-- Restrict to German GmbH (including UG)/AG forms; exclude natural persons/sole traders.
-- Allow-list entity fields only: no officers, contacts, associates or person fields.
CREATE TEMP TABLE previous AS SELECT * FROM read_json('tools/text_fixtures/sources/gleif_de.jsonl');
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
CREATE TEMP TABLE snapshot AS
SELECT * FROM projected p WHERE NOT EXISTS (SELECT 1 FROM previous o WHERE o.lei=p.lei)
AND NOT EXISTS (SELECT 1 FROM previous_names o WHERE o.surface=match_surface(p.legal_name)
 OR list_contains(list_transform(p.other_names,lambda a:match_surface(a.name)),o.surface))
ORDER BY lei LIMIT 1000;
SELECT CASE WHEN count(*)=1000 THEN true ELSE error('Need more API pages to obtain 1000 corporations') END FROM snapshot;
COPY (SELECT * FROM snapshot ORDER BY lei)
TO 'tools/text_fixtures/sources/gleif_de_heldout2.jsonl' (FORMAT JSON, ARRAY false);
COPY (SELECT current_date::VARCHAR fetch_date,
    sha256((SELECT content FROM read_blob('tools/text_fixtures/sources/gleif_de_heldout2.jsonl'))) snapshot_sha256,
    getvariable('gleif_heldout2_query') query_urls, min(meta.goldenCopy.publishDate)::VARCHAR golden_copy,
    'https://api.gleif.org/api/v1/lei-records' source, 'CC0-1.0' license,
    'DE, GENERAL, legalForm 2HBR or 6QQB; first 1000 LEIs from sorted pages 11..25 after excluding all prior LEIs and normalized legal/other names' selection
    FROM api_pages)
TO 'tools/text_fixtures/sources/gleif_heldout2_provenance.json' (FORMAT JSON, ARRAY true);
