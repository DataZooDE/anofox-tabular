# IBM Granite Embedding 278M multilingual

Default local text embedder; 768-dimensional FLOAT vectors. Source:
`ibm-granite/granite-embedding-278m-multilingual` at
`a9cb5338491faf32b73dd17b714a31821c021bbf`, Apache-2.0.

Stock XLM-R, Unigram tokenizer, CLS pooling followed by L2 normalization.
No prompts or query/passage prefixes: kind is validated but has no effect.
The unused pooler is omitted. Maximum 512 tokens including special tokens;
inputs first obey the shared 64 KiB UTF-8 byte limit. Truncate=false rejects overflow.

Only fp32 is registered. Vocabulary-only q8 is an unregistered experiment.
Validation does not establish release acceptance; no Granite floors are set.
See source.json for immutable download hashes and UPSTREAM_CARD.md for the model card.
