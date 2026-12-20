---
description: 'Score candidate supplier record pairs with typed matching'
tags: [per-skill, text, matching]
max_turns: 8
allowed_tools: [Skill, Read, Glob, Grep, Write]
---

I use DuckDB with the anofox_tabular extension (already loaded; assume no local embedding model or libpostal data is available). Tables:

- supplier_pairs(pair_id INTEGER, supplier_code_a VARCHAR, vat_a VARCHAR, phone_a VARCHAR, email_a VARCHAR, supplier_code_b VARCHAR, vat_b VARCHAR, phone_b VARCHAR, email_b VARCHAR)

Write the SQL as one script to the file answer.sql in the current directory, so that I can run it as-is with the DuckDB CLI, then reply with one short sentence. The tables are not available to you here, so do not try to run anything.

Task: compare each candidate supplier pair across supplier code, VAT ID, phone number (region DE), and email using typed field-aware record matching with explicit strict kinds (identifier, vat, phone, email) so mismatches are detected cleanly offline without loading any embedding model.