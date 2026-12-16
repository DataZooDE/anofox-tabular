-- Authored pump-maker practice catalogue; shared MIT vocabulary/concepts only.
-- No ABAP source, manufacturer catalogue prose, or earlier fixture rows copied.
CREATE TEMP TABLE m3_families AS SELECT * FROM (VALUES
 (0,'D3MF-VARO','VARO','pump','PUMP','FERT','KR-Pumpe','C-pump','Kreiselpumpe','Centrifugal pump'),
 (1,'D3MF-TAVO','TAVO','motor','MOTOR','FERT','Motor','Motor','Elektromotor','Electric motor'),
 (2,'D3MF-SILO','SILO','mechanical_seal','MECHSEAL','ERSA','GLRD','Mech seal','Gleitringdichtung','Mechanical seal'),
 (3,'D3MF-NERO','NERO','oring','ORING','ERSA','O-Rg','O-rg','O-Ring','O-ring'),
 (4,'D3MF-FERO','FERO','impeller','IMPELLER','HALB','Laufrad','Impell.','Pumpenlaufrad','Pump impeller'),
 (5,'D3MF-HERA','HERA','housing','HOUSING','ERSA','Gehäuse','Housing','Pumpengehäuse','Pump housing'),
 (6,'D3MF-BORA','BORA','fitting','FITTING','ROH','Fitting','Fitting','Rohrfitting','Pipe fitting'),
 (7,'D3MF-KARO','KARO','valve','VALVE','FERT','Ventil','Valve','Absperrventil','Shutoff valve'),
 (8,'D3MF-VARO-M','VARO','pump_module','PUMPMOD','ERSA','ERS-Pumpmod','Spare pump mod','Ersatz-Pumpenmodul','Spare pump module')
 ) f(g,text_family_id,series,family,MATKL,MTART,short_de,short_en,product_de,product_en);
CREATE TEMP TABLE m3_master AS
WITH plan AS (
 SELECT id,CASE WHEN id<2000 THEN id//250 ELSE 8 END g,CASE WHEN id<2000 THEN id%250 ELSE id-2000 END n FROM range(2050) r(id)
), fields AS (
 SELECT *,n%10 size_index,(n//10)%5 spec_index,n//50 grade_index,
 CASE WHEN g=1 THEN ['0.75','1.1','1.5','2.2','3','4','5.5','7.5','11','15'][1+size_index]||'kW'
 WHEN g=2 THEN [16,20,25,28,32,35,40,45,50,60][1+size_index]::VARCHAR||'mm'
 WHEN g=3 THEN [20,25,32,35,40,45,50,60,75,90][1+size_index]::VARCHAR||'X'||['2','2.5','3','3.5','4'][1+spec_index]||'mm'
 WHEN g=4 THEN 'D'||[100,112,125,140,160,180,200,224,250,280][1+size_index]
 ELSE 'DN'||[20,25,32,40,50,65,80,100,125,150][1+size_index] END dimension,
 CASE WHEN g IN (0,2,5,7,8) THEN 'PN'||[10,16,25,40,63][1+spec_index] END pressure,
 CASE WHEN g IN (0,4,5,6,7,8) THEN ['GG25','1.4301','1.4571','1.4408','GGG40'][1+grade_index] END grade,
 CASE WHEN g IN (2,3) THEN ['NBR70','FKM75','EPDM70','NBR90','VMQ60'][1+grade_index] END rubber,
 CASE WHEN g=1 THEN ['230V B3 2P','400V B3 4P','400V B5 4P','690V B3 4P','400V B14 6P'][1+spec_index] END motor_spec,
 CASE WHEN g=1 THEN ['IE2','IE3','IE4','IE3-IP66','IE4-IP66'][1+grade_index] END efficiency,
 CASE WHEN g=4 THEN 'Z'||(5+spec_index) END blades,
 CASE WHEN g=6 THEN ['BOGEN90','BOGEN45','T-STUECK','MUFFE','KAPPE'][1+spec_index] END shape_de,
 CASE WHEN g=6 THEN ['ELBOW90','ELBOW45','TEE','SOCKET','CAP'][1+spec_index] END shape_en
 FROM plan
)
SELECT *,lpad((872600000+id)::VARCHAR,18,'0') MATNR,'ST' MEINS FROM fields JOIN m3_families USING(g);
CREATE OR REPLACE MACRO m3_typo(s) AS s[1]||s[3]||s[2]||s[4:];
CREATE TEMP TABLE m3_texts AS
WITH words AS (
 SELECT m.*,SPRAS,CASE SPRAS WHEN 'D' THEN 'DE' ELSE 'EN' END language,
 CASE SPRAS WHEN 'D' THEN short_de ELSE short_en END short_product,
 CASE SPRAS WHEN 'D' THEN product_de ELSE product_en END product,
 CASE SPRAS WHEN 'D' THEN shape_de ELSE shape_en END shape,
 concat_ws(' ',pressure,motor_spec,efficiency,blades,shape) spec_text,
 coalesce(grade,rubber,'') substance
 FROM m3_master m,(VALUES ('D'),('E')) langs(SPRAS)
)
SELECT *,concat_ws(' ',short_product,series,dimension,nullif(spec_text,''),nullif(substance,'')) MAKTX,
 concat_ws(' ',product,series,dimension,nullif(spec_text,''),nullif(substance,'')) expanded,
 CASE SPRAS WHEN 'D' THEN product||' aus Baureihe '||series||'; Ausführung '||dimension||
 CASE WHEN spec_text<>'' THEN '; technische Angaben '||spec_text ELSE '' END||CASE WHEN substance<>'' THEN '; Werkstoff '||substance ELSE '' END||
 CASE WHEN g=0 THEN '; komplette Pumpenbaugruppe.' WHEN g=8 THEN '; austauschbares Hydraulikmodul ohne Antrieb.' ELSE '; Lieferung als einzelnes Bauteil.' END
 ELSE product||' from series '||series||'; size or rating '||dimension||
 CASE WHEN spec_text<>'' THEN '; specification '||spec_text ELSE '' END||CASE WHEN substance<>'' THEN '; material '||substance ELSE '' END||
 CASE WHEN g=0 THEN '; complete pump assembly.' WHEN g=8 THEN '; replacement hydraulic module without drive.' ELSE '; supplied as an individual part.' END END long_text
 FROM words;
COPY (SELECT MATNR,MTART,MATKL,MEINS FROM m3_master ORDER BY MATNR)
 TO 'test/data/text/match_dev_v3/material_mara.csv' (HEADER);
COPY (SELECT MATNR,SPRAS,MAKTX,upper(MAKTX) MAKTG FROM m3_texts ORDER BY MATNR,SPRAS)
 TO 'test/data/text/match_dev_v3/material_makt.csv' (HEADER);
COPY (SELECT MATNR,id source_row,text_family_id,series,family,dimension,pressure,grade,rubber,motor_spec,efficiency,blades,shape_de,shape_en
 FROM m3_master ORDER BY MATNR) TO 'test/data/text/match_dev_v3/material_attributes.csv' (HEADER);
-- A MAKT-like catalogue is global per material/language. Plant/system provenance
-- belongs to the separate observation table, never to the MAKT primary key.
CREATE TEMP TABLE m3_variant_plan AS
SELECT SPRAS,kind,slot FROM (VALUES ('D'),('E')) l(SPRAS),
 (VALUES ('abbreviation'),('uppercase'),('reordered'),('unit_spellings'),('typo'),('rubber_synonym')) k(kind),range(80) r(slot);
CREATE TEMP TABLE m3_variants AS
WITH eligible AS (
 SELECT t.*,k.kind,row_number() OVER(PARTITION BY SPRAS,k.kind ORDER BY hash(202612170401::BIGINT,SPRAS,k.kind,MATNR),MATNR)-1 slot
 FROM m3_texts t,(SELECT DISTINCT kind FROM m3_variant_plan) k
 WHERE CASE k.kind WHEN 'abbreviation' THEN length(expanded)<=40 AND expanded<>MAKTX
 WHEN 'unit_spellings' THEN length(replace(MAKTX,'mm',' MM'))+4<=40
 WHEN 'rubber_synonym' THEN rubber='FKM75' ELSE true END
), rendered AS (
 SELECT e.*,CASE kind WHEN 'abbreviation' THEN expanded WHEN 'uppercase' THEN upper(MAKTX)
 WHEN 'reordered' THEN concat_ws(' ',dimension,nullif(substance,''),nullif(spec_text,''),series,short_product)
 WHEN 'unit_spellings' THEN replace(MAKTX,'mm',' MM')||CASE SPRAS WHEN 'D' THEN ' Stk' ELSE ' PC' END
 WHEN 'typo' THEN m3_typo(short_product)||substring(MAKTX,length(short_product)+1)
 WHEN 'rubber_synonym' THEN replace(MAKTX,'FKM75','Viton75') END variant_text,
 CASE kind WHEN 'uppercase' THEN upper(long_text)
 WHEN 'typo' THEN m3_typo(product)||substring(long_text,length(product)+1)
 WHEN 'rubber_synonym' THEN replace(long_text,'FKM75','Viton75')
 WHEN 'unit_spellings' THEN replace(long_text,'mm',' MM')||CASE SPRAS WHEN 'D' THEN ' Ausgabeeinheit Stk.' ELSE ' Issue unit PC.' END
 ELSE CASE SPRAS WHEN 'D' THEN concat_ws('; ',dimension,nullif(spec_text,''),nullif(substance,''),product||' der Reihe '||series)||'.'
 ELSE concat_ws('; ',dimension,nullif(spec_text,''),nullif(substance,''),product||' in series '||series)||'.' END END variant_long
 FROM eligible e JOIN m3_variant_plan p USING(SPRAS,kind,slot)
)
SELECT * FROM rendered;
CREATE TEMP TABLE m3_observations AS
WITH all_text AS (
 SELECT MATNR,SPRAS,MAKTX,long_text,'canonical' variant,'1000' WERKS,'SAP' source_system,MEINS FROM m3_texts
 UNION ALL SELECT MATNR,SPRAS,variant_text,variant_long,kind,CASE WHEN slot%2=0 THEN '2000' ELSE '3000' END,
 CASE WHEN slot%2=0 THEN 'LEGACY_ERP' ELSE 'MIGRATION_CSV' END,CASE WHEN kind='unit_spellings' THEN CASE SPRAS WHEN 'D' THEN 'Stk' ELSE 'PC' END ELSE MEINS END FROM m3_variants
)
SELECT 'D3MO'||lpad(row_number() OVER(ORDER BY hash(202612170401::BIGINT,MATNR,SPRAS,variant),MATNR,SPRAS,variant)::VARCHAR,5,'0') record_id,
 *,upper(MAKTX) MAKTG FROM all_text;
COPY (SELECT record_id,MATNR,WERKS,source_system,SPRAS,MAKTX,MAKTG,MEINS,variant FROM m3_observations ORDER BY record_id)
 TO 'test/data/text/match_dev_v3/material_observations.csv' (HEADER);
COPY (SELECT record_id,long_text FROM m3_observations ORDER BY record_id)
 TO 'test/data/text/match_dev_v3/material_long_texts.csv' (HEADER);
CREATE TEMP TABLE m3_mast AS SELECT MATNR,'1000' WERKS,'1' STLAN,lpad((71000000+n)::VARCHAR,8,'0') STLNR,'01' STLAL FROM m3_master WHERE g=0;
CREATE TEMP TABLE m3_stpo AS
SELECT b.STLNR,lpad(component::VARCHAR,3,'0') STLKN,lpad((component*10)::VARCHAR,4,'0') POSNR,'L' POSTP,
 c.MATNR IDNRK,1.000::DECIMAL(10,3) MENGE,'ST' MEINS
 FROM m3_mast b JOIN m3_master a USING(MATNR),(VALUES (1,5),(2,4),(3,2)) parts(component,component_group),m3_master c
 WHERE c.g=component_group AND c.n=a.n;
COPY (SELECT * FROM m3_mast ORDER BY STLNR) TO 'test/data/text/match_dev_v3/material_mast.csv' (HEADER);
COPY (SELECT * FROM m3_stpo ORDER BY STLNR,STLKN) TO 'test/data/text/match_dev_v3/material_stpo.csv' (HEADER);
-- Wide reference matches the existing text_map_to_catalogue fixture schema.
-- The masked language projection, not full MAKT, defines cross-language mapping.
COPY (SELECT m.MATNR material_no,CASE WHEN m.id%3<>2 THEN e.MAKTX END canonical_en,
 CASE WHEN m.id%3<>1 THEN d.MAKTX END canonical_de,m.family material_group
 FROM m3_master m JOIN m3_texts d ON d.MATNR=m.MATNR AND d.SPRAS='D'
 JOIN m3_texts e ON e.MATNR=m.MATNR AND e.SPRAS='E' ORDER BY material_no)
 TO 'test/data/text/match_dev_v3/materials_catalogue.csv' (HEADER);
