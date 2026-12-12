-- The catalogue is frozen and all 300 keys were already queried. These are new
-- request entities/surfaces, not a claim of unseen matched catalogue entities.
-- Four matched cohorts, 300 requests each, plus 30 no-matches per language.
-- Target assignment cycles over a seeded ordering of every eligible key.
CREATE OR REPLACE TEMP TABLE mh4_slots AS
SELECT i+1 slot,CASE WHEN i<1200 THEN CASE WHEN i//300 IN (0,2) THEN 'EN' ELSE 'DE' END
 ELSE CASE WHEN i<1230 THEN 'EN' ELSE 'DE' END END language,
 i>=1200 no_match,i<600 cross_language,CASE WHEN i>=1200 THEN i-1199 ELSE 0 END missing_rank
FROM range(1260) r(i);
CREATE OR REPLACE TEMP TABLE mh4_eligible AS
SELECT language,cross_language,m.material_no,
 row_number() OVER(PARTITION BY language,cross_language ORDER BY hash(20261227::BIGINT,language,cross_language,m.material_no,'target-order'),m.material_no) target_rank,
 count(*) OVER(PARTITION BY language,cross_language) eligible_count
FROM materials m,(VALUES ('EN',true),('DE',true),('EN',false),('DE',false)) c(language,cross_language)
WHERE ((language='DE' AND m.id%3=1) OR (language='EN' AND m.id%3=2))=cross_language;
CREATE OR REPLACE TEMP TABLE mh4_missing AS
WITH candidates AS (
 SELECT DISTINCT m.product_en,m.product_de,d.substance_en,d.substance_de,d.dimension,m.spec
 FROM materials m JOIN materials d USING(material_group)
 WHERE NOT EXISTS (SELECT 1 FROM (SELECT product_en,substance_en,dimension,spec FROM messy UNION ALL SELECT product_en,substance_en,dimension,spec FROM mh2_requests UNION ALL SELECT product_en,substance_en,dimension,spec FROM mh3_requests) o WHERE
 (o.product_en,o.substance_en,o.dimension,o.spec)=(m.product_en,d.substance_en,d.dimension,m.spec))
), ranked AS (
 SELECT *,row_number() OVER(ORDER BY hash(20261227::BIGINT,product_en,substance_en,dimension,spec),product_en,substance_en,dimension,spec) missing_rank FROM candidates
)
SELECT * FROM ranked WHERE missing_rank<=60;
CREATE OR REPLACE TEMP TABLE mh4_parts AS
SELECT s.*,m.material_no,m.product_en,m.product_de,m.substance_en,m.substance_de,m.dimension,m.spec,'matched' family
FROM mh4_slots s JOIN mh4_eligible e ON s.language=e.language AND s.cross_language=e.cross_language
 AND NOT s.no_match AND e.target_rank=1+((s.slot-1)%300)%e.eligible_count
JOIN materials m USING(material_no)
UNION ALL
SELECT s.*,NULL,m.product_en,m.product_de,m.substance_en,m.substance_de,m.dimension,m.spec,'recombined' family
FROM mh4_slots s JOIN mh4_missing m USING(missing_rank) WHERE s.no_match;
CREATE OR REPLACE TEMP TABLE mh4_requests AS
WITH local AS (
 SELECT *,CASE WHEN language='DE' THEN product_de ELSE product_en END product,
 CASE WHEN language='DE' THEN substance_de ELSE substance_en END substance,
 CASE WHEN language='DE' THEN de_spec(dimension) ELSE dimension END dim,
 CASE WHEN language='DE' THEN de_spec(spec) ELSE spec END local_spec FROM mh4_parts
), noisy AS (
 SELECT *,CASE pick(20261227,slot,'noise',0,4) WHEN 0 THEN typo(product)
 WHEN 1 THEN ascii_de(product) WHEN 2 THEN replace(replace(replace(product,'Electric motor','elec motor'),'Elektromotor','E.-Motor'),'Rillenkugellager','Rillen-Kugellager')
 ELSE product END noisy_product FROM local
)
SELECT 'H4M'||lpad(row_number() OVER(ORDER BY hash(20261227::BIGINT,slot,'record-id'),slot)::VARCHAR,4,'0') record_id,
 language,CASE WHEN language='DE' THEN
 CASE pick(20261227,slot,'layout',0,4)
 WHEN 0 THEN 'Für die nächste Reparatur: '||noisy_product||'; vereinbarte Norm '||local_spec||'; '||dim||'; hergestellt aus '||substance
 WHEN 1 THEN 'Werkstattbedarf nach Liste: '||dim||' '||noisy_product||' ('||substance||'), '||local_spec
 WHEN 2 THEN noisy_product||', vorgesehenes Material '||substance||', Baugröße '||dim||', Normangabe '||local_spec
 ELSE 'Bitte für Revision bestellen: '||substance||' / '||noisy_product||' / '||local_spec||' / '||dim END
 ELSE CASE pick(20261227,slot,'layout',0,4)
 WHEN 0 THEN 'Needed for scheduled servicing: '||noisy_product||'; agreed specification '||local_spec||'; '||dim||'; fabricated from '||substance
 WHEN 1 THEN 'Stores replenishment: '||dim||' '||noisy_product||' ('||substance||'), '||local_spec
 WHEN 2 THEN noisy_product||', specified substance '||substance||', listed measurements '||dim||', technical standard '||local_spec
 ELSE 'Purchase for next repair: '||substance||' / '||noisy_product||' / '||local_spec||' / '||dim END END||
 CASE WHEN language='DE' THEN ['; im Lieferschein aufführen','; Angaben vorab prüfen','; für Abholung bereitlegen',''][1+pick(20261227,slot,'suffix',0,4)]
 ELSE ['; show on delivery docket','; confirm dimensional requirements','; hold for workshop collection',''][1+pick(20261227,slot,'suffix',0,4)] END description,
 material_no,'H4M-'||sha256('20261227/request/'||slot) entity_id,'heldout4' split,cross_language,
 product_en,substance_en,dimension,spec,family FROM noisy;
.read tools/text_fixtures/materials_spec_heldout4.sql
COPY (SELECT * EXCLUDE(product_en,substance_en,dimension,spec,family) FROM (SELECT * FROM mh4_requests UNION ALL SELECT * FROM mh4s_requests) ORDER BY record_id)
TO 'test/data/text/materials_messy_heldout4.csv' (HEADER,NULL '',NEW_LINE '\n');
COPY (SELECT record_id,product_en,substance_en,dimension,spec,family FROM (SELECT * FROM mh4_requests UNION ALL SELECT * FROM mh4s_requests) ORDER BY record_id)
TO 'test/data/text/materials_cases_heldout4.csv' (HEADER);
