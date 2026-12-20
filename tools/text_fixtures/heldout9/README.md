# heldout9 Blind Fixture Generator

Generates and validates `test/data/text/dedupe_heldout9/` per Section 10 of
`docs/dev/text-dedupe-design.md`, pinned to freeze commit
`61d4ed1fbb9a142b43bae491de8b78b9a5127379`.

## Environment Lock

- `pyproject.toml`: declares Python `>=3.11` and `phonenumbers==9.0.43`
- `uv.lock`: locked package resolution

## Regeneration

```sh
bash tools/text_fixtures/heldout9/regenerate.sh
```

Or step-by-step using `uv`:

```sh
uv run --project tools/text_fixtures/heldout9 --frozen python tools/text_fixtures/heldout9/generate.py
(cd test/data/text/dedupe_heldout9 && cd ../../../.. && sha256sum test/data/text/dedupe_heldout9/*.csv test/data/text/dedupe_heldout9/manifest.json test/data/text/dedupe_heldout9/data-card.md > test/data/text/dedupe_heldout9/SHA256SUMS)
uv run --project tools/text_fixtures/heldout9 --frozen python tools/text_fixtures/heldout9/audit.py --check-sums
uv run --project tools/text_fixtures/heldout9 --frozen python tools/text_fixtures/heldout9/audit.py --damage-tests
```
