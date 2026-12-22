---
# answer.sql writes the gate as a TABULAR CHECK suite; scripts/run_plugin_evals.py also executes it against evals/fixtures/fixture.sql
type: regex
target: { source: file, path: answer.sql }
pattern: '\btabular\s+check\s+on\s+[\w."]*orders\b'
flags: i
---
