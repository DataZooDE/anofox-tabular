---
description: 'Impute missing material group via local embeddings'
tags: [per-skill, text, embeddings, requires-text-model]
max_turns: 8
allowed_tools: [Skill, Read, Glob, Grep, Write]
---

I use DuckDB with the anofox_tabular extension (already loaded, local embedding model already cached). Tables:

- materials_catalogue(material_no VARCHAR, description VARCHAR, material_group VARCHAR)
- materials_unlabelled(item_id INTEGER, description VARCHAR)

Write the SQL as one script to the file answer.sql in the current directory, so that I can run it as-is with the DuckDB CLI, then reply with one short sentence. The tables are not available to you here, so do not try to run anything.

Task: for each row in materials_unlabelled, impute the most likely material_group by computing local text embeddings and finding the nearest labelled material in materials_catalogue by cosine similarity.