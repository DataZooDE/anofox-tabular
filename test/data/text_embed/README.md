# E5 fp32 reference goldens

`e5.json` contains 18 cases, 442842 bytes, generated from the pinned HF eager
fp32 model. Each record stores the original UTF-8 input, query/passage kind,
512-budget token IDs, attention-mask mean-pooled and host-normalized vectors.
The model revision is in the file; source SHA-256 pins and locked dependencies
are in `tools/export_text/e5/`. Model weights and tokenizer are not committed.

Cases: validation vendor name/material description, EN and DE notes, empty and
whitespace strings, Unicode normalization and compatibility characters, NUL,
CJK/emoji, literal special tokens, and a long note truncated to 512 tokens
(including the prefix and special tokens). Both kinds are generated for every
text. No held-out query or GLEIF pair is used to tune these parity tests.

Regenerate with `uv run --frozen --project tools/export_text/e5 python
tools/export_text/e5/reference.py --source "$E5_STAGE/source" --output
"$E5_STAGE/e5.json"` and compare against this file before replacing it.
