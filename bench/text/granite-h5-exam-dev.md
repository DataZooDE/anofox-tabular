# BLOCKED

## Floors

| Entry / metric | Floor | Result | n | Unique keys | Pass |
|---|---:|---:|---:|---:|---|
| text_embed_granite_h5 / materials.original.EN_to_DE.recall_at_1 | None | 0.4083333333333333 | 240 | 40 | FAIL |
| text_embed_granite_h5 / materials.original.DE_to_EN.recall_at_1 | None | 0.5375 | 240 | 40 | FAIL |
| text_embed_granite_h5 / materials.original.same_EN.recall_at_1 | None | 0.8291666666666667 | 240 | 80 | FAIL |
| text_embed_granite_h5 / materials.original.same_DE.recall_at_1 | None | 0.8041666666666667 | 240 | 80 | FAIL |
| text_embed_granite_h5 / materials.messy.EN_to_DE.recall_at_1 | None | 0.3375 | 240 | 40 | FAIL |
| text_embed_granite_h5 / materials.messy.DE_to_EN.recall_at_1 | None | 0.44583333333333336 | 240 | 40 | FAIL |
| text_embed_granite_h5 / materials.messy.same_EN.recall_at_1 | None | 0.7708333333333334 | 240 | 80 | FAIL |
| text_embed_granite_h5 / materials.messy.same_DE.recall_at_1 | None | 0.7041666666666667 | 240 | 80 | FAIL |
| text_embed_granite_h5 / vendors.all.auc | None | 0.9851251723963637 | 1030 | 248 | FAIL |
| text_embed_granite_h5 / gleif.visible_link.auc | None | 0.9797979797979798 | 97 | 54 | FAIL |
| text_map_to_catalogue_h5 / materials.original.EN_to_DE.recall_at_1 | None | 0.9333333333333333 | 240 | 40 | FAIL |
| text_map_to_catalogue_h5 / materials.original.DE_to_EN.recall_at_1 | None | 0.9958333333333333 | 240 | 40 | FAIL |
| text_map_to_catalogue_h5 / materials.original.same_EN.recall_at_1 | None | 0.9958333333333333 | 240 | 80 | FAIL |
| text_map_to_catalogue_h5 / materials.original.same_DE.recall_at_1 | None | 0.9833333333333333 | 240 | 80 | FAIL |
| text_map_to_catalogue_h5 / materials.messy.EN_to_DE.recall_at_1 | None | 0.9291666666666667 | 240 | 40 | FAIL |
| text_map_to_catalogue_h5 / materials.messy.DE_to_EN.recall_at_1 | None | 0.9875 | 240 | 40 | FAIL |
| text_map_to_catalogue_h5 / materials.messy.same_EN.recall_at_1 | None | 0.9916666666666667 | 240 | 80 | FAIL |
| text_map_to_catalogue_h5 / materials.messy.same_DE.recall_at_1 | None | 0.9708333333333333 | 240 | 80 | FAIL |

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

Report-only Granite identity diagnostics:

| Metric | Result | n | Unique keys |
|---|---:|---:|---:|
| gleif.visible_link.auc | 0.9797979797979798 | 97 | 54 |
| gleif.no_visible_link.auc | 0.8522727272727273 | 89 | 54 |
| gleif.alias.auc | 0.9670454545454545 | 98 | 54 |
| gleif.rename.auc | 0.8125 | 166 | 54 |
| gleif.all.auc | 0.8300619834710744 | 176 | 54 |

## Not run

- Comparison deferred until H5 floors are frozen
- Quantized models, rerankers, calibrated rejection thresholds
- Reserved heldout5 exam and all reserved fixtures

## Development reproduction

```json
{
  "passed": true,
  "mapping_identical": 1920,
  "mapping_n": 1920,
  "maximum_score_delta": 3.252189344493672e-07,
  "metrics": [
    {
      "metric": "materials.original.EN_to_DE.recall_at_1",
      "expected": 0.9333333333333333,
      "result": 0.9333333333333333,
      "passed": true
    },
    {
      "metric": "materials.original.DE_to_EN.recall_at_1",
      "expected": 0.9958333333333333,
      "result": 0.9958333333333333,
      "passed": true
    },
    {
      "metric": "materials.original.same_EN.recall_at_1",
      "expected": 0.9958333333333333,
      "result": 0.9958333333333333,
      "passed": true
    },
    {
      "metric": "materials.original.same_DE.recall_at_1",
      "expected": 0.9833333333333333,
      "result": 0.9833333333333333,
      "passed": true
    },
    {
      "metric": "materials.messy.EN_to_DE.recall_at_1",
      "expected": 0.9291666666666667,
      "result": 0.9291666666666667,
      "passed": true
    },
    {
      "metric": "materials.messy.DE_to_EN.recall_at_1",
      "expected": 0.9875,
      "result": 0.9875,
      "passed": true
    },
    {
      "metric": "materials.messy.same_EN.recall_at_1",
      "expected": 0.9916666666666667,
      "result": 0.9916666666666667,
      "passed": true
    },
    {
      "metric": "materials.messy.same_DE.recall_at_1",
      "expected": 0.9708333333333333,
      "result": 0.9708333333333333,
      "passed": true
    }
  ]
}
```

Material keys count distinct gold catalogue IDs. Identity keys count source-query entities for vendors and connected LEI components for GLEIF. Groups are never pooled. No-match requests are excluded from recall.
