---
# rules are named inline (label: rule), here checked on the volume rule
type: regex
target: { source: file, path: answer.sql }
pattern: '(?:"[^"\n]+"|\b[a-z_]\w*)\s*:\s*volume\b'
flags: i
---
