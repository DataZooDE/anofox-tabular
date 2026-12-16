# GTE multilingual base for Anofox

Source: Alibaba-NLP/gte-multilingual-base at
9bbca17d9273fd0d03d5725c7a4b0f6b45142062, Apache-2.0.
Implementation: Alibaba-NLP/new-impl at
40ced75c3017eb27626c9d4ea981bde21a2662f4, Apache-2.0.

768-dimensional normalized embeddings; CLS pooling, no query/passage prefixes.
The SQL `kind` parameter remains validated and has no effect for this model.
The upstream tokenizer is unchanged. The supported runtime window is 512 tokens
including special tokens, with right padding. The upstream model supports longer
sequences; this artifact deliberately restricts the runtime window to 512.

FP32 padded eager attention, packed QKV, NTK-scaled RoPE and GELU-gated feed-forward.
Rotation tables preserve upstream scaled frequencies even for short input.
q8 vocabulary weights are an evaluation candidate only and are not registered.
Numerical parity and validation quality are separate checks. No held-out quality
claim or throughput claim is made by this card. Floors require owner approval.

Input text stays local. Download artifacts only from a verified mirror; no public
mirror has been published for this export. See LICENSE, NOTICE and the unchanged
upstream model card for license and source attribution.
