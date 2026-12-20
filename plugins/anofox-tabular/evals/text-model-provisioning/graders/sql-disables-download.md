---
# answer.sql uses the unified text auto-download setting rather than the deprecated alias
type: regex
target: { source: file, path: answer.sql }
pattern: 'anofox_tab_text_auto_download\s*=\s*false'
flags: i
---