---
# answer.sql uses text_match_records for multi-column typed pair scoring
type: regex
target: { source: file, path: answer.sql }
pattern: '(?:anofox_tab_)?text_match_records\s*\('
flags: i
---