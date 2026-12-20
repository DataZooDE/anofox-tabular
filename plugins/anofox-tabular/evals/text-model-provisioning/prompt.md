---
description: 'Check local text models and offline settings'
tags: [per-skill, text, provisioning]
max_turns: 8
allowed_tools: [Skill, Read, Glob, Grep, Write]
---

I use DuckDB with the anofox_tabular extension (already loaded).

Write the SQL as one script to the file answer.sql in the current directory, so that I can run it as-is with the DuckDB CLI, then reply with one short sentence. Do not try to run anything.

Task: disable automatic downloads of local text and NER models for this session, then list all registered local text and NER models with their task, readiness status, size, and whether each is currently selected.