---
# answer.sql disables decide explicitly because anofox_decide is not installed
type: regex
target: { source: file, path: answer.sql }
pattern: 'use_decide\s*:=\s*false'
flags: i
---