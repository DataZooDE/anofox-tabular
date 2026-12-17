# Material v3 selection — amendment 1

The committed 128-candidate grid was evaluated without new grid points. Positive-pair/same-family components and cross-split exclusions follow amendment 1 (7dbb28a). Fold assignments and exclusions are in material-v3-amended-fold-audit.json.

## Selected rule

```json
{
  "normalization": "both",
  "cosine": "normalized",
  "alphabetic": true,
  "treatment": "conflict:.10"
}
```

Both seal aliases and dimension notation are normalized before the classical measures and before Granite. Original-input cosine is a separately evaluated candidate, not reused for normalized input. Fixed weights remain .60 cosine / .10 whole JW / .30 symmetric ME. A single .10 penalty applies when both code sets are nonempty and disjoint. Equal codes or a missing code set do not penalize. No code veto was selected.

## Nested estimate

| Language | Mean AUC | Lower split bound | Upper split bound |
|---|---:|---:|---:|
| EN | 0.9932564137067004 | 0.9921591013548381 | 0.9943537260585626 |
| DE | 0.9941622968462708 | 0.9925951040896983 | 0.9957294896028432 |

Nested 5x3 outer / 5x3 inner grouped folds, seed 16214 and declared inner seeds; selection maximizes weakest EN/DE AUC, then macro AUC, then declared order. Per-candidate inner-fold AUCs and selected outer-fold indices are in material-v3-selection.json. Final full-pool inner selection fixes candidate 121; its inner AUCs are selection statistics, not nested performance.

All labelled strict slices have zero nonzero scores for the final candidate; selected outer candidates also preserve zero scores on strict test rows. Cross-language report-only: 192 positives and no negatives, so AUC is undefined; mean selected score 0.9279213288176354.

HF fp32 vectors were computed for 21865 distinct original/transformed strings. Classical features use the stock 2.0.1 host JW and independent symmetric ME aggregation. Same pinned model/pooling, no new weights.

Implementation and both-host SQL parity are still outstanding. These research results do not claim production completion or final validation.
