.bail on
.mode markdown
.print Split counts (rows; entity-level hashing is 50/50, not exact row quotas)
WITH records AS (
    SELECT 'vendors' fixture,split,CASE country WHEN 'AT' THEN 'DE' WHEN 'CH' THEN 'DE' WHEN 'US' THEN 'EN' WHEN 'GB' THEN 'EN' WHEN 'CZ' THEN 'CS' ELSE country END language FROM read_csv('test/data/text/vendors.csv')
    UNION ALL SELECT 'materials_messy',split,language FROM read_csv('test/data/text/materials_messy.csv')
    UNION ALL SELECT 'materials_messy_heldout2',split,language FROM read_csv('test/data/text/materials_messy_heldout2.csv')
    UNION ALL SELECT 'materials_messy_heldout3',split,language FROM read_csv('test/data/text/materials_messy_heldout3.csv')
    UNION ALL SELECT 'vendors_heldout2',split,CASE country WHEN 'AT' THEN 'DE' WHEN 'CH' THEN 'DE' WHEN 'US' THEN 'EN' WHEN 'GB' THEN 'EN' WHEN 'CZ' THEN 'CS' ELSE country END FROM read_csv('test/data/text/vendors_heldout2.csv')
    UNION ALL SELECT 'vendors_heldout3',split,CASE country WHEN 'AT' THEN 'DE' WHEN 'CH' THEN 'DE' WHEN 'US' THEN 'EN' WHEN 'GB' THEN 'EN' WHEN 'CZ' THEN 'CS' ELSE country END FROM read_csv('test/data/text/vendors_heldout3.csv')
    UNION ALL SELECT 'gleif_de_sample_heldout2',split,'und' FROM read_csv('test/data/text/gleif_de_sample_heldout2.csv')
    UNION ALL SELECT 'gleif_de_sample_heldout3',split,'und' FROM read_csv('test/data/text/gleif_de_sample_heldout3.csv')
    UNION ALL SELECT 'gleif_de_pairs_heldout2',split,'und' FROM read_csv('test/data/text/gleif_de_pairs_heldout2.csv')
    UNION ALL SELECT 'gleif_de_pairs_heldout3',split,'und' FROM read_csv('test/data/text/gleif_de_pairs_heldout3.csv')
    UNION ALL SELECT 'order_notes',split,language FROM read_json('test/data/text/order_notes.jsonl')
    UNION ALL SELECT 'order_notes_heldout2',split,language FROM read_json('test/data/text/order_notes_heldout2.jsonl')
    UNION ALL SELECT 'customers_mixed',split,language FROM read_csv('test/data/text/customers_mixed.csv')
    UNION ALL SELECT 'customers_heldout',split,language FROM read_csv('test/data/text/customers_heldout.csv')
    UNION ALL SELECT 'customers_heldout_b',split,language FROM read_csv('test/data/text/customers_heldout_b.csv')
    UNION ALL SELECT 'customers_heldout_c',split,language FROM read_csv('test/data/text/customers_heldout_c.csv')
    UNION ALL SELECT 'gleif_de_sample',split,'und' FROM read_csv('test/data/text/gleif_de_sample.csv')
    UNION ALL SELECT 'gleif_de_pairs',split,'und' FROM read_csv('test/data/text/gleif_de_pairs.csv')
    UNION ALL SELECT 'febrl1',split,'EN' FROM read_csv('test/data/text/febrl1.csv')
)
SELECT fixture,split,sum(n) rows,string_agg(language||'='||n,', ' ORDER BY language) language_counts
FROM (SELECT fixture,split,language,count(*) n FROM records GROUP BY ALL) grouped
GROUP BY fixture,split ORDER BY fixture,split;
.print Long-note boundary coverage
SELECT is_long,count(*) notes,min(token_count) min_tokens,max(token_count) max_tokens,
    sum(crossing_span_count) crossing_spans,count(*) FILTER(WHERE crossing_span_count>0) notes_with_crossings
FROM read_json('test/data/text/order_notes_windows.jsonl') GROUP BY is_long ORDER BY is_long;
.print Cross-language mapping directions
SELECT split,language,count(*) cross_language_rows FROM read_csv('test/data/text/materials_messy.csv')
WHERE cross_language GROUP BY ALL ORDER BY ALL;
.print Heldout2 cross-language mapping directions
SELECT split,language,count(*) cross_language_rows FROM read_csv('test/data/text/materials_messy_heldout2.csv')
WHERE cross_language GROUP BY ALL ORDER BY ALL;
.print Heldout2 GLEIF source-name strata and descriptive token overlap (not model scores)
SELECT pair_kind,count(*) pairs,min(token_overlap) min_jaccard,median(token_overlap) median_jaccard,max(token_overlap) max_jaccard
FROM read_csv('test/data/text/gleif_de_pairs_heldout2.csv') GROUP BY pair_kind ORDER BY pair_kind;

.print Heldout3 cross-language mapping directions
SELECT split,language,count(*) cross_language_rows FROM read_csv('test/data/text/materials_messy_heldout3.csv')
WHERE cross_language GROUP BY ALL ORDER BY ALL;
.print Heldout3 GLEIF source-name strata and descriptive token overlap (not model scores)
SELECT pair_kind,count(*) pairs,min(token_overlap) min_jaccard,median(token_overlap) median_jaccard,max(token_overlap) max_jaccard
FROM read_csv('test/data/text/gleif_de_pairs_heldout3.csv') GROUP BY pair_kind ORDER BY pair_kind;

.print Fixture byte sizes (all payloads including role/truth sidecars)
SELECT regexp_extract(filename,'[^/]+$') file,size FROM read_blob(['test/data/text/*.csv','test/data/text/*.jsonl']) ORDER BY file;
.print Diagnostic shortcut baselines (not model scores)
.read tools/text_fixtures/baselines.sql
SELECT * FROM baseline_report ORDER BY baseline,split,cohort;
.print Held-out gold surface novelty (exact bytes, label-specific)
SELECT label,count(*) total,count(*) FILTER(WHERE l.label IS NULL) unseen FROM span_gold g LEFT JOIN span_lexicon l USING(label,surface) WHERE g.split='heldout' GROUP BY g.label ORDER BY g.label;
.print SQL assertion call count (derived from source)
SELECT sum(len(string_split(content,'SELECT assert_ok('))-1) assertion_calls FROM read_text(['tools/text_fixtures/check.sql','tools/text_fixtures/check_revised.sql','tools/text_fixtures/check_shortcuts.sql','tools/text_fixtures/check_heldout2.sql','tools/text_fixtures/check_match_heldout2.sql','tools/text_fixtures/check_match_heldout3.sql']);

.print Heldout2 reference windows (tokenizer only, no model inference)
SELECT is_long,count(*) notes,min(token_count) min_tokens,max(token_count) max_tokens,sum(crossing_span_count) crossing_spans,count(*) FILTER(WHERE crossing_span_count>0) notes_with_crossings FROM read_json('test/data/text/order_notes_heldout2_windows.jsonl') GROUP BY is_long ORDER BY is_long;
.print Unit annotation audit (earlier inconsistencies intentionally frozen)
.read tools/text_fixtures/vocabulary.sql
.read tools/text_fixtures/macros.sql
.read tools/text_fixtures/unit_convention_audit.sql
SELECT * FROM unit_audit ORDER BY split;
