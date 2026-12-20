---
description: 'Semantic type profiling with validators'
tags: [per-skill, profiling, semantic-types]
max_turns: 8
allowed_tools: [Skill, Read, Glob, Grep, Write]
---

I use DuckDB with the anofox_tabular extension (already loaded; assume anofox_decide is NOT installed in this environment). Tables:

- customers(id INTEGER, name VARCHAR, email VARCHAR, phone VARCHAR, country VARCHAR -- ISO 3166 alpha-2 code, vat_id VARCHAR, notes VARCHAR)

Write the SQL as one script to the file answer.sql in the current directory, so that I can run it as-is with the DuckDB CLI, then reply with one short sentence. The tables are not available to you here, so do not try to run anything.

Task: profile every column of customers to detect its semantic type (email, phone, vat_id, iban, etc.) and evidence shares using only tabular's built-in local validators without loading anofox_decide.