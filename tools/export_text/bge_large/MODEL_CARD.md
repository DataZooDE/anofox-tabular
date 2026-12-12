# BGE-large optional name and same-language comparison model

BAAI/bge-reranker-large at 55611d7bca2a7133960a6d3b71e083071bbfc312 (MIT).
Only/default Anofox match selection; weights are downloaded separately and optionally.
XLM-R, 24 layers, width 1024, 250002 vocabulary rows; fp32 only (q8 rejected by parity).

BGE-large is a separate, optional ~2.24 GB fp32 model download for vendor and
company names and same-language text. Catalogue mapping does not use it.
It is not suitable for first-hit selection across languages: heldout2 top-1 was
52% EN→DE and 55% DE→EN. The heldout2 verdict remains **FAIL**; its floors are unchanged.

Unigram template `<s> A </s></s> B </s>` with all-zero segment IDs. SQL retains
the first 254 content tokens per side within 512 tokens, with no transfer of unused
budget. The combined UTF-8 input limit is 64 KiB; invalid UTF-8 raises an error.
There is no SQL truncate switch; pure C++ can reject truncation instead.

The DOUBLE score is sigmoid(raw logit), not a calibrated identity probability.
Argument order matters. For identity checks use
`greatest(text_match_score(a,b), text_match_score(b,a))`.
NULL propagates; empty strings are encoded. Material candidate experiments are
quality diagnostics only. See `bench/text/heldout2.md` for the immutable FAIL and
`bench/text/gates.json` for the separately proposed v2 gate. No throughput claims.
