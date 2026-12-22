---
# the customer_id rule has a bound and ends with WARN, so it reports 'warn' instead of 'fail'
type: regex
target: { source: file, path: answer.sql }
pattern: '\bcustomer_id\b[^,;\n]*(?:<=?|>=?)\s*\d*\.?\d+\s*(?:\([^)\n]*\)\s*)?warn\b'
flags: i
---
