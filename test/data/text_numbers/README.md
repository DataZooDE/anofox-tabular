# Numeric normalization development parity

`development.golden` contains every feed record from r4b `dev-select.json` and
`dev-confirm.json` (5,400 records, including repeated catalogue descriptions).
Each line has three `std::quoted` UTF-8 fields: source/record ID, original text,
and sorted Python `numeric.tokens(text)` joined with `|`. `development.json`
records the source and reference implementation SHA-256 digests.

Regenerate from the sibling development spike only:

```sh
uv run --no-project python tools/generate_text_numbers_golden.py \
  --spike ../anofox-tabular-text-spike
```

The generator opens two explicitly named development feeds and `numeric.py`;
it does not discover files or open held-out data. The C++ parity test consumes
only the checked-in golden and needs neither Python nor the spike checkout.
The rules are fixed from selection; confirmation data verifies implementation
parity, not retuning. This test makes no mapping accuracy claim.
