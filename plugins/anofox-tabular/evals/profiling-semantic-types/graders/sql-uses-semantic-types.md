---
# answer.sql calls profile_semantic_types with use_decide := false so it runs offline
type: regex
target: { source: file, path: answer.sql }
pattern: '(?:anofox_tab_)?profile_semantic_types\s*\('
flags: i
---