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

`e5-base.json` adds eight synthetic EN/DE query/passage cases (400218 bytes),
including empty input, Unicode and 512-token truncation. It uses the pinned base
revision and Sentence Transformers 5.1.2 fp32 eager as its oracle. Its pooled and
normalized vectors have 768 dimensions. The two files total 843060 bytes (<1 MB).
Regenerate with `phase2_reference.py --model base --source <verified-base-source>
--output <golden.json>` without a validation argument. No evaluation rows are read.
