-- The catalogue is frozen and all 300 keys were already queried. These are new
-- request entities/surfaces, not a claim of unseen matched catalogue entities.
-- Preserve the exact old language x match x cross-language contingency table;
-- no old description or mapping selects the fresh request's target.
CREATE OR REPLACE TEMP TABLE mh3_slots AS
SELECT row_number() OVER(ORDER BY record_id) slot,language,material_no IS NULL no_match,cross_language,
 row_number() OVER(PARTITION BY material_no IS NULL ORDER BY hash(20261223::BIGINT,record_id,'missing-slot'),record_id) missing_rank FROM messy;
CREATE OR REPLACE TEMP TABLE mh3_missing AS
WITH candidates AS (
 SELECT DISTINCT m.product_en,m.product_de,d.substance_en,d.substance_de,d.dimension,m.spec
 FROM materials m JOIN materials d USING(material_group)
 WHERE NOT EXISTS (SELECT 1 FROM (SELECT product_en,substance_en,dimension,spec FROM messy UNION ALL SELECT product_en,substance_en,dimension,spec FROM mh2_requests) o WHERE
 (o.product_en,o.substance_en,o.dimension,o.spec)=(m.product_en,d.substance_en,d.dimension,m.spec))
), ranked AS (
 SELECT *,row_number() OVER(ORDER BY hash(20261223::BIGINT,product_en,substance_en,dimension,spec),product_en,substance_en,dimension,spec) missing_rank FROM candidates
)
SELECT * FROM ranked WHERE missing_rank<=60;
CREATE OR REPLACE TEMP TABLE mh3_parts AS
SELECT s.*,m.material_no,m.product_en,m.product_de,m.substance_en,m.substance_de,m.dimension,m.spec,'matched' family
FROM mh3_slots s,
LATERAL (SELECT m.* FROM materials m WHERE NOT s.no_match AND
 ((s.language='DE' AND m.id%3=1) OR (s.language='EN' AND m.id%3=2))=s.cross_language
 ORDER BY hash(20261223::BIGINT,s.slot,m.material_no,'target'),m.material_no LIMIT 1) m
UNION ALL
SELECT s.*,NULL,m.product_en,m.product_de,m.substance_en,m.substance_de,m.dimension,m.spec,'recombined' family
FROM mh3_slots s JOIN mh3_missing m USING(missing_rank) WHERE s.no_match;
CREATE OR REPLACE TEMP TABLE mh3_requests AS
WITH local AS (
 SELECT *,CASE WHEN language='DE' THEN product_de ELSE product_en END product,
 CASE WHEN language='DE' THEN substance_de ELSE substance_en END substance,
 CASE WHEN language='DE' THEN de_spec(dimension) ELSE dimension END dim,
 CASE WHEN language='DE' THEN de_spec(spec) ELSE spec END local_spec FROM mh3_parts
), noisy AS (
 SELECT *,CASE pick(20261223,slot,'noise',0,4) WHEN 0 THEN typo(product)
 WHEN 1 THEN ascii_de(product) WHEN 2 THEN replace(replace(replace(product,'Electric motor','elec motor'),'Elektromotor','E.-Motor'),'Rillenkugellager','Rillen-Kugellager')
 ELSE product END noisy_product FROM local
)
SELECT 'H3M'||lpad(row_number() OVER(ORDER BY hash(20261223::BIGINT,slot,'record-id'),slot)::VARCHAR,4,'0') record_id,
 language,CASE WHEN language='DE' THEN
 CASE pick(20261223,slot,'layout',0,4)
 WHEN 0 THEN 'Bitte zur Wartung beschaffen: '||noisy_product||'; Normvorgabe '||local_spec||'; '||dim||'; gefertigt aus '||substance
 WHEN 1 THEN 'Nachbestellung Werkstatt: '||dim||' '||noisy_product||' ('||substance||'), '||local_spec
 WHEN 2 THEN noisy_product||', Werkstoffangabe '||substance||', Nennmaß '||dim||', Spezifikation '||local_spec
 ELSE 'Auf die Bestellliste setzen: '||substance||' / '||noisy_product||' / '||local_spec||' / '||dim END
 ELSE CASE pick(20261223,slot,'layout',0,4)
 WHEN 0 THEN 'Please source for maintenance: '||noisy_product||'; required standard '||local_spec||'; '||dim||'; construction material '||substance
 WHEN 1 THEN 'Workshop reorder: '||dim||' '||noisy_product||' ('||substance||'), '||local_spec
 WHEN 2 THEN noisy_product||', material grade '||substance||', nominal size '||dim||', specification '||local_spec
 ELSE 'Add to purchase list: '||substance||' / '||noisy_product||' / '||local_spec||' / '||dim END END||
 CASE WHEN language='DE' THEN ['; getrennte Position ausweisen','; technische Daten abgleichen','; Bereitstellung im Lager',''][1+pick(20261223,slot,'suffix',0,4)]
 ELSE ['; list as a separate line','; verify technical details','; stage in stores',''][1+pick(20261223,slot,'suffix',0,4)] END description,
 material_no,'H3M-'||sha256('20261223/request/'||slot) entity_id,'heldout3' split,cross_language,
 product_en,substance_en,dimension,spec,family FROM noisy;
COPY (SELECT * EXCLUDE(product_en,substance_en,dimension,spec,family) FROM mh3_requests ORDER BY record_id)
TO 'test/data/text/materials_messy_heldout3.csv' (HEADER,NULL '',NEW_LINE '\n');
COPY (SELECT record_id,product_en,substance_en,dimension,spec,family FROM mh3_requests ORDER BY record_id)
TO 'test/data/text/materials_cases_heldout3.csv' (HEADER);
