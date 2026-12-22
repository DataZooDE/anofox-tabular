---
# answer.sql opts in with the composable list setting, not with the single-slot current_dialect
type: regex
target: { source: file, path: answer.sql }
pattern: 'active_grammar_extensions\s*=\s*\[[^\]]*[''"]tabular[''"][^\]]*\]'
flags: i
---
