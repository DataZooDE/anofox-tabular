# BGE reranker large

BAAI/bge-reranker-large at 55611d7bca2a7133960a6d3b71e083071bbfc312 (MIT).
Only/default Anofox match model. XLM-R, 24 layers, width 1024, 250002 vocabulary
rows. Unigram template <s> A </s></s> B </s>, all-zero segment IDs. Window 512,
254 content tokens per side. Raw logits are converted to double sigmoid relevance
scores, not calibrated identity probabilities. Order matters. NULL propagates;
empty strings are encoded. Keep record first and candidate second for mapping.

fp32 is the baseline; q8 is an experimental candidate until numerical, ranking
and task gates pass. No held-out evaluation or model upload is authorized here.
Mapping uses E5-small top-50 candidates; top_k is configurable and rerank can be
turned off. See the repository's bench/text results for validation and CPU cost.
