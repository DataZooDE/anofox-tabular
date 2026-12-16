# FAIL

## Floors

| Entry / metric | Floor | Result | n | Unique keys | Pass |
|---|---:|---:|---:|---:|---|
| text_embed_granite / materials.original.EN_to_DE.recall_at_1 | 0.286666667 | 0.3566666666666667 | 300 | 100 | PASS |
| text_embed_granite / materials.original.DE_to_EN.recall_at_1 | 0.406666667 | 0.4666666666666667 | 300 | 100 | PASS |
| text_embed_granite / materials.original.same_EN.recall_at_1 | 0.750000000 | 0.84 | 300 | 200 | PASS |
| text_embed_granite / materials.original.same_DE.recall_at_1 | 0.723333333 | 0.75 | 300 | 200 | PASS |
| text_embed_granite / materials.messy.EN_to_DE.recall_at_1 | 0.208333333 | 0.35 | 120 | 78 | PASS |
| text_embed_granite / materials.messy.DE_to_EN.recall_at_1 | 0.300000000 | 0.4666666666666667 | 120 | 77 | PASS |
| text_embed_granite / materials.messy.same_EN.recall_at_1 | 0.641666667 | 0.8416666666666667 | 120 | 88 | PASS |
| text_embed_granite / materials.messy.same_DE.recall_at_1 | 0.575000000 | 0.75 | 120 | 85 | PASS |
| text_embed_granite / vendors.all.auc | 0.968337480 | 0.9942263428485383 | 1348 | 325 | PASS |
| text_embed_granite / gleif.alias.auc | 0.919819820 | 0.8936936936936937 | 104 | 59 | FAIL |
| text_map_to_catalogue / materials.original.EN_to_DE.recall_at_1 | 0.863333333 | 0.92 | 300 | 100 | PASS |
| text_map_to_catalogue / materials.original.DE_to_EN.recall_at_1 | 0.980000000 | 0.9733333333333334 | 300 | 100 | FAIL |
| text_map_to_catalogue / materials.original.same_EN.recall_at_1 | 0.980000000 | 0.9933333333333333 | 300 | 200 | PASS |
| text_map_to_catalogue / materials.original.same_DE.recall_at_1 | 0.953333333 | 0.9933333333333333 | 300 | 200 | PASS |
| text_map_to_catalogue / materials.messy.EN_to_DE.recall_at_1 | 0.833333333 | 0.8416666666666667 | 120 | 78 | PASS |
| text_map_to_catalogue / materials.messy.DE_to_EN.recall_at_1 | 0.950000000 | 0.9 | 120 | 77 | FAIL |
| text_map_to_catalogue / materials.messy.same_EN.recall_at_1 | 0.933333333 | 0.9583333333333334 | 120 | 88 | PASS |
| text_map_to_catalogue / materials.messy.same_DE.recall_at_1 | 0.916666667 | 0.9666666666666667 | 120 | 85 | PASS |

## Parity

```json
{
  "vectors": {
    "passed": true,
    "n": 8545,
    "minimum_cosine": 0.9999999999947734,
    "failures": 0
  },
  "dense": {
    "passed": true,
    "n": 1740,
    "identical": 1740,
    "near_ties": 0,
    "outside": 0,
    "differences": []
  },
  "mapping": {
    "passed": true,
    "n": 1740,
    "identical": 1740,
    "near_ties": 0,
    "outside": 0,
    "differences": []
  }
}
```

## Comparison

Reported only; computed after the Granite verdict was written.

| Pipeline / metric | Result | n | Unique keys |
|---|---:|---:|---:|
| dense / materials.original.EN_to_DE.recall_at_1 | 0.21666666666666667 | 300 | 100 |
| dense / materials.original.DE_to_EN.recall_at_1 | 0.12 | 300 | 100 |
| dense / materials.original.same_EN.recall_at_1 | 0.5933333333333334 | 300 | 200 |
| dense / materials.original.same_DE.recall_at_1 | 0.58 | 300 | 200 |
| dense / materials.original.all.recall_at_1 | 0.3775 | 1200 | 300 |
| dense / materials.messy.EN_to_DE.recall_at_1 | 0.26666666666666666 | 120 | 78 |
| dense / materials.messy.DE_to_EN.recall_at_1 | 0.10833333333333334 | 120 | 77 |
| dense / materials.messy.same_EN.recall_at_1 | 0.575 | 120 | 88 |
| dense / materials.messy.same_DE.recall_at_1 | 0.5666666666666667 | 120 | 85 |
| dense / materials.messy.all.recall_at_1 | 0.37916666666666665 | 480 | 243 |
| dense / vendors.all.auc | 0.9956288854948695 | 1348 | 325 |
| dense / gleif.alias.auc | 0.8923423423423423 | 104 | 59 |
| dense / gleif.rename.auc | 0.8823710073710074 | 118 | 59 |
| dense / gleif.all.auc | 0.8864134404674945 | 148 | 59 |
| numbers / materials.original.EN_to_DE.recall_at_1 | 0.9733333333333334 | 300 | 100 |
| numbers / materials.original.DE_to_EN.recall_at_1 | 0.9333333333333333 | 300 | 100 |
| numbers / materials.original.same_EN.recall_at_1 | 0.99 | 300 | 200 |
| numbers / materials.original.same_DE.recall_at_1 | 0.98 | 300 | 200 |
| numbers / materials.original.all.recall_at_1 | 0.9691666666666666 | 1200 | 300 |
| numbers / materials.messy.EN_to_DE.recall_at_1 | 0.9666666666666667 | 120 | 78 |
| numbers / materials.messy.DE_to_EN.recall_at_1 | 0.9 | 120 | 77 |
| numbers / materials.messy.same_EN.recall_at_1 | 0.975 | 120 | 88 |
| numbers / materials.messy.same_DE.recall_at_1 | 0.9833333333333333 | 120 | 85 |
| numbers / materials.messy.all.recall_at_1 | 0.95625 | 480 | 243 |

Report-only Granite identity diagnostics:

| Metric | Result | n | Unique keys |
|---|---:|---:|---:|
| gleif.rename.auc | 0.902948402948403 | 118 | 59 |
| gleif.all.auc | 0.8991964937910883 | 148 | 59 |

## Not run

- Quantized models, rerankers, calibrated rejection thresholds

Material keys count distinct gold catalogue IDs. Identity keys count source-query entities for vendors and connected LEI components for GLEIF. Groups are never pooled. No-match requests are excluded from recall.
