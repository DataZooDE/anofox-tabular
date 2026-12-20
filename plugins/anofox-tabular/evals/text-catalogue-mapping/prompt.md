---
description: 'Map messy EN/DE material requests to catalogue keys'
tags: [per-skill, text, catalogue, requires-text-model]
max_turns: 8
allowed_tools: [Skill, Read, Glob, Grep, Write]
---

I use DuckDB with the anofox_tabular extension (already loaded, local embedding model already cached). Tables:

- materials_catalogue(material_no VARCHAR, description VARCHAR, material_group VARCHAR)
- material_requests(request_id INTEGER, description VARCHAR)

Write the SQL as one script to the file answer.sql in the current directory, so that I can run it as-is with the DuckDB CLI, then reply with one short sentence. The tables are not available to you here, so do not try to run anything.

Task: normalize every messy English or German description in material_requests onto its closest canonical material_no in materials_catalogue, keeping the score, scoring method, and runner-up key and score so low-margin matches can be reviewed.