#!/usr/bin/env bash
# Offline records/pairs in DuckDB SQL; unchanged frozen Python rule labels aliases.
set -euo pipefail
cd "$(dirname "$0")/../.."
duckdb -no-agent < tools/text_fixtures/generate_match_dev_v3.sql
uv run --python 3.14.0 --no-project python -B tools/text_fixtures/classify_aliases_dev_v3.py
duckdb -no-agent < tools/text_fixtures/registry_dev_v3.sql
