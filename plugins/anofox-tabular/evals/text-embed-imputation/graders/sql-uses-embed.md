---
# answer.sql computes local embeddings with text_embed
type: regex
target: { source: file, path: answer.sql }
pattern: '(?:anofox_tab_)?text_embed\s*\('
flags: i
---