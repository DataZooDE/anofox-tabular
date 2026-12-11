-- Intentional online snapshot refresh. Never called by generate.sql.
-- Run at repo root: duckdb -no-agent < tools/text_fixtures/fetch_gleif.sql
.bail on
LOAD json;
LOAD httpfs;
SET TimeZone = 'UTC';
-- A local list of downloaded pages may be supplied with SET VARIABLE gleif_input.
SET VARIABLE gleif_input = coalesce(getvariable('gleif_input'), [
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=1&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=2&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=3&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=4&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=5&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=6&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=7&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=8&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=9&sort=lei',
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=10&sort=lei'
]);
CREATE TEMP TABLE api_pages AS SELECT * FROM read_json(getvariable('gleif_input'),
    format='unstructured', union_by_name=true, maximum_object_size=16777216);
SELECT CASE WHEN count(DISTINCT meta.goldenCopy.publishDate)=1 THEN true
    ELSE error('Golden copy changed during pagination; retry snapshot refresh') END FROM api_pages;
CREATE TEMP TABLE entities AS
SELECT item.attributes.lei lei, item.attributes.entity entity FROM api_pages, unnest(data) u(item);
-- Restrict to German GmbH (including UG)/AG forms; exclude natural persons/sole traders.
-- Allow-list entity fields only: no officers, contacts, associates or person fields.
CREATE TEMP TABLE snapshot AS
SELECT lei, entity.legalName.name legal_name,
    list_transform(entity.otherNames, lambda a: struct_pack(name:=a.name,type:=a.type)) other_names,
    list_aggregate(entity.legalAddress.addressLines,'string_agg',', ') legal_address,
    entity.legalAddress.city city, entity.legalAddress.postalCode postal_code,
    entity.legalAddress.country country, entity.legalForm.id legal_form,
    entity.category category
FROM entities WHERE entity.legalAddress.country='DE' AND entity.category='GENERAL'
    AND entity.legalForm.id IN ('2HBR','6QQB')
QUALIFY row_number() OVER (PARTITION BY lei ORDER BY lei)=1
ORDER BY lei LIMIT 1000;
SELECT CASE WHEN count(*)=1000 THEN true ELSE error('Need more API pages to obtain 1000 corporations') END FROM snapshot;
COPY (SELECT * FROM snapshot ORDER BY lei)
TO 'tools/text_fixtures/sources/gleif_de.jsonl' (FORMAT JSON, ARRAY false);
COPY (SELECT current_date::VARCHAR fetch_date, min(meta.goldenCopy.publishDate)::VARCHAR golden_copy,
    'https://api.gleif.org/api/v1/lei-records' source, 'CC0-1.0' license,
    'DE, GENERAL, legalForm 2HBR or 6QQB; first 1000 LEIs from sorted pages 1..10' selection
    FROM api_pages)
TO 'tools/text_fixtures/sources/gleif_provenance.json' (FORMAT JSON, ARRAY true);
