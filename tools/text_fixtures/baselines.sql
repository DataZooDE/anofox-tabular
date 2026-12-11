-- Diagnostic baselines, not model acceptance targets. Never feed labels/metadata as inputs.
CREATE OR REPLACE TEMP VIEW baseline_vendors AS SELECT v.*,t.entity_id,regexp_replace(phone,'[^0-9]','','g') phone_digits FROM read_csv('test/data/text/vendors.csv',all_varchar=true) v JOIN read_csv('test/data/text/vendors_truth.csv',all_varchar=true) t USING(record_id);
CREATE OR REPLACE TEMP TABLE vendor_pair_scores AS
SELECT a.split,a.entity_id=b.entity_id gold,
 coalesce(a.phone_digits=b.phone_digits,false) phone,
 jaro_winkler_similarity(lower(a.name),lower(b.name))>=.90 AND a.city=b.city text_only,
 coalesce(a.phone_digits=b.phone_digits OR a.vat=b.vat OR a.iban=b.iban OR a.email=b.email,false) identifiers
FROM baseline_vendors a JOIN baseline_vendors b ON a.split=b.split AND a.record_id<b.record_id;
CREATE OR REPLACE MACRO f1(tp,fp,fn) AS coalesce(2.0*tp/nullif(2*tp+fp+fn,0),0);
CREATE OR REPLACE TEMP TABLE baseline_scores AS
WITH predictions AS (SELECT split,gold,unnest(['vendor_phone','vendor_text_only','vendor_identifiers','vendor_text_and_identifiers']) baseline,unnest([phone,text_only,identifiers,text_only OR identifiers]) predicted FROM vendor_pair_scores)
SELECT baseline,split,'all' cohort,count(*) FILTER(WHERE gold AND predicted) tp,count(*) FILTER(WHERE NOT gold AND predicted) fp,count(*) FILTER(WHERE gold AND NOT predicted) fn FROM predictions GROUP BY baseline,split;
INSERT INTO baseline_scores
SELECT 'material_review_marker',split,'no_match',count(*) FILTER(WHERE material_no IS NULL AND predicted),count(*) FILTER(WHERE material_no IS NOT NULL AND predicted),count(*) FILTER(WHERE material_no IS NULL AND NOT predicted)
FROM (SELECT *,regexp_matches(description,'DN250|110 kW|22220-E|245x260x12 mm') predicted FROM read_csv('test/data/text/materials_messy.csv',all_varchar=true)) GROUP BY split;
CREATE OR REPLACE TEMP TABLE regex_scores AS
WITH words AS (SELECT DISTINCT record_id,split,material_no IS NULL gold,unnest(regexp_extract_all(lower(description),'[\p{L}\p{N}]+')) token FROM read_csv('test/data/text/materials_messy.csv',all_varchar=true)),
counts AS (SELECT split,token,count(*) FILTER(WHERE gold) tp,count(*) FILTER(WHERE NOT gold) fp FROM words GROUP BY split,token)
SELECT *,30-tp fn,f1(tp,fp,30-tp) score FROM counts;
INSERT INTO baseline_scores SELECT 'material_best_unigram_regex',split,token,tp,fp,fn FROM regex_scores QUALIFY row_number() OVER(PARTITION BY split ORDER BY score DESC,token)=1;
CREATE OR REPLACE TEMP TABLE span_gold AS
SELECT record_id,split,s.label,s.start,s."end",s.text surface FROM read_json('test/data/text/order_notes.jsonl'),unnest(spans) u(s);
CREATE OR REPLACE TEMP TABLE span_lexicon AS SELECT DISTINCT label,surface FROM span_gold WHERE split='validation';
-- Search every occurrence of each validation surface in the original held-out text.
CREATE OR REPLACE TEMP TABLE gazetteer_predictions AS
WITH pieces AS (
 SELECT record_id,label,surface,part,ord,len(string_split(text,surface)) n,
 coalesce(sum(strlen(part)) OVER(PARTITION BY record_id,label,surface ORDER BY ord ROWS BETWEEN UNBOUNDED PRECEDING AND 1 PRECEDING),0)+(ord-1)*strlen(surface)+strlen(part) start
 FROM read_json('test/data/text/order_notes.jsonl') n JOIN span_lexicon l ON contains(n.text,l.surface),
 unnest(string_split(text,surface)) WITH ORDINALITY u(part,ord) WHERE n.split='heldout'
)
SELECT record_id,label,start::BIGINT start,(start+strlen(surface))::BIGINT "end" FROM pieces WHERE ord<n;
INSERT INTO baseline_scores
SELECT 'span_validation_gazetteer','heldout','all',
 (SELECT count(*) FROM gazetteer_predictions p JOIN span_gold g USING(record_id,label,start,"end")),
 (SELECT count(*) FROM gazetteer_predictions p ANTI JOIN span_gold g USING(record_id,label,start,"end")),
 (SELECT count(*) FROM span_gold g ANTI JOIN gazetteer_predictions p USING(record_id,label,start,"end") WHERE g.split='heldout');
INSERT INTO baseline_scores
SELECT 'span_validation_gazetteer','heldout','unseen_surface',0,0,count(*) FROM span_gold g ANTI JOIN span_lexicon l USING(label,surface) WHERE g.split='heldout';
INSERT INTO baseline_scores
SELECT 'gleif_name_similarity',split,cohort,count(*) FILTER(WHERE gold AND predicted),count(*) FILTER(WHERE NOT gold AND predicted),count(*) FILTER(WHERE gold AND NOT predicted) FROM (
 SELECT split,is_match gold,jaro_winkler_similarity(lower(legal_name),lower(variant_name))>=.85 predicted,cohort
 FROM read_csv('test/data/text/gleif_de_pairs.csv'),(VALUES ('renames'),('other_aliases')) c(cohort)
 WHERE NOT is_match OR is_rename=(cohort='renames')) GROUP BY split,cohort;
CREATE OR REPLACE TEMP VIEW baseline_report AS SELECT *,coalesce(tp::DOUBLE/nullif(tp+fp,0),0) "precision",coalesce(tp::DOUBLE/nullif(tp+fn,0),0) recall,f1(tp,fp,fn) f1 FROM baseline_scores;
