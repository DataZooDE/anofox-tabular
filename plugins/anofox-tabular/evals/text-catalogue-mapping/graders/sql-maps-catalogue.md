---
# answer.sql uses text_map_to_catalogue for bilingual catalogue normalization
type: regex
target: { source: file, path: answer.sql }
pattern: '(?:anofox_tab_)?text_map_to_catalogue\s*\('
flags: i
---