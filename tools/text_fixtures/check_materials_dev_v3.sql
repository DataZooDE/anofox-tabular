-- Standalone SAP-style practice contracts; also included by the full dev check.
.bail on
SET threads=4;
CREATE OR REPLACE MACRO demand(c,m) AS CASE WHEN coalesce(c,false) THEN true ELSE error(m) END;
CREATE TEMP TABLE m3_mara AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_mara.csv',all_varchar=true);
CREATE TEMP TABLE m3_makt AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_makt.csv',all_varchar=true);
CREATE TEMP TABLE m3_pairs AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_pairs.csv');
CREATE TEMP TABLE m3_pair_cases AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_pair_cases.csv',types={'left_matnr':'VARCHAR','right_matnr':'VARCHAR'});
SELECT demand(count(*)=2050 AND count(DISTINCT MATNR)=2050 AND bool_and(regexp_full_match(MATNR,'0[0-9]{17}')),'2050 unique 18-character zero-prefixed MATNRs') FROM m3_mara;
SELECT demand(count(*)=4100 AND count(DISTINCT (MATNR,SPRAS))=4100 AND bool_and(SPRAS IN ('D','E') AND length(MAKTX) BETWEEN 1 AND 40 AND MAKTG=upper(MAKTX)),'MAKT bilingual keys, <=40 characters and uppercase MAKTG') FROM m3_makt;
SELECT demand(count(*)=4608 AND count(*) FILTER(WHERE is_match)=1152 AND count(DISTINCT (left_id,right_id))=4608,'material pairs: 1152 positive / 3456 negative') FROM m3_pairs;
SELECT demand(count(*)=2 AND min(n)>=400,'at least 400 material positives per language') FROM
 (SELECT language,count(*) n FROM m3_pairs JOIN m3_pair_cases USING(pair_id) WHERE is_match AND NOT cross_language GROUP BY language);
SELECT demand(count(*)>=150 AND bool_and(report_only),'cross-language positives are report-only') FROM m3_pairs JOIN m3_pair_cases USING(pair_id) WHERE is_match AND cross_language;
SELECT demand(count(*)=6 AND min(n)>=40,'all six material hard-negative kinds have usable denominators') FROM
 (SELECT difficulty,count(*) n FROM m3_pairs WHERE NOT is_match AND difficulty<>'easy' GROUP BY difficulty);
CREATE TEMP TABLE m3_attrs AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_attributes.csv',all_varchar=true);
CREATE TEMP TABLE m3_obs AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_observations.csv',all_varchar=true);
CREATE TEMP TABLE m3_long AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_long_texts.csv',all_varchar=true);
CREATE TEMP TABLE m3_mast_check AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_mast.csv',all_varchar=true);
CREATE TEMP TABLE m3_stpo_check AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_stpo.csv',all_varchar=true);
CREATE TEMP TABLE m3_catalogue AS SELECT * FROM read_csv('test/data/text/match_dev_v3/materials_catalogue.csv',all_varchar=true);
CREATE TEMP TABLE m3_requests AS SELECT * FROM read_csv('test/data/text/match_dev_v3/materials_messy.csv',all_varchar=true);
CREATE TEMP TABLE m3_mapping_cases AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_mapping_cases.csv',all_varchar=true);
CREATE TEMP TABLE m3_families_check AS SELECT * FROM read_csv('test/data/text/match_dev_v3/material_text_families.csv',all_varchar=true);
CREATE OR REPLACE MACRO m3_norm(s) AS regexp_replace(replace(lower(s),'viton75','fkm75'),'\s+','','g');
SELECT demand(count(*)=0,'all MAKT and attribute keys resolve to MARA') FROM m3_makt t FULL JOIN m3_mara m USING(MATNR)
 WHERE t.MATNR IS NULL OR m.MATNR IS NULL;
SELECT demand(count(*)=2050 AND count(DISTINCT MATNR)=2050,'one typed specification per material') FROM m3_attrs;
SELECT demand(count(*)=0,'every attribute row resolves to MARA') FROM m3_attrs a FULL JOIN m3_mara m USING(MATNR) WHERE a.MATNR IS NULL OR m.MATNR IS NULL;
SELECT demand(count(*)=5060 AND count(DISTINCT record_id)=5060 AND bool_and(length(MAKTX) BETWEEN 1 AND 40 AND length(MAKTG)<=40 AND MAKTG=upper(MAKTX)),
 'all 5060 observations obey SAP short-text limit and uppercase matchcode') FROM m3_obs;
SELECT demand(count(*)=0,'observation keys resolve and have D/E languages') FROM m3_obs o LEFT JOIN m3_mara m USING(MATNR) WHERE m.MATNR IS NULL OR o.SPRAS NOT IN ('D','E');
SELECT demand(count(*)=0,'canonical observations exactly equal MAKT') FROM m3_obs o JOIN m3_makt m USING(MATNR,SPRAS)
 WHERE o.variant='canonical' AND (o.MAKTX<>m.MAKTX OR o.MAKTG<>m.MAKTG);
SELECT demand(count(*)=5060 AND count(DISTINCT record_id)=5060,'one long text for each observation') FROM m3_long;
SELECT demand(count(*)=0,'long text keys resolve exactly') FROM m3_obs o FULL JOIN m3_long l USING(record_id) WHERE o.record_id IS NULL OR l.record_id IS NULL;
-- Test actual input fields, independently of renderer implementation: every
-- identity-bearing attribute survives short/long formatting; no truncation.
WITH surfaces AS (
 SELECT MATNR,SPRAS,MAKTX text FROM m3_makt
 UNION ALL SELECT MATNR,SPRAS,MAKTX FROM m3_obs
 UNION ALL SELECT MATNR,SPRAS,long_text FROM m3_obs JOIN m3_long USING(record_id)
), atoms AS (
 SELECT MATNR,'DE/EN' language,unnest([series,dimension,pressure,grade,rubber,motor_spec,efficiency,blades]) atom FROM m3_attrs
 UNION ALL SELECT MATNR,'D',shape_de FROM m3_attrs UNION ALL SELECT MATNR,'E',shape_en FROM m3_attrs
)
SELECT demand(count(*)=0,'all specification values survive actual short and long text without truncation') FROM surfaces s JOIN atoms a USING(MATNR)
 WHERE a.atom IS NOT NULL AND a.language IN ('DE/EN',s.SPRAS) AND NOT contains(m3_norm(s.text),m3_norm(a.atom));
SELECT demand(count(*)=0,'canonical short texts never have conflicting material gold') FROM
 (SELECT SPRAS,m3_norm(MAKTX),count(DISTINCT MATNR) n FROM m3_makt GROUP BY ALL HAVING n>1);
SELECT demand(count(*)=0,'pair texts, endpoints, and material identity labels resolve') FROM m3_pairs p
 LEFT JOIN m3_obs a ON p.left_id=a.record_id LEFT JOIN m3_obs b ON p.right_id=b.record_id
 WHERE a.record_id IS NULL OR b.record_id IS NULL OR p.left_text<>a.MAKTX OR p.right_text<>b.MAKTX
 OR p.is_match<>(a.MATNR=b.MATNR) OR p.left_id>=p.right_id OR p.split<>'development_v3';
SELECT demand(count(*)=4608 AND count(DISTINCT pair_id)=4608,'one material-pair case per pair') FROM m3_pair_cases;
SELECT demand(count(*)=0,'pair case MATNR/language/report-only flags agree with source') FROM m3_pairs p
 JOIN m3_pair_cases c USING(pair_id) JOIN m3_obs a ON p.left_id=a.record_id JOIN m3_obs b ON p.right_id=b.record_id
 WHERE c.left_matnr::VARCHAR<>a.MATNR OR c.right_matnr::VARCHAR<>b.MATNR
 OR c.cross_language<>(a.SPRAS<>b.SPRAS) OR c.report_only<>c.cross_language
 OR c.language<>CASE WHEN a.SPRAS<>b.SPRAS THEN 'DE_EN' WHEN a.SPRAS='D' THEN 'DE' ELSE 'EN' END;
SELECT demand(count(*)=12 AND min(n)=80 AND max(n)=80,'six positive perturbations represented 80 times per language') FROM
 (SELECT language,difficulty,count(*) n FROM m3_pairs JOIN m3_pair_cases USING(pair_id) WHERE is_match AND NOT cross_language GROUP BY ALL);
SELECT demand(count(*)=960,'same-language positives cross plants and source systems') FROM m3_pairs p
 JOIN m3_pair_cases c USING(pair_id) JOIN m3_obs a ON a.record_id=p.left_id JOIN m3_obs b ON b.record_id=p.right_id
 WHERE p.is_match AND NOT c.cross_language AND a.WERKS<>b.WERKS AND a.source_system<>b.source_system;
SELECT demand(count(*)=0,'ST/Stk/PC are equivalent observation unit spellings') FROM m3_obs WHERE MEINS NOT IN ('ST','Stk','PC');
SELECT demand(count(*)=250 AND count(DISTINCT STLNR)=250 AND count(DISTINCT MATNR)=250,'250 assembly BOM headers') FROM m3_mast_check;
SELECT demand(count(*)=750 AND count(DISTINCT (STLNR,STLKN))=750,'750 unique BOM items') FROM m3_stpo_check;
SELECT demand(count(*)=0,'BOM references resolve, use positive quantities and cannot self-reference') FROM m3_stpo_check s
 LEFT JOIN m3_mast_check h USING(STLNR) LEFT JOIN m3_mara a ON a.MATNR=h.MATNR LEFT JOIN m3_mara b ON b.MATNR=s.IDNRK
 WHERE h.STLNR IS NULL OR a.MATNR IS NULL OR b.MATNR IS NULL OR h.MATNR=s.IDNRK OR s.MENGE::DECIMAL<=0 OR s.MEINS<>b.MEINS;
SELECT demand(count(*)=250 AND bool_and(n=3),'three components per pump assembly') FROM (SELECT STLNR,count(*) n FROM m3_stpo_check GROUP BY STLNR);
-- The graph is acyclic: assemblies are pumps; component kinds are never pumps.
SELECT demand(count(*)=0,'BOM kinds enforce an acyclic pump/component graph') FROM m3_mast_check h JOIN m3_stpo_check s USING(STLNR)
 JOIN m3_attrs a ON a.MATNR=h.MATNR JOIN m3_attrs b ON b.MATNR=s.IDNRK
 WHERE a.family<>'pump' OR b.family NOT IN ('housing','impeller','mechanical_seal');
CREATE TEMP TABLE m3_negative_specs AS SELECT p.difficulty,a.*,b.MATNR b_matnr,b.family b_family,b.dimension b_dimension,
 b.pressure b_pressure,b.grade b_grade,b.rubber b_rubber,b.motor_spec b_motor_spec,b.efficiency b_efficiency,
 b.blades b_blades,b.shape_de b_shape_de,b.shape_en b_shape_en
 FROM m3_pairs p JOIN m3_pair_cases c USING(pair_id) JOIN m3_attrs a ON a.MATNR=c.left_matnr::VARCHAR JOIN m3_attrs b ON b.MATNR=c.right_matnr::VARCHAR WHERE NOT p.is_match;
SELECT demand(count(*)=0,'size negatives change only size within a family') FROM m3_negative_specs WHERE difficulty='different_size' AND NOT
 (family=b_family AND dimension<>b_dimension AND (pressure,grade,rubber,motor_spec,efficiency,blades,shape_de,shape_en) IS NOT DISTINCT FROM (b_pressure,b_grade,b_rubber,b_motor_spec,b_efficiency,b_blades,b_shape_de,b_shape_en));
SELECT demand(count(*)=0,'pressure negatives change only PN within a family') FROM m3_negative_specs WHERE difficulty='different_pressure' AND NOT
 (family=b_family AND pressure<>b_pressure AND (dimension,grade,rubber,motor_spec,efficiency,blades,shape_de,shape_en) IS NOT DISTINCT FROM (b_dimension,b_grade,b_rubber,b_motor_spec,b_efficiency,b_blades,b_shape_de,b_shape_en));
SELECT demand(count(*)=0,'grade negatives are 1.4301 versus 1.4571, with other specifications fixed') FROM m3_negative_specs WHERE difficulty='different_grade' AND NOT
 (family=b_family AND list_sort([grade,b_grade])=['1.4301','1.4571'] AND (dimension,pressure,rubber,motor_spec,efficiency,blades,shape_de,shape_en) IS NOT DISTINCT FROM (b_dimension,b_pressure,b_rubber,b_motor_spec,b_efficiency,b_blades,b_shape_de,b_shape_en));
SELECT demand(count(*)=0,'rubber negatives distinguish NBR from FKM, not FKM from Viton') FROM m3_negative_specs WHERE difficulty='different_rubber' AND NOT
 (family=b_family AND (rubber='FKM75' OR b_rubber='FKM75') AND (starts_with(rubber,'NBR') OR starts_with(b_rubber,'NBR'))
 AND (dimension,pressure,grade,motor_spec,efficiency,blades,shape_de,shape_en) IS NOT DISTINCT FROM (b_dimension,b_pressure,b_grade,b_motor_spec,b_efficiency,b_blades,b_shape_de,b_shape_en));
SELECT demand(count(*)=0,'BOM hard negatives are real parent/component links') FROM m3_negative_specs n WHERE difficulty='bom_parent_component'
 AND NOT EXISTS (SELECT 1 FROM m3_mast_check h JOIN m3_stpo_check s USING(STLNR) WHERE (h.MATNR=n.MATNR AND s.IDNRK=n.b_matnr) OR (h.MATNR=n.b_matnr AND s.IDNRK=n.MATNR));
SELECT demand(count(*)=0,'spare/finished negatives link ERSA modules to FERT assemblies of the same size, pressure and grade')
 FROM m3_negative_specs n JOIN m3_mara a ON a.MATNR=n.MATNR JOIN m3_mara b ON b.MATNR=n.b_matnr WHERE difficulty='spare_vs_finished' AND NOT
 (list_sort([a.MTART,b.MTART])=['ERSA','FERT'] AND list_sort([n.family,n.b_family])=['pump','pump_module'] AND (dimension,pressure,grade) IS NOT DISTINCT FROM (b_dimension,b_pressure,b_grade));
.read tools/text_fixtures/match_heldout2_macros.sql
CREATE TEMP TABLE m3_old_requests AS SELECT * FROM read_csv('test/data/text/materials_messy*.csv',all_varchar=true,union_by_name=true);
CREATE TEMP TABLE m3_old_surfaces AS SELECT match_surface(description) surface FROM m3_old_requests
 UNION SELECT match_surface(canonical_en) FROM read_csv('test/data/text/materials_catalogue.csv',all_varchar=true) WHERE canonical_en IS NOT NULL
 UNION SELECT match_surface(canonical_de) FROM read_csv('test/data/text/materials_catalogue.csv',all_varchar=true) WHERE canonical_de IS NOT NULL;
SELECT demand(count(*)=0,'all MATNR keys disjoint from earlier material catalogue and heldout2-5 targets') FROM m3_mara m JOIN
 (SELECT material_no FROM m3_old_requests WHERE material_no IS NOT NULL UNION SELECT material_no FROM read_csv('test/data/text/materials_catalogue.csv',all_varchar=true)
 UNION SELECT col_m FROM read_csv('test/data/text/customers_mixed.csv',all_varchar=true)) old ON m.MATNR=old.material_no;
SELECT demand(count(*)=0,'all material request identities disjoint from every earlier split') FROM m3_requests n JOIN m3_old_requests o
 ON n.record_id=o.record_id OR n.entity_id=o.entity_id;
SELECT demand(count(*)=0,'material short, long and request surfaces never reuse earlier fixtures') FROM (
 SELECT match_surface(MAKTX) surface FROM m3_obs UNION SELECT match_surface(MAKTG) FROM m3_obs
 UNION SELECT match_surface(long_text) FROM m3_long UNION SELECT match_surface(description) FROM m3_requests
 ) n JOIN m3_old_surfaces o USING(surface);
SELECT demand(count(*)=0,'new authored product series are absent from earlier material descriptions') FROM
 (SELECT DISTINCT series FROM m3_families_check WHERE kind='product_series') f JOIN m3_old_surfaces o ON
 contains(' '||o.surface||' ',' '||match_surface(f.series)||' ');
SELECT demand(count(*)=0,'new order request prefixes are absent from earlier descriptions') FROM m3_families_check f JOIN m3_old_surfaces o
 ON starts_with(o.surface,match_surface(split_part(f.template,'{description}',1))) WHERE f.kind='order_request';
SELECT demand(count(*)=800 AND count(DISTINCT record_id)=800 AND count(DISTINCT entity_id)=800 AND bool_and(split='development_v3'),'800 unique practice order-line requests') FROM m3_requests;
SELECT demand(count(*)=4 AND bool_and(n=CASE WHEN cross_language='true' THEN 100 ELSE 300 END AND keys=n),
 'mapping cohorts have 300 same-language or 100 cross-language distinct targets each') FROM (
 SELECT language,cross_language,count(*) n,count(DISTINCT material_no) keys FROM m3_requests GROUP BY ALL);
SELECT demand(count(*)=0,'mapping gold keys and cross-language exposure resolve') FROM m3_requests r LEFT JOIN m3_catalogue c USING(material_no)
 WHERE c.material_no IS NULL OR r.cross_language::BOOLEAN<>CASE r.language WHEN 'DE' THEN c.canonical_de IS NULL ELSE c.canonical_en IS NULL END;
SELECT demand(count(*)=0,'catalogue strings are exact MAKT texts, with intended language masks') FROM m3_catalogue c
 JOIN m3_makt d ON d.MATNR=c.material_no AND d.SPRAS='D' JOIN m3_makt e ON e.MATNR=c.material_no AND e.SPRAS='E'
 WHERE (c.canonical_de IS NOT NULL AND c.canonical_de<>d.MAKTX) OR (c.canonical_en IS NOT NULL AND c.canonical_en<>e.MAKTX)
 OR (c.canonical_en IS NULL AND c.canonical_de IS NULL);
SELECT demand(count(*)=2050 AND count(DISTINCT material_no)=2050,'mapping catalogue covers all materials') FROM m3_catalogue;
SELECT demand(count(*)=800 AND count(DISTINCT record_id)=800,'one mapping case per request') FROM m3_mapping_cases;
SELECT demand(count(*)=0,'mapping case target and language annotations agree with actual input') FROM m3_mapping_cases t
 FULL JOIN m3_requests r USING(record_id) WHERE t.record_id IS NULL OR r.record_id IS NULL OR t.MATNR<>r.material_no
 OR t.report_only<>r.cross_language OR t.source_spras<>CASE r.language WHEN 'DE' THEN 'D' ELSE 'E' END
 OR (t.source_spras<>t.target_spras)<>r.cross_language::BOOLEAN;
WITH atoms AS (SELECT MATNR,unnest([series,dimension,pressure,grade,rubber,motor_spec,efficiency,blades]) atom FROM m3_attrs)
SELECT demand(count(*)=0,'order-line requests retain every identity-bearing specification') FROM m3_requests r JOIN atoms a ON a.MATNR=r.material_no
 WHERE a.atom IS NOT NULL AND NOT contains(m3_norm(r.description),m3_norm(a.atom));
SELECT demand(count(*)=15 AND count(DISTINCT text_family_id)=15,'all nine product and six request text families recorded') FROM m3_families_check;
SELECT demand(count(*)=0,'all observed product and mapping template families resolve') FROM
 (SELECT text_family_id FROM m3_attrs UNION SELECT template_id FROM m3_mapping_cases) f ANTI JOIN m3_families_check USING(text_family_id);
SELECT demand(count(*)=0,'all MATNRs and text families appear exactly in heldout6 ledger') FROM
 (SELECT 'material' entity_domain,MATNR entity_id FROM m3_mara UNION ALL SELECT 'material_text_family',text_family_id FROM m3_families_check) expected
 FULL JOIN (SELECT * FROM read_csv('test/data/text/match_dev_v3/exclusions.csv',all_varchar=true) WHERE entity_domain IN ('material','material_text_family')) e USING(entity_domain,entity_id)
 WHERE expected.entity_id IS NULL OR e.entity_id IS NULL;
SELECT demand(count(*)=8512 AND count(DISTINCT (entity_domain,entity_id))=8512,'extended ledger reserves every old and new entity') FROM read_csv('test/data/text/match_dev_v3/exclusions.csv',all_varchar=true) WHERE entity_domain NOT IN ('vendor','product_kind_material','product_kind_family');
SELECT demand(count(*)=3 AND count(DISTINCT seed)=3,'three fresh material seeds reserved') FROM read_csv('test/data/text/match_dev_v3/seeds.csv',all_varchar=true)
 WHERE (component,seed) IN (('material_generation','202612170401'),('material_pair_sampling','202612170402'),('material_mapping','202612170403'));
SELECT demand(count(*)=0,'material labels and provenance never become input columns') FROM read_csv('test/data/text/match_dev_v3/columns.csv')
 WHERE role='input' AND (file IN ('material_attributes.csv','material_pair_cases.csv','materials_cases.csv','material_mapping_cases.csv','material_text_families.csv','material_mast.csv','material_stpo.csv')
 OR (file='material_observations.csv' AND "column" IN ('MATNR','variant','source_system','WERKS')));
SELECT demand(list_sort(list(column_name))=['MAKTG','MAKTX','MATNR','SPRAS'],'MAKT schema') FROM (DESCRIBE m3_makt);
SELECT demand(list_sort(list(column_name))=['MATKL','MATNR','MEINS','MTART'],'MARA-like schema') FROM (DESCRIBE m3_mara);
SELECT demand(list_sort(list(column_name))=['MATNR','STLAL','STLAN','STLNR','WERKS'],'MAST-like schema') FROM (DESCRIBE m3_mast_check);
SELECT demand(list_sort(list(column_name))=['IDNRK','MEINS','MENGE','POSNR','POSTP','STLKN','STLNR'],'STPO-like schema') FROM (DESCRIBE m3_stpo_check);
WITH new_headers AS (
 SELECT regexp_extract(filename,'[^/]+$') file,split_part(content,chr(10),1) header FROM read_text([
 'test/data/text/match_dev_v3/materials_catalogue.csv','test/data/text/match_dev_v3/materials_messy.csv','test/data/text/match_dev_v3/materials_cases.csv'])),
 old_headers AS (SELECT regexp_extract(filename,'[^/]+$') file,split_part(content,chr(10),1) header FROM read_text([
 'test/data/text/materials_catalogue.csv','test/data/text/materials_messy.csv','test/data/text/materials_cases.csv']))
SELECT demand(count(*)=3 AND bool_and(n.header=o.header),'mapping schemas exactly match existing text_map_to_catalogue fixtures') FROM new_headers n JOIN old_headers o USING(file);
SELECT demand(count(*)=0,'every practice CSV is nonempty and <=2 MB') FROM read_blob('test/data/text/match_dev_v3/*.csv') WHERE size=0 OR size>2000000;
SELECT 'SAP-style material practice checks passed' status;
SELECT demand(list_sort(list(DISTINCT MTART))=['ERSA','FERT','HALB','ROH'] AND bool_and(MEINS='ST'),'all four material types with piece base units') FROM m3_mara;
SELECT demand(count(*)>0,'mm versus MM unit spelling is exercised') FROM m3_obs WHERE variant='unit_spellings' AND contains(MAKTX,' MM');
SELECT demand(list_sort(list(column_name))=['MAKTG','MAKTX','MATNR','MEINS','SPRAS','WERKS','record_id','source_system','variant'],'plant/legacy observation schema') FROM (DESCRIBE m3_obs);
SELECT demand(list_sort(list(column_name))=['long_text','record_id'],'long-description lookup schema') FROM (DESCRIBE m3_long);
SELECT demand(count(*)=0,'all recorded material text families are actually used') FROM m3_families_check f
 ANTI JOIN (SELECT text_family_id FROM m3_attrs UNION SELECT template_id FROM m3_mapping_cases) used USING(text_family_id);
SELECT demand(count(*)=0,'material exclusion source hashes match actual source files') FROM
 (SELECT DISTINCT source_file,source_sha256 FROM read_csv('test/data/text/match_dev_v3/exclusions.csv') WHERE entity_domain IN ('material','material_text_family')) e
 JOIN read_blob(['test/data/text/match_dev_v3/material_attributes.csv','test/data/text/match_dev_v3/material_text_families.csv']) f ON f.filename=e.source_file
 WHERE e.source_sha256<>sha256(f.content);
