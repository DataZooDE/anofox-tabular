---
# the status rule has the bound >= 1.0 (or = 1.0): suite mode rejects a row rule without a bound
type: regex
target: { source: file, path: answer.sql }
pattern: '(?:\bvalues\s*\(\s*"?status"?\s*\)\s*in\s*\([^)]*\)|\bexpect\s*\(\s*"?status"?\s+in\s*\([^)]*\)\s*\))\s*(?:>=|=)\s*1(?:\.0+)?(?![\d.])'
flags: i
---
