---
description: 'Score candidate supplier record pairs with typed matching'
tags: [per-skill, text, matching]
max_turns: 8
allowed_tools: [Skill, Read, Glob, Grep, Write]
---

I use DuckDB with the anofox_tabular extension (already loaded, local embedding model already cached). Tables:

- supplier_pairs(pair_id INTEGER, company_a VARCHAR, street_a VARCHAR, email_a VARCHAR, company_b VARCHAR, street_b VARCHAR, email_b VARCHAR)

Write the SQL as one script to the file answer.sql in the current directory, so that I can run it as-is with the DuckDB CLI, then reply with one short sentence. The tables are not available to you here, so do not try to run anything.

Task: compare each candidate supplier pair across company name, street address, and email using typed field-aware matching so strict email mismatches and fuzzy company/address similarities are combined into one record-level match score and status.