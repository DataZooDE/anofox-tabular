# XLM-R cross-encoder goldens

`xlm_roberta_pairs.json` contains 44 validation-only pair inputs: vendor and GLEIF
positives/negatives, EN/DE material candidates, empty sides, long inputs and swaps.
`bge_large.json` adds independently generated HF fp32 logits, sigmoid scores, token
IDs, masks and segment IDs for the pinned BGE-large revision. Pair encoding uses
`<s> A </s></s> B </s>`, zero segment IDs, a 254-token per-side budget; explicit
longest-first cases test the tokenizer alternative. Scores are not symmetric.
`contract-tokenizer.json` is a tiny always-on synthetic Unigram tokenizer.
No held-out records are included or read by the phase-2 harness.
