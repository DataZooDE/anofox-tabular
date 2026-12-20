---
# answer.sql compares vectors with cosine similarity
type: regex
target: { source: file, path: answer.sql }
pattern: 'array_cosine_similarity\s*\('
flags: i
---