---
# answer.sql inspects local model readiness without triggering downloads
type: regex
target: { source: file, path: answer.sql }
pattern: '(?:anofox_tab_)?text_model_status\s*\('
flags: i
---