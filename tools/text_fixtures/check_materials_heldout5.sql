-- Frozen original-group contract; the 480-row amendment is checked separately.
CREATE OR REPLACE TEMP VIEW mh5_original AS SELECT * FROM mh5 WHERE record_id[4:]::INTEGER<=1260;
SELECT assert_ok(count(*)=1260 AND count(DISTINCT record_id)=1260 AND count(DISTINCT entity_id)=1260
 AND bool_and(split='heldout5'),'heldout5: 1260 unique request entities',count(*)) FROM mh5_original;
WITH expected(language,cross_language,no_match,n) AS (VALUES
 ('EN','true',false,300),('DE','true',false,300),('EN','false',false,300),('DE','false',false,300),
 ('EN','false',true,30),('DE','false',true,30)),
 actual AS (SELECT language,cross_language,material_no IS NULL no_match,count(*) n FROM mh5_original GROUP BY ALL)
SELECT assert_ok(count(*)=0,'heldout5: exact four 300-query cohorts and 30 no-matches per language',count(*))
FROM actual a FULL JOIN expected e USING(language,cross_language,no_match) WHERE a.n IS DISTINCT FROM e.n;
WITH eligible AS (
 SELECT c.material_no,language,cross_language FROM catalogue c,
 (VALUES ('EN','true'),('DE','true'),('EN','false'),('DE','false')) cohorts(language,cross_language)
 WHERE CASE WHEN language='EN' THEN c.canonical_en IS NULL ELSE c.canonical_de IS NULL END=(cross_language='true')
), counts AS (
 SELECT e.language,e.cross_language,e.material_no,count(m.record_id) n FROM eligible e
 LEFT JOIN mh5_original m USING(language,cross_language,material_no) GROUP BY ALL
), cohorts AS (SELECT language,cross_language,count(*) keys,min(n) lo,max(n) hi,sum(n) requests FROM counts GROUP BY ALL)
SELECT assert_ok(count(*)=4 AND bool_and(requests=300 AND hi-lo<=1 AND lo>=1
 AND keys=CASE WHEN cross_language='true' THEN 100 ELSE 200 END),
 'heldout5: every eligible key covered with balanced multiplicity',list(struct_pack(language,cross_language,keys,lo,hi))) FROM cohorts;
