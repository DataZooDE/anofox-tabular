#!/usr/bin/env bash
# Rebuild the spent-data dedupe development clusters, freeze checksums, then verify.
# Two complete regenerations must produce byte-identical files (verified by CI/locally
# with: bash regenerate.sh && cp -r out /tmp/a && bash regenerate.sh && diff -r out /tmp/a).
set -euo pipefail
cd "$(dirname "$0")/../../.."
uv run --script tools/text_fixtures/dedupe_dev/generate.py >/dev/null
( cd . && find test/data/text/dedupe_dev -maxdepth 1 -type f ! -name SHA256SUMS ! -name provenance.json | LC_ALL=C sort | xargs sha256sum ) > test/data/text/dedupe_dev/SHA256SUMS
# provenance pins the generator, the spent inputs and the output hashes
uv run --script tools/text_fixtures/dedupe_dev/provenance.py >/dev/null
uv run --script tools/text_fixtures/dedupe_dev/check.py "$@"
