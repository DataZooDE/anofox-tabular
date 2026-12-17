#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
uv run --script tools/text_fixtures/heldout8/generate.py
uv run --script tools/text_fixtures/heldout8/check.py
