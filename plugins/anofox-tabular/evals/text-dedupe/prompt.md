---
description: 'Deduplicate supplier records within a single table using text_dedupe_clusters'
tags: [per-skill, text, dedupe, requires-text-model]
max_turns: 8
allowed_tools: [Skill, Read, Glob, Grep, Write]
---

I use DuckDB with the anofox_tabular extension (already loaded, local embedding model already cached; assume no libpostal data is available). Tables:

- suppliers(supplier_id INTEGER, supplier_code VARCHAR, name VARCHAR, country VARCHAR, vat_id VARCHAR, email VARCHAR)

Write the SQL as one script to the file answer.sql in the current directory, so that I can run it as-is with the DuckDB CLI, then reply with one short sentence. The tables are not available to you here, so do not try to run anything.

Task: deduplicate the suppliers table in one query using `supplier_id` as the ID column, comparing `supplier_code`, `name`, `vat_id`, and `email` blocked by `country`, using the frozen default threshold, and join back the `cluster_id`, `cluster_size`, and `best_score` onto each supplier row.
