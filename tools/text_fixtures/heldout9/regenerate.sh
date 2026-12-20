#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
cd "$ROOT"

export UV_PROJECT_ENVIRONMENT="${UV_PROJECT_ENVIRONMENT:-/tmp/heldout9-venv}"

uv run --project tools/text_fixtures/heldout9 --frozen python tools/text_fixtures/heldout9/generate.py

sha256sum \
  test/data/text/dedupe_heldout9/customers.csv \
  test/data/text/dedupe_heldout9/vendors.csv \
  test/data/text/dedupe_heldout9/materials.csv \
  test/data/text/dedupe_heldout9/truth.csv \
  test/data/text/dedupe_heldout9/metadata.csv \
  test/data/text/dedupe_heldout9/blocks.csv \
  test/data/text/dedupe_heldout9/exclusions.csv \
  test/data/text/dedupe_heldout9/manifest.json \
  test/data/text/dedupe_heldout9/data-card.md \
  > test/data/text/dedupe_heldout9/SHA256SUMS

uv run --project tools/text_fixtures/heldout9 --frozen python tools/text_fixtures/heldout9/audit.py --check-sums
uv run --project tools/text_fixtures/heldout9 --frozen python tools/text_fixtures/heldout9/audit.py --damage-tests
