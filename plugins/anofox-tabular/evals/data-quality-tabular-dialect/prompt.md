---
description: 'Quality gate in the TABULAR SQL dialect with named, bounded rules'
tags: [per-skill, data-quality, dialect]
max_turns: 8
allowed_tools: [Skill, Read, Glob, Grep, Write]
---

I use DuckDB 2.0.1 with the anofox_tabular extension (already loaded). Tables:

- orders(order_id INTEGER, customer_id INTEGER, amount DECIMAL(10,2), status VARCHAR, created_at TIMESTAMP, order_date DATE), one row per order
- orders_old and orders_new: two versions of orders with the same columns
- orders_expected: an empty table with the agreed column layout of orders
- customers(id INTEGER, name VARCHAR, email VARCHAR, phone VARCHAR, country VARCHAR -- ISO 3166 alpha-2 code, vat_id VARCHAR, notes VARCHAR)

Write the SQL as one script to the file answer.sql in the current directory, so that I can run it as-is with the DuckDB CLI, then reply with one short sentence. The tables are not available to you here, so do not try to run anything.

Task: write a quality gate for orders as one check suite in the extension's TABULAR SQL dialect, not with the check functions. Activate the dialect so that it can be combined with other grammar extensions. Rules: the table has strictly more than 0 rows, order_id is never null and unique, every status is one of open/shipped/cancelled, and no amount is negative; a single bad row must fail its rule. One more rule only monitors: when more than 5% of the rows have no customer_id, it warns and does not fail. Give every rule its own readable name inside the suite, so that I recognise it in the result, and show name, value and status of each rule.
