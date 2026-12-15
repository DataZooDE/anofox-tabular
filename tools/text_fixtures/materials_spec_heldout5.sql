-- Independent amendment seed 20270102. Preserve mh5_requests and its byte ordering.
.read tools/text_fixtures/materials_spec_macros_heldout5.sql
CREATE OR REPLACE TEMP TABLE mh5s_plan AS
SELECT i+1 slot,CASE WHEN i//120 IN (0,2) THEN 'EN' ELSE 'DE' END language,i<240 cross_language,
 ['reformatted','equivalent','omitted','extra_number'][1+(i%120)//30] kind,
 CASE (i%120)//30 WHEN 0 THEN ['dn_space','dn_hyphen','decimal_style','pn_space','dimension_separators','unit_spacing'][1+i%6]
 WHEN 1 THEN ['pressure_bar','nominal_inch','metric_length'][1+i%3]
 WHEN 2 THEN 'omit_spec' ELSE ['quantity','position','date'][1+i%3] END notation
FROM range(480) r(i);
CREATE OR REPLACE TEMP TABLE mh5s_targets AS
WITH candidates AS (
 SELECT p.*,m.* EXCLUDE(canonical_en,canonical_de),
 row_number() OVER(PARTITION BY slot ORDER BY hash(20270102::BIGINT,language,cross_language,notation,material_no),material_no) rank,
 count(*) OVER(PARTITION BY slot) eligible_count
 FROM mh5s_plan p JOIN materials m ON ((language='DE' AND m.id%3=1) OR (language='EN' AND m.id%3=2))=cross_language
 WHERE CASE notation
 WHEN 'dn_space' THEN starts_with(dimension,'DN') WHEN 'dn_hyphen' THEN starts_with(dimension,'DN')
 WHEN 'decimal_style' THEN regexp_matches(dimension,'^[0-9]+\.[0-9]+ kW$')
 WHEN 'pn_space' THEN starts_with(spec,'PN')
 WHEN 'dimension_separators' THEN contains(dimension,'x')
 WHEN 'unit_spacing' THEN regexp_matches(dimension,' (mm|kW)$')
 WHEN 'pressure_bar' THEN starts_with(spec,'PN')
 WHEN 'nominal_inch' THEN material_group IN ('valve','pipe') AND dimension IN (SELECT dn FROM h5_nominal_sizes)
 WHEN 'metric_length' THEN contains(spec,'L=6000 mm')
 WHEN 'omit_spec' THEN (SELECT count(*) FROM materials other WHERE
 (other.product_en,other.substance_en,other.dimension)=(m.product_en,m.substance_en,m.dimension))=1
 ELSE true END
)
SELECT * FROM candidates WHERE rank=1+(((slot-1)%30)//CASE kind WHEN 'reformatted' THEN 6 WHEN 'equivalent' THEN 3 ELSE 1 END)%eligible_count;
CREATE OR REPLACE TEMP TABLE mh5s_rendered AS
WITH localized AS (
 SELECT *,CASE WHEN language='DE' THEN product_de ELSE product_en END product,
 CASE WHEN language='DE' THEN substance_de ELSE substance_en END substance,
 CASE WHEN language='DE' THEN h5_de_spec(dimension) ELSE dimension END dim,
 CASE WHEN language='DE' THEN h5_de_spec(spec) ELSE spec END local_spec,
 h5_pick(20270102,slot,'noise',0,4) noise,h5_pick(20270102,slot,'layout',0,4) layout,h5_pick(20270102,slot,'suffix',0,4) suffix
 FROM mh5s_targets
)
SELECT *,CASE noise WHEN 0 THEN h5_typo(product) WHEN 1 THEN h5_ascii_de(product)
 WHEN 2 THEN replace(replace(replace(product,'Electric motor','elec motor'),'Elektromotor','E.-Motor'),'Rillenkugellager','Rillen-Kugellager')
 ELSE product END rendered_product,
 CASE notation WHEN 'dn_space' THEN replace(dim,'DN','DN ') WHEN 'dn_hyphen' THEN replace(dim,'DN','DN-')
 WHEN 'decimal_style' THEN CASE WHEN language='DE' THEN dimension ELSE replace(dimension,'.',',') END
 WHEN 'dimension_separators' THEN replace(dim,'x',CASE WHEN ((slot-1)%30)//6%2=0 THEN ' × ' ELSE ' x ' END)
 WHEN 'unit_spacing' THEN regexp_replace(dim,' (mm|kW)$','\1')
 WHEN 'nominal_inch' THEN (SELECT 'NPS '||nps||' in' FROM h5_nominal_sizes WHERE dn=dimension)
 ELSE dim END rendered_dimension,
 CASE notation WHEN 'pn_space' THEN replace(local_spec,'PN','PN ')
 WHEN 'pressure_bar' THEN regexp_replace(local_spec,'PN([0-9]+)','\1 bar')
 WHEN 'metric_length' THEN replace(local_spec,'L=6000 mm',CASE WHEN language='DE' THEN 'L=6,0 m' ELSE 'L=6.0 m' END)
 WHEN 'omit_spec' THEN '' ELSE local_spec END rendered_spec,
 CASE notation WHEN 'quantity' THEN CASE WHEN language='DE' THEN '; Bestellmenge: ' ELSE '; order quantity: ' END||(2+h5_pick(20270102,slot,'extra',0,48))
 WHEN 'position' THEN CASE WHEN language='DE' THEN '; Belegposition: ' ELSE '; document position: ' END||(10+h5_pick(20270102,slot,'extra',0,90))
 WHEN 'date' THEN CASE WHEN language='DE' THEN '; Bedarfsdatum: ' ELSE '; requisition date: ' END||(DATE '2027-07-01'+h5_pick(20270102,slot,'extra',0,90)::INTEGER)::VARCHAR
 ELSE '' END extra_text,
 'H5M'||lpad((1260+row_number() OVER(ORDER BY hash(20270102::BIGINT,slot,'record-id'),slot))::VARCHAR,4,'0') record_id
FROM localized;
CREATE OR REPLACE TEMP TABLE mh5s_requests AS
SELECT record_id,language,h5_spec_description(language,rendered_product,substance,rendered_dimension,rendered_spec,layout,suffix,extra_text) description,
 material_no,'H5M-'||sha256('20270102/spec-request/'||slot) entity_id,'heldout5' split,cross_language,
 product_en,substance_en,dimension,spec,'matched' family FROM mh5s_rendered;
COPY (SELECT record_id,kind,notation,rendered_dimension,rendered_spec,extra_text,
 CASE WHEN kind='omitted' THEN 'spec' ELSE '' END omitted_field FROM mh5s_rendered ORDER BY record_id)
TO 'test/data/text/materials_spec_heldout5_truth.csv' (HEADER,NULL '',NEW_LINE '\n');
