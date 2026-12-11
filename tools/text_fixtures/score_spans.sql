-- Model-independent exact UTF-8 span scoring. Input table must contain only
-- record_id, label, start (zero-based), end (exclusive). No model is assumed.
-- Example: CREATE TABLE predictions AS SELECT * FROM read_csv('predictions.csv');
--          SELECT * FROM score_span_predictions('predictions');
CREATE OR REPLACE MACRO score_span_predictions(prediction_table) AS TABLE
WITH notes AS (SELECT * FROM read_json('test/data/text/order_notes.jsonl')),
gold AS (SELECT record_id,split,s.label,s.start,s."end",s.text surface FROM notes,unnest(spans) u(s)),
lexicon AS (SELECT DISTINCT label,surface FROM gold WHERE split='validation'),
heldout_gold AS (SELECT g.*,CASE WHEN l.label IS NULL THEN 'unseen_surface' ELSE 'seen_surface' END cohort FROM gold g LEFT JOIN lexicon l USING(label,surface) WHERE split='heldout'),
predictions AS (
 SELECT DISTINCT p.record_id,p.label,p.start,p."end",
 CASE WHEN p.start<0 OR p."end"<=p.start OR p."end">strlen(n.text) THEN error('invalid prediction byte bounds')
 ELSE unhex(substring(hex(encode(n.text)),p.start*2+1,(p."end"-p.start)*2)) END surface_bytes
 FROM query_table(prediction_table) p JOIN notes n USING(record_id) WHERE n.split='heldout'
), classified AS (
 SELECT p.*,CASE WHEN l.label IS NULL THEN 'unseen_surface' ELSE 'seen_surface' END cohort FROM predictions p LEFT JOIN lexicon l ON p.label=l.label AND p.surface_bytes=encode(l.surface)
), matches AS (SELECT p.record_id,p.label,p.start,p."end",p.cohort FROM classified p JOIN heldout_gold g USING(record_id,label,start,"end")),
counts AS (
 SELECT c.cohort,(SELECT count(*) FROM matches m WHERE c.cohort='all' OR m.cohort=c.cohort) tp,
 (SELECT count(*) FROM classified p WHERE c.cohort='all' OR p.cohort=c.cohort) predicted,
 (SELECT count(*) FROM heldout_gold g WHERE c.cohort='all' OR g.cohort=c.cohort) expected
 FROM (VALUES ('all'),('seen_surface'),('unseen_surface')) c(cohort)
)
SELECT cohort,tp,predicted-tp fp,expected-tp fn,coalesce(tp::DOUBLE/nullif(predicted,0),0) "precision",coalesce(tp::DOUBLE/nullif(expected,0),0) recall,
 coalesce(2.0*tp/nullif(predicted+expected,0),0) f1 FROM counts ORDER BY cohort;
