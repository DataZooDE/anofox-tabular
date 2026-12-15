# PASS

## Floors

| Entry / metric | Floor | Result | n | Unique keys | Pass |
|---|---:|---:|---:|---:|---|
| text_embed_granite / materials.original.EN_to_DE.recall_at_1 | 0.286666667 | 0.4083333333333333 | 240 | 40 | PASS |
| text_embed_granite / materials.original.DE_to_EN.recall_at_1 | 0.406666667 | 0.5375 | 240 | 40 | PASS |
| text_embed_granite / materials.original.same_EN.recall_at_1 | 0.750000000 | 0.8291666666666667 | 240 | 80 | PASS |
| text_embed_granite / materials.original.same_DE.recall_at_1 | 0.723333333 | 0.8041666666666667 | 240 | 80 | PASS |
| text_embed_granite / materials.messy.EN_to_DE.recall_at_1 | 0.208333333 | 0.3375 | 240 | 40 | PASS |
| text_embed_granite / materials.messy.DE_to_EN.recall_at_1 | 0.300000000 | 0.44583333333333336 | 240 | 40 | PASS |
| text_embed_granite / materials.messy.same_EN.recall_at_1 | 0.641666667 | 0.7708333333333334 | 240 | 80 | PASS |
| text_embed_granite / materials.messy.same_DE.recall_at_1 | 0.575000000 | 0.7041666666666667 | 240 | 80 | PASS |
| text_embed_granite / vendors.all.auc | 0.968337480 | 0.9851251723963637 | 1030 | 248 | PASS |
| text_embed_granite / gleif.alias.auc | 0.919819820 | 0.9670454545454545 | 98 | 54 | PASS |
| text_map_to_catalogue / materials.original.EN_to_DE.recall_at_1 | 0.863333333 | 0.9333333333333333 | 240 | 40 | PASS |
| text_map_to_catalogue / materials.original.DE_to_EN.recall_at_1 | 0.980000000 | 0.9958333333333333 | 240 | 40 | PASS |
| text_map_to_catalogue / materials.original.same_EN.recall_at_1 | 0.980000000 | 0.9958333333333333 | 240 | 80 | PASS |
| text_map_to_catalogue / materials.original.same_DE.recall_at_1 | 0.953333333 | 0.9833333333333333 | 240 | 80 | PASS |
| text_map_to_catalogue / materials.messy.EN_to_DE.recall_at_1 | 0.833333333 | 0.925 | 240 | 40 | PASS |
| text_map_to_catalogue / materials.messy.DE_to_EN.recall_at_1 | 0.950000000 | 0.9875 | 240 | 40 | PASS |
| text_map_to_catalogue / materials.messy.same_EN.recall_at_1 | 0.933333333 | 0.9833333333333333 | 240 | 80 | PASS |
| text_map_to_catalogue / materials.messy.same_DE.recall_at_1 | 0.916666667 | 0.9708333333333333 | 240 | 80 | PASS |

## Parity

```json
{
  "vectors": {
    "passed": true,
    "n": 7444,
    "minimum_cosine": 0.9999999999947734,
    "failures": 0
  },
  "dense": {
    "passed": true,
    "n": 1920,
    "identical": 1920,
    "near_ties": 0,
    "outside": 0,
    "differences": []
  },
  "mapping": {
    "passed": true,
    "n": 1920,
    "identical": 1920,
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
| dense / materials.original.EN_to_DE.recall_at_1 | 0.2708333333333333 | 240 | 40 |
| dense / materials.original.DE_to_EN.recall_at_1 | 0.1 | 240 | 40 |
| dense / materials.original.same_EN.recall_at_1 | 0.6041666666666666 | 240 | 80 |
| dense / materials.original.same_DE.recall_at_1 | 0.575 | 240 | 80 |
| dense / materials.original.all.recall_at_1 | 0.3875 | 960 | 120 |
| dense / materials.messy.EN_to_DE.recall_at_1 | 0.225 | 240 | 40 |
| dense / materials.messy.DE_to_EN.recall_at_1 | 0.11666666666666667 | 240 | 40 |
| dense / materials.messy.same_EN.recall_at_1 | 0.5833333333333334 | 240 | 80 |
| dense / materials.messy.same_DE.recall_at_1 | 0.5416666666666666 | 240 | 80 |
| dense / materials.messy.all.recall_at_1 | 0.36666666666666664 | 960 | 120 |
| dense / vendors.all.auc | 0.9938912115763707 | 1030 | 248 |
| dense / gleif.alias.auc | 0.9840909090909091 | 98 | 54 |
| dense / gleif.rename.auc | 0.7926864801864801 | 166 | 54 |
| dense / gleif.all.auc | 0.8144369834710744 | 176 | 54 |
| numbers / materials.original.EN_to_DE.recall_at_1 | 0.9875 | 240 | 40 |
| numbers / materials.original.DE_to_EN.recall_at_1 | 0.9416666666666667 | 240 | 40 |
| numbers / materials.original.same_EN.recall_at_1 | 1.0 | 240 | 80 |
| numbers / materials.original.same_DE.recall_at_1 | 0.9625 | 240 | 80 |
| numbers / materials.original.all.recall_at_1 | 0.9729166666666667 | 960 | 120 |
| numbers / materials.messy.EN_to_DE.recall_at_1 | 0.9875 | 240 | 40 |
| numbers / materials.messy.DE_to_EN.recall_at_1 | 0.95 | 240 | 40 |
| numbers / materials.messy.same_EN.recall_at_1 | 1.0 | 240 | 80 |
| numbers / materials.messy.same_DE.recall_at_1 | 0.9541666666666667 | 240 | 80 |
| numbers / materials.messy.all.recall_at_1 | 0.9729166666666667 | 960 | 120 |

Report-only Granite identity diagnostics:

| Metric | Result | n | Unique keys |
|---|---:|---:|---:|
| gleif.rename.auc | 0.8125 | 166 | 54 |
| gleif.all.auc | 0.8300619834710744 | 176 | 54 |

## Not run

- Quantized models, rerankers, calibrated rejection thresholds
- Reserved heldout4 exam and all reserved fixtures

## Development reproduction

```json
{
  "passed": true,
  "mapping_identical": 1920,
  "mapping_n": 1920,
  "metrics": [
    {
      "metric": "materials.original.EN_to_DE.recall_at_1",
      "pipeline": "dense",
      "expected": 0.4083333333333333,
      "result": 0.4083333333333333,
      "passed": true
    },
    {
      "metric": "materials.original.EN_to_DE.recall_at_1",
      "pipeline": "granite+numbers",
      "expected": 0.9333333333333333,
      "result": 0.9333333333333333,
      "passed": true
    },
    {
      "metric": "materials.original.DE_to_EN.recall_at_1",
      "pipeline": "dense",
      "expected": 0.5375,
      "result": 0.5375,
      "passed": true
    },
    {
      "metric": "materials.original.DE_to_EN.recall_at_1",
      "pipeline": "granite+numbers",
      "expected": 0.9958333333333333,
      "result": 0.9958333333333333,
      "passed": true
    },
    {
      "metric": "materials.original.same_EN.recall_at_1",
      "pipeline": "dense",
      "expected": 0.8291666666666667,
      "result": 0.8291666666666667,
      "passed": true
    },
    {
      "metric": "materials.original.same_EN.recall_at_1",
      "pipeline": "granite+numbers",
      "expected": 0.9958333333333333,
      "result": 0.9958333333333333,
      "passed": true
    },
    {
      "metric": "materials.original.same_DE.recall_at_1",
      "pipeline": "dense",
      "expected": 0.8041666666666667,
      "result": 0.8041666666666667,
      "passed": true
    },
    {
      "metric": "materials.original.same_DE.recall_at_1",
      "pipeline": "granite+numbers",
      "expected": 0.9833333333333333,
      "result": 0.9833333333333333,
      "passed": true
    },
    {
      "metric": "materials.messy.EN_to_DE.recall_at_1",
      "pipeline": "dense",
      "expected": 0.3375,
      "result": 0.3375,
      "passed": true
    },
    {
      "metric": "materials.messy.EN_to_DE.recall_at_1",
      "pipeline": "granite+numbers",
      "expected": 0.925,
      "result": 0.925,
      "passed": true
    },
    {
      "metric": "materials.messy.DE_to_EN.recall_at_1",
      "pipeline": "dense",
      "expected": 0.44583333333333336,
      "result": 0.44583333333333336,
      "passed": true
    },
    {
      "metric": "materials.messy.DE_to_EN.recall_at_1",
      "pipeline": "granite+numbers",
      "expected": 0.9875,
      "result": 0.9875,
      "passed": true
    },
    {
      "metric": "materials.messy.same_EN.recall_at_1",
      "pipeline": "dense",
      "expected": 0.7708333333333334,
      "result": 0.7708333333333334,
      "passed": true
    },
    {
      "metric": "materials.messy.same_EN.recall_at_1",
      "pipeline": "granite+numbers",
      "expected": 0.9833333333333333,
      "result": 0.9833333333333333,
      "passed": true
    },
    {
      "metric": "materials.messy.same_DE.recall_at_1",
      "pipeline": "dense",
      "expected": 0.7041666666666667,
      "result": 0.7041666666666667,
      "passed": true
    },
    {
      "metric": "materials.messy.same_DE.recall_at_1",
      "pipeline": "granite+numbers",
      "expected": 0.9708333333333333,
      "result": 0.9708333333333333,
      "passed": true
    },
    {
      "metric": "vendors.all.auc",
      "pipeline": "dense",
      "expected": 0.9851251723963637,
      "result": 0.9851251723963637,
      "passed": true
    },
    {
      "metric": "gleif.alias.auc",
      "pipeline": "dense",
      "expected": 0.9670454545454545,
      "result": 0.9670454545454545,
      "passed": true
    },
    {
      "metric": "gleif.rename.auc",
      "pipeline": "dense",
      "expected": 0.8125,
      "result": 0.8125,
      "passed": true
    },
    {
      "metric": "gleif.all.auc",
      "pipeline": "dense",
      "expected": 0.8300619834710744,
      "result": 0.8300619834710744,
      "passed": true
    }
  ]
}
```

Material keys count distinct gold catalogue IDs. Identity keys count source-query entities for vendors and connected LEI components for GLEIF. Groups are never pooled. No-match requests are excluded from recall.
