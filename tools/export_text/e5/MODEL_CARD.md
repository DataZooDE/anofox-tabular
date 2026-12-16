# multilingual-e5-small for Anofox text embeddings

Source: intfloat/multilingual-e5-small, revision
`614241f622f53c4eeff9890bdc4f31cfecc418b3`, MIT per its pinned card.
The original card is retained as UPSTREAM_CARD.md in each artifact.

BERT encoder, 12 layers, 384 hidden dimensions, 250037 vocabulary rows.
Inputs are Unigram-tokenized after prepending `query: ` or `passage: `.
The 512-token limit includes the prefix and special tokens. Right padding uses
ID 1 (the tokenizer's ID), despite the BERT config's pad_token_id=0.
All token type IDs are zero. Attention-mask mean pooling includes prefix and
special tokens; host L2 normalization returns 384 float32 values.
NULL is propagated without inference; empty text produces its prefixed model vector.

fp32 is the default. The optional q8_0 artifact packs only the word table;
every other tensor remains bit-identical fp32. q6_K is unavailable for 384-wide
rows because the shared packer and GetRows adapter require 256-value blocks.
Candidate selection requires the separately frozen validation/held-out gates.
No SQL registration, settings, model registry or hosted publication is part of phase 1.

Use the same kind for symmetric duplicate tasks. Use query for messy materials
and passage for the catalogue. Cosine measures textual similarity, not a
calibrated probability of legal entity identity. Fixture results are domain
probes and do not establish production accuracy or training-data independence.
