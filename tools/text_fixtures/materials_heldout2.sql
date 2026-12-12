-- The catalogue is frozen and all 300 keys were already queried. These are new
-- request entities/surfaces, not a claim of unseen matched catalogue entities.
-- Preserve the exact old language x match x cross-language contingency table;
-- no old description or mapping selects the fresh request's target.
CREATE OR REPLACE TEMP TABLE mh2_slots AS
SELECT row_number() OVER(ORDER BY record_id) slot,language,material_no IS NULL no_match,cross_language,
 row_number() OVER(PARTITION BY material_no IS NULL ORDER BY hash(20261221::BIGINT,record_id,'missing-slot'),record_id) missing_rank FROM messy;
CREATE OR REPLACE TEMP TABLE mh2_missing AS
WITH candidates AS (
 SELECT DISTINCT m.product_en,m.product_de,d.substance_en,d.substance_de,d.dimension,m.spec
 FROM materials m JOIN materials d USING(material_group)
 WHERE NOT EXISTS (SELECT 1 FROM messy o WHERE
 (o.product_en,o.substance_en,o.dimension,o.spec)=(m.product_en,d.substance_en,d.dimension,m.spec))
), ranked AS (
 SELECT *,row_number() OVER(ORDER BY hash(20261221::BIGINT,product_en,substance_en,dimension,spec),product_en,substance_en,dimension,spec) missing_rank FROM candidates
)
SELECT * FROM ranked WHERE missing_rank<=60;
CREATE OR REPLACE TEMP TABLE mh2_parts AS
SELECT s.*,m.material_no,m.product_en,m.product_de,m.substance_en,m.substance_de,m.dimension,m.spec,'matched' family
FROM mh2_slots s,
LATERAL (SELECT m.* FROM materials m WHERE NOT s.no_match AND
 ((s.language='DE' AND m.id%3=1) OR (s.language='EN' AND m.id%3=2))=s.cross_language
 ORDER BY hash(20261221::BIGINT,s.slot,m.material_no,'target'),m.material_no LIMIT 1) m
UNION ALL
SELECT s.*,NULL,m.product_en,m.product_de,m.substance_en,m.substance_de,m.dimension,m.spec,'recombined' family
FROM mh2_slots s JOIN mh2_missing m USING(missing_rank) WHERE s.no_match;
CREATE OR REPLACE TEMP TABLE mh2_requests AS
WITH local AS (
 SELECT *,CASE WHEN language='DE' THEN product_de ELSE product_en END product,
 CASE WHEN language='DE' THEN substance_de ELSE substance_en END substance,
 CASE WHEN language='DE' THEN de_spec(dimension) ELSE dimension END dim,
 CASE WHEN language='DE' THEN de_spec(spec) ELSE spec END local_spec FROM mh2_parts
), noisy AS (
 SELECT *,CASE pick(20261221,slot,'noise',0,4) WHEN 0 THEN typo(product)
 WHEN 1 THEN ascii_de(product) WHEN 2 THEN replace(replace(replace(product,'Electric motor','elec motor'),'Elektromotor','E.-Motor'),'Rillenkugellager','Rillen-Kugellager')
 ELSE product END noisy_product FROM local
)
SELECT 'H2M'||lpad(row_number() OVER(ORDER BY hash(20261221::BIGINT,slot,'record-id'),slot)::VARCHAR,4,'0') record_id,
 language,CASE WHEN language='DE' THEN
 CASE pick(20261221,slot,'layout',0,4)
 WHEN 0 THEN 'Für den Abruf: '||noisy_product||'; Ausführung '||local_spec||'; '||dim||'; Werkstoff '||substance
 WHEN 1 THEN 'Pos. laut Bedarfsmeldung: '||dim||' '||noisy_product||' ('||substance||'), '||local_spec
 WHEN 2 THEN noisy_product||', Material '||substance||', Abmessung '||dim||', Vorgabe '||local_spec
 ELSE 'Gesucht für Instandsetzung: '||substance||' / '||noisy_product||' / '||local_spec||' / '||dim END
 ELSE CASE pick(20261221,slot,'layout',0,4)
 WHEN 0 THEN 'For the call-off: '||noisy_product||'; specification '||local_spec||'; '||dim||'; made of '||substance
 WHEN 1 THEN 'Requisition item: '||dim||' '||noisy_product||' ('||substance||'), '||local_spec
 WHEN 2 THEN noisy_product||', material '||substance||', size '||dim||', requirement '||local_spec
 ELSE 'Required for overhaul: '||substance||' / '||noisy_product||' / '||local_spec||' / '||dim END END||
 CASE WHEN language='DE' THEN ['; Teillieferung möglich','; Maßangaben beachten','; Versand nach Rücksprache',''][1+pick(20261221,slot,'suffix',0,4)]
 ELSE ['; partial shipment acceptable','; check stated dimensions','; arrange dispatch with buyer',''][1+pick(20261221,slot,'suffix',0,4)] END description,
 material_no,'H2M-'||sha256('20261221/request/'||slot) entity_id,'heldout2' split,cross_language,
 product_en,substance_en,dimension,spec,family FROM noisy;
COPY (SELECT * EXCLUDE(product_en,substance_en,dimension,spec,family) FROM mh2_requests ORDER BY record_id)
TO 'test/data/text/materials_messy_heldout2.csv' (HEADER,NULL '',NEW_LINE '\n');
COPY (SELECT record_id,product_en,substance_en,dimension,spec,family FROM mh2_requests ORDER BY record_id)
TO 'test/data/text/materials_cases_heldout2.csv' (HEADER);
