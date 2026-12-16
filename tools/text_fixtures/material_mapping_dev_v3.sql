CREATE TEMP TABLE m3_request_templates AS SELECT * FROM (VALUES
 ('D3MT-D-1','D','Montageauftrag: ','; Bestellmenge ',' Stk.'),
 ('D3MT-D-2','D','Für den Anlagenumbau liefern: ','; benötigte Anzahl ',' ST.'),
 ('D3MT-D-3','D','Materialbedarf Instandhaltung: ','; Losmenge ',' Stück.'),
 ('D3MT-E-1','E','Assembly work order: ','; required quantity ',' PC.'),
 ('D3MT-E-2','E','Supply for equipment refit: ','; order quantity ',' pcs.'),
 ('D3MT-E-3','E','Maintenance stores request: ','; lot quantity ',' pieces.')
 ) t(template_id,SPRAS,prefix,suffix,unit);
CREATE TEMP TABLE m3_mapping AS
WITH targets AS (
 SELECT t.*,cross_language,row_number() OVER(PARTITION BY t.SPRAS,cross_language ORDER BY hash(202612170403::BIGINT,t.SPRAS,cross_language,t.MATNR),t.MATNR) slot
 FROM m3_texts t,(VALUES (false),(true)) c(cross_language)
 WHERE ((t.SPRAS='D' AND t.id%3=1) OR (t.SPRAS='E' AND t.id%3=2))=cross_language
), chosen AS (
 SELECT *,CASE WHEN cross_language THEN CASE SPRAS WHEN 'D' THEN 'E' ELSE 'D' END ELSE SPRAS END target_spras,
 'D3MT-'||SPRAS||'-'||(1+(slot-1)%3) template_id FROM targets WHERE slot<=CASE WHEN cross_language THEN 100 ELSE 300 END
)
SELECT 'D3MQ'||lpad(row_number() OVER(ORDER BY hash(202612170403::BIGINT,c.SPRAS,c.cross_language,c.slot),c.SPRAS,c.cross_language,c.slot)::VARCHAR,4,'0') record_id,
 c.*,p.prefix||CASE WHEN slot%3=0 THEN replace(c.long_text,'FKM75','Viton75') ELSE c.long_text END||p.suffix||
 (1+pick(202612170403,slot,SPRAS||cross_language::VARCHAR,0,20))||p.unit description
 FROM chosen c JOIN m3_request_templates p USING(template_id,SPRAS);
COPY (SELECT record_id,language,description,MATNR material_no,
 'D3MR-'||sha256('202612170403/'||record_id) entity_id,'development_v3' split,cross_language
 FROM m3_mapping ORDER BY record_id) TO 'test/data/text/match_dev_v3/materials_messy.csv' (HEADER);
COPY (SELECT record_id,product_en||' '||series product_en,nullif(substance,'') substance_en,dimension,spec_text spec,'matched' family
 FROM m3_mapping ORDER BY record_id) TO 'test/data/text/match_dev_v3/materials_cases.csv' (HEADER);
COPY (SELECT record_id,MATNR,template_id,text_family_id,SPRAS source_spras,target_spras,cross_language report_only
 FROM m3_mapping ORDER BY record_id) TO 'test/data/text/match_dev_v3/material_mapping_cases.csv' (HEADER);
COPY (SELECT * FROM (
 SELECT text_family_id,'product_series' kind,'DE/EN' language,series,
 product_de||' / '||product_en template,'materials_dev_v3.sql:family='||g source_key FROM m3_families
 UNION ALL SELECT template_id,'order_request',CASE SPRAS WHEN 'D' THEN 'DE' ELSE 'EN' END,'',
 prefix||'{description}'||suffix||'{quantity}'||unit,'material_mapping_dev_v3.sql:'||template_id FROM m3_request_templates
 ) ORDER BY text_family_id) TO 'test/data/text/match_dev_v3/material_text_families.csv' (HEADER);
