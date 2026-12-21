---
# answer.sql uses text_dedupe_clusters for single-table typed record deduplication
type: regex
target: { source: file, path: answer.sql }
pattern: '(?:anofox_tab_)?text_dedupe_clusters\s*\('
flags: i
---
