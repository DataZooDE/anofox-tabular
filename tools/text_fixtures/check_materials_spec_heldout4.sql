-- Amendment contract, intentionally written before the appended requests.
SELECT assert_ok(count(*)=1740 AND count(DISTINCT record_id)=1740 AND count(DISTINCT entity_id)=1740,
 'heldout4 amendment requires 1260 original plus 480 unique requests',count(*)) FROM mh4;
CREATE TEMP VIEW h4_spec_truth AS SELECT * FROM read_csv('test/data/text/materials_spec_heldout4_truth.csv',all_varchar=true);
SELECT assert_ok(count(*)=480 AND count(DISTINCT record_id)=480,'480 specification truth rows',count(*)) FROM h4_spec_truth;
SELECT assert_ok(count(*)=0,'specification truth covers exactly appended requests',count(*)) FROM
 (SELECT * FROM mh4 WHERE record_id[4:]::INTEGER>1260) m FULL JOIN h4_spec_truth t USING(record_id)
 WHERE m.record_id IS NULL OR t.record_id IS NULL OR m.material_no IS NULL;
SELECT assert_ok(count(*)=16 AND min(n)=30 AND max(n)=30,
 'four specification kinds equally represented in every direction',count(*)) FROM (
 SELECT m.language,m.cross_language,t.kind,count(*) n FROM mh4 m JOIN h4_spec_truth t USING(record_id) GROUP BY ALL);
SELECT assert_ok(count(*)=0,'specification kinds only in truth',count(*)) FROM h4_spec_truth
 WHERE kind NOT IN ('reformatted','equivalent','omitted','extra_number');
.read tools/text_fixtures/materials_spec_macros.sql
SELECT assert_ok(sha256(blob_slice(content,0,269200))='39c577a63180c7fc99244e9e357f54f9b5e99c0825aa7240e4fc34038a8cdfaf',
 'original 1260 request bytes are a frozen file prefix') FROM read_blob('test/data/text/materials_messy_heldout4.csv');
SELECT assert_ok(sha256(blob_slice(content,0,73159))='9a123a4909334152d9bf5df477ec9caa6703eb37cb10af331c6bbbe8616aaeb6',
 'original 1260 case bytes are a frozen file prefix') FROM read_blob('test/data/text/materials_cases_heldout4.csv');
CREATE TEMP VIEW h4_spec_catalogue AS
SELECT DISTINCT m.material_no,c.product_en,c.substance_en,c.dimension,c.spec
FROM messy m JOIN cases c USING(record_id) WHERE m.material_no IS NOT NULL;
CREATE TEMP VIEW h4_spec_observed AS
WITH ids AS (
 SELECT slot,'H4M'||lpad((1260+row_number() OVER(ORDER BY hash(20261229::BIGINT,slot,'record-id'),slot))::VARCHAR,4,'0') record_id
 FROM range(1,481) r(slot)
), fields AS (
 SELECT m.*,t.* EXCLUDE(record_id),slot,c.product_en,c.substance_en,c.dimension,c.spec,
 CASE WHEN m.language='DE' THEN p.text_de ELSE p.text_en END product,
 CASE WHEN m.language='DE' THEN s.text_de ELSE s.text_en END substance,
 pick(20261229,slot,'noise',0,4) noise,pick(20261229,slot,'layout',0,4) layout,pick(20261229,slot,'suffix',0,4) suffix
 FROM mh4 m JOIN h4_spec_truth t USING(record_id) JOIN ids USING(record_id) JOIN mc4 c USING(record_id)
 JOIN read_csv('tools/text_fixtures/vocab/products.csv') p ON p.text_en=c.product_en
 JOIN read_csv('tools/text_fixtures/vocab/substances.csv') s ON s.text_en=c.substance_en
)
SELECT *,CASE noise WHEN 0 THEN typo(product) WHEN 1 THEN ascii_de(product)
 WHEN 2 THEN replace(replace(replace(product,'Electric motor','elec motor'),'Elektromotor','E.-Motor'),'Rillenkugellager','Rillen-Kugellager')
 ELSE product END rendered_product,
 CASE WHEN language='DE' THEN de_spec(dimension) ELSE dimension END original_dimension,
 CASE WHEN language='DE' THEN de_spec(spec) ELSE spec END original_spec FROM fields;
-- Bind audit fields to the ACTUAL description before using their normalized values.
SELECT assert_ok(count(*)=480 AND bool_and(description=h4_spec_description(language,rendered_product,substance,
 rendered_dimension,coalesce(rendered_spec,''),layout,suffix,coalesce(extra_text,''))),
 'rendered specification truth exactly reconstructs the input text',count(*)) FROM h4_spec_observed;
SELECT assert_ok(count(*)=0,'all displayed dimensions equal their catalogue values after normalization',count(*))
FROM h4_spec_observed WHERE h4_dimension_value(rendered_dimension) IS DISTINCT FROM h4_dimension_value(dimension);
SELECT assert_ok(count(*)=0,'reformatted and equivalent specification values still equal catalogue values',count(*))
FROM h4_spec_observed WHERE kind<>'omitted' AND h4_spec_value(rendered_spec) IS DISTINCT FROM h4_spec_value(spec);
SELECT assert_ok(count(*)=0,'exactly one specification edit kind per request',count(*)) FROM h4_spec_observed
WHERE CASE kind
 WHEN 'reformatted' THEN NOT (coalesce(extra_text,'')='' AND coalesce(omitted_field,'')='' AND
 ((rendered_dimension<>original_dimension)::INTEGER+(rendered_spec<>original_spec)::INTEGER)=1)
 WHEN 'equivalent' THEN NOT (coalesce(extra_text,'')='' AND coalesce(omitted_field,'')='' AND
 ((rendered_dimension<>original_dimension)::INTEGER+(rendered_spec<>original_spec)::INTEGER)=1)
 WHEN 'omitted' THEN NOT (coalesce(extra_text,'')='' AND omitted_field='spec' AND coalesce(rendered_spec,'')='' AND rendered_dimension=original_dimension)
 WHEN 'extra_number' THEN NOT (coalesce(extra_text,'')<>'' AND coalesce(omitted_field,'')='' AND rendered_dimension=original_dimension AND rendered_spec=original_spec)
 ELSE true END;
-- Count candidates against ALL 300 keys, not only the language-eligible subset.
SELECT assert_ok(count(*)=120 AND bool_and(candidates=1 AND matching_key=material_no),
 'omitting the spec leaves exactly one catalogue entry, the gold key',count(*)) FROM (
 SELECT o.record_id,o.material_no,count(c.material_no) candidates,min(c.material_no) matching_key
 FROM h4_spec_observed o LEFT JOIN h4_spec_catalogue c ON o.product_en=c.product_en AND o.substance_en=c.substance_en
 AND h4_dimension_value(o.rendered_dimension)=h4_dimension_value(c.dimension)
 WHERE o.kind='omitted' GROUP BY o.record_id,o.material_no);
SELECT assert_ok(count(*)=0,'extra numbers are explicitly quantity, position, or date metadata',count(*))
FROM h4_spec_observed WHERE kind='extra_number' AND NOT
 ((notation='quantity' AND regexp_full_match(extra_text,'; (Menge|quantity): [0-9]+')) OR
 (notation='position' AND regexp_full_match(extra_text,'; (Position|line number): [0-9]+')) OR
 (notation='date' AND regexp_full_match(extra_text,'; (Abrufdatum|call-off date): [0-9]{4}-[0-9]{2}-[0-9]{2}')));
SELECT assert_ok(count(*)=0,'messy group exact surfaces differ from frozen original group',count(*))
FROM mh4 n JOIN mh4 o ON n.description=o.description
WHERE n.record_id[4:]::INTEGER>1260 AND o.record_id[4:]::INTEGER<=1260;
SELECT assert_ok(count(*)=0,'all specification audit fields are labels only',count(*)) FROM read_csv('test/data/text/columns.csv')
WHERE file='materials_spec_heldout4_truth.csv' AND role<>'label';
-- Independent known-value probes for normalization, including non-equivalence.
SELECT assert_ok(h4_dimension_value('DN-50')=h4_dimension_value('DN 50')
 AND h4_dimension_value('NPS 2 in')=h4_dimension_value('DN50')
 AND h4_dimension_value('35 × 50 × 7mm')=h4_dimension_value('35x50x7 mm')
 AND h4_spec_value('PN 16')=h4_spec_value('16 bar')
 AND h4_spec_value('L=0,6 m')=h4_spec_value('L=600 mm')
 AND h4_spec_value('L=0,6 m')<>h4_spec_value('L=6000 mm')
 AND h4_spec_value('L=6.0004 m')<>h4_spec_value('L=6000 mm')
 AND h4_dimension_value('NPS 3 in')<>h4_dimension_value('DN50')
 AND h4_dimension_value('NPS 11/4 in') IS NULL, 'specification normalization known-value probes');

WITH expected(kind,notation,n) AS (VALUES
 ('reformatted','dn_space',5),('reformatted','dn_hyphen',5),('reformatted','decimal_style',5),
 ('reformatted','pn_space',5),('reformatted','dimension_separators',5),('reformatted','unit_spacing',5),
 ('equivalent','pressure_bar',10),('equivalent','nominal_inch',10),('equivalent','metric_length',10),
 ('omitted','omit_spec',30),('extra_number','quantity',10),('extra_number','position',10),('extra_number','date',10)),
 quotas AS (SELECT * FROM expected,(VALUES ('EN','true'),('DE','true'),('EN','false'),('DE','false')) c(language,cross_language)),
 actual AS (SELECT kind,notation,language,cross_language,count(*) n FROM h4_spec_observed GROUP BY ALL)
SELECT assert_ok(count(*)=0,'all specification subtypes have fixed per-direction quotas',count(*))
FROM actual a FULL JOIN quotas q USING(kind,notation,language,cross_language) WHERE a.n IS DISTINCT FROM q.n;

-- Syntax distinguishes harmless reformatting from equivalent-unit notation;
-- canonical equality above separately proves the numeric values.
SELECT assert_ok(count(*)=0,'rendered syntax agrees with its declared specification kind and notation',count(*))
FROM h4_spec_observed WHERE (CASE notation
 WHEN 'dn_space' THEN rendered_dimension=replace(original_dimension,'DN','DN ')
 WHEN 'dn_hyphen' THEN rendered_dimension=replace(original_dimension,'DN','DN-')
 WHEN 'decimal_style' THEN rendered_dimension=CASE WHEN language='DE' THEN dimension ELSE replace(dimension,'.',',') END
 WHEN 'pn_space' THEN rendered_spec=replace(original_spec,'PN','PN ')
 WHEN 'dimension_separators' THEN rendered_dimension IN (replace(original_dimension,'x',' x '),replace(original_dimension,'x',' × '))
 WHEN 'unit_spacing' THEN rendered_dimension=regexp_replace(original_dimension,' (mm|kW)$','\1')
 WHEN 'pressure_bar' THEN regexp_matches(rendered_spec,'^[0-9]+ bar')
 WHEN 'nominal_inch' THEN regexp_full_match(rendered_dimension,'NPS [0-9 /]+ in')
 WHEN 'metric_length' THEN regexp_matches(rendered_spec,'L=[0-9]+[,.][0-9]+ m$')
 ELSE true END) IS NOT TRUE;
SELECT assert_ok(count(*) FILTER(WHERE contains(rendered_dimension,'×'))=12
 AND count(*) FILTER(WHERE contains(rendered_dimension,' x '))=8,
 'both multiplication-sign and spaced-x dimension formats are exercised')
FROM h4_spec_observed WHERE notation='dimension_separators';
