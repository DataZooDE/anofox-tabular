-- Intentional online refresh only. Local page overrides support curl downloads.
.bail on
LOAD json;
LOAD httpfs;
SET threads=1;
SET TimeZone='UTC';
SET VARIABLE dev3_gleif_gb_urls=list_transform(range(1,21),lambda i:
 'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=GB&filter%5Bentity.otherNames%5D=Limited&page%5Bsize%5D=200&page%5Bnumber%5D='||i||'&sort=lei');
SET VARIABLE dev3_gleif_de_urls=list_transform(['Immobilien','Verwaltungs','Holding'],lambda t:'https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&filter%5Bentity.legalName%5D='||t||'&page%5Bsize%5D=200&page%5Bnumber%5D=1&sort=lei');
SET VARIABLE dev3_gleif_urls=getvariable('dev3_gleif_gb_urls')||getvariable('dev3_gleif_de_urls');
SET VARIABLE dev3_gleif_de_input=coalesce(getvariable('dev3_gleif_de_input'),getvariable('dev3_gleif_de_urls'));
SET VARIABLE dev3_gleif_input=coalesce(getvariable('dev3_gleif_input'),getvariable('dev3_gleif_gb_urls'));
CREATE TEMP TABLE pages AS SELECT 'GB-Limited' source_query,* FROM read_json(getvariable('dev3_gleif_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216)
UNION ALL SELECT CASE WHEN contains(filename,'Immobilien') THEN 'DE-Immobilien' WHEN contains(filename,'Verwaltungs') THEN 'DE-Verwaltungs' ELSE 'DE-Holding' END,* EXCLUDE(filename) FROM read_json(getvariable('dev3_gleif_de_input'),format='unstructured',union_by_name=true,maximum_object_size=16777216,filename=true);
SELECT CASE WHEN count(*)=23 AND min(len(data))=200 AND max(len(data))=200
 AND count(DISTINCT meta.goldenCopy.publishDate)=1 THEN true ELSE error('Require 23 full pages from one golden copy') END FROM pages;
CREATE TEMP TABLE prior AS SELECT lei FROM read_json(['tools/text_fixtures/sources/gleif_de.jsonl',
 'tools/text_fixtures/sources/gleif_de_heldout2.jsonl','tools/text_fixtures/sources/gleif_de_heldout3.jsonl',
 'tools/text_fixtures/sources/gleif_de_heldout4.jsonl','tools/text_fixtures/sources/gleif_de_heldout5.jsonl']);
CREATE TEMP TABLE raw_entities AS SELECT item.attributes.lei lei,item.attributes.entity entity,
 source_query,meta.pagination.currentPage::INTEGER source_page,ord::INTEGER source_row
 FROM pages,unnest(data) WITH ORDINALITY u(item,ord);
SELECT CASE WHEN count(*)=4600 AND count(DISTINCT (source_query,lei))=4600 THEN true ELSE error('Duplicate or missing fetched LEI') END FROM raw_entities;
CREATE TEMP TABLE snapshot AS
SELECT r.lei,entity.legalName.name legal_name,
 list_transform(entity.otherNames,lambda a:struct_pack(name:=a.name,type:=a.type)) other_names,
 list_aggregate(entity.legalAddress.addressLines,'string_agg',', ') legal_address,
 entity.legalAddress.city city,entity.legalAddress.postalCode postal_code,entity.legalAddress.country country,
 entity.legalForm.id legal_form,entity.category category,source_query,source_page,source_row
 FROM raw_entities r ANTI JOIN prior p USING(lei)
 WHERE entity.category='GENERAL' AND entity.legalAddress.country IN ('GB','DE')
QUALIFY row_number() OVER(PARTITION BY r.lei ORDER BY source_query,source_page,source_row)=1;
COPY (SELECT * FROM snapshot ORDER BY lei) TO 'tools/text_fixtures/sources/match_dev_v3/gleif_candidates.jsonl' (FORMAT JSON,ARRAY false);
COPY (SELECT current_date::VARCHAR fetch_date,min(meta.goldenCopy.publishDate)::VARCHAR golden_copy,
 'CC0-1.0' license,'https://api.gleif.org/api/v1/lei-records' source,getvariable('dev3_gleif_urls') query_urls,
 sha256((SELECT content FROM read_blob('tools/text_fixtures/sources/match_dev_v3/gleif_candidates.jsonl'))) snapshot_sha256,
 'GB/DE GENERAL; exclude all prior source LEIs; preserve all recorded names without classifying visible links' selection
 FROM pages) TO 'tools/text_fixtures/sources/match_dev_v3/gleif_provenance.json' (FORMAT JSON,ARRAY true);
SELECT count(*) entities FROM snapshot;
SELECT a.type,count(*) pairs FROM snapshot,unnest(other_names) u(a) WHERE a.name<>legal_name GROUP BY a.type ORDER BY a.type;
