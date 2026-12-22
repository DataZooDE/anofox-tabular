---
# the volume rule has the strict bound > 0, which fails on an empty table
type: regex
target: { source: file, path: answer.sql }
pattern: '\bvolume\s*>\s*0(?:\.0+)?(?![\d.])'
flags: i
---
