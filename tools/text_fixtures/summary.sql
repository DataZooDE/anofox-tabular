.bail on
.mode markdown
.print Split counts (rows; entity-level hashing is 50/50, not exact row quotas)
WITH records AS (
    SELECT 'vendors' fixture,split,CASE country WHEN 'AT' THEN 'DE' WHEN 'CH' THEN 'DE' WHEN 'US' THEN 'EN' WHEN 'GB' THEN 'EN' WHEN 'CZ' THEN 'CS' ELSE country END language FROM read_csv('test/data/text/vendors.csv')
    UNION ALL SELECT 'materials_messy',split,language FROM read_csv('test/data/text/materials_messy.csv')
    UNION ALL SELECT 'order_notes',split,language FROM read_json('test/data/text/order_notes.jsonl')
    UNION ALL SELECT 'customers_mixed',split,language FROM read_csv('test/data/text/customers_mixed.csv')
    UNION ALL SELECT 'customers_heldout',split,language FROM read_csv('test/data/text/customers_heldout.csv')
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
