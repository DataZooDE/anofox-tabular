# PASS

## Floors

| Entry / metric | Floor | Result | n | Unique keys | Pass |
|---|---:|---:|---:|---:|---|
| text_embed_granite_h5 / materials.original.EN_to_DE.recall_at_1 | 0.23666666666666666 | 0.3433333333333333 | 300 | 100 | PASS |
| text_embed_granite_h5 / materials.original.DE_to_EN.recall_at_1 | 0.34 | 0.44666666666666666 | 300 | 100 | PASS |
| text_embed_granite_h5 / materials.original.same_EN.recall_at_1 | 0.7633333333333333 | 0.8366666666666667 | 300 | 200 | PASS |
| text_embed_granite_h5 / materials.original.same_DE.recall_at_1 | 0.68 | 0.7366666666666667 | 300 | 200 | PASS |
| text_embed_granite_h5 / materials.messy.EN_to_DE.recall_at_1 | 0.25833333333333336 | 0.3333333333333333 | 120 | 77 | PASS |
| text_embed_granite_h5 / materials.messy.DE_to_EN.recall_at_1 | 0.325 | 0.475 | 120 | 75 | PASS |
| text_embed_granite_h5 / materials.messy.same_EN.recall_at_1 | 0.7166666666666667 | 0.8166666666666667 | 120 | 92 | PASS |
| text_embed_granite_h5 / materials.messy.same_DE.recall_at_1 | 0.65 | 0.75 | 120 | 94 | PASS |
| text_embed_granite_h5 / vendors.all.auc | 0.9830362667073491 | 0.9954336626856382 | 1272 | 322 | PASS |
| text_embed_granite_h5 / gleif.visible_link.auc | 0.9795560747663551 | 0.9820385514018691 | 246 | 110 | PASS |
| text_map_to_catalogue_h5 / materials.original.EN_to_DE.recall_at_1 | 0.8366666666666667 | 0.92 | 300 | 100 | PASS |
| text_map_to_catalogue_h5 / materials.original.DE_to_EN.recall_at_1 | 0.93 | 0.9666666666666667 | 300 | 100 | PASS |
| text_map_to_catalogue_h5 / materials.original.same_EN.recall_at_1 | 0.9633333333333334 | 0.9966666666666667 | 300 | 200 | PASS |
| text_map_to_catalogue_h5 / materials.original.same_DE.recall_at_1 | 0.9633333333333334 | 0.9866666666666667 | 300 | 200 | PASS |
| text_map_to_catalogue_h5 / materials.messy.EN_to_DE.recall_at_1 | 0.775 | 0.9083333333333333 | 120 | 77 | PASS |
| text_map_to_catalogue_h5 / materials.messy.DE_to_EN.recall_at_1 | 0.8083333333333333 | 0.9166666666666666 | 120 | 75 | PASS |
| text_map_to_catalogue_h5 / materials.messy.same_EN.recall_at_1 | 0.8833333333333333 | 0.9833333333333333 | 120 | 92 | PASS |
| text_map_to_catalogue_h5 / materials.messy.same_DE.recall_at_1 | 0.925 | 0.95 | 120 | 94 | PASS |

## Parity

```json
{
  "vectors": {
    "passed": true,
    "n": 9361,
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
| dense / materials.original.EN_to_DE.recall_at_1 | 0.28 | 300 | 100 |
| dense / materials.original.DE_to_EN.recall_at_1 | 0.11 | 300 | 100 |
| dense / materials.original.same_EN.recall_at_1 | 0.5533333333333333 | 300 | 200 |
| dense / materials.original.same_DE.recall_at_1 | 0.5866666666666667 | 300 | 200 |
| dense / materials.original.all.recall_at_1 | 0.3825 | 1200 | 300 |
| dense / materials.messy.EN_to_DE.recall_at_1 | 0.2833333333333333 | 120 | 77 |
| dense / materials.messy.DE_to_EN.recall_at_1 | 0.14166666666666666 | 120 | 75 |
| dense / materials.messy.same_EN.recall_at_1 | 0.5666666666666667 | 120 | 92 |
| dense / materials.messy.same_DE.recall_at_1 | 0.6083333333333333 | 120 | 94 |
| dense / materials.messy.all.recall_at_1 | 0.4 | 480 | 244 |
| dense / vendors.all.auc | 0.9972499779347892 | 1272 | 322 |
| dense / gleif.alias.auc | 0.8108255451713395 | 274 | 110 |
| dense / gleif.rename.auc | 0.8481308411214953 | 368 | 110 |
| dense / gleif.all.auc | 0.8376714123504236 | 428 | 110 |
| numbers / materials.original.EN_to_DE.recall_at_1 | 0.9733333333333334 | 300 | 100 |
| numbers / materials.original.DE_to_EN.recall_at_1 | 0.9466666666666667 | 300 | 100 |
| numbers / materials.original.same_EN.recall_at_1 | 0.98 | 300 | 200 |
| numbers / materials.original.same_DE.recall_at_1 | 0.9833333333333333 | 300 | 200 |
| numbers / materials.original.all.recall_at_1 | 0.9708333333333333 | 1200 | 300 |
| numbers / materials.messy.EN_to_DE.recall_at_1 | 0.9833333333333333 | 120 | 77 |
| numbers / materials.messy.DE_to_EN.recall_at_1 | 0.9416666666666667 | 120 | 75 |
| numbers / materials.messy.same_EN.recall_at_1 | 1.0 | 120 | 92 |
| numbers / materials.messy.same_DE.recall_at_1 | 0.975 | 120 | 94 |
| numbers / materials.messy.all.recall_at_1 | 0.975 | 480 | 244 |

Report-only Granite identity diagnostics:

| Metric | Result | n | Unique keys |
|---|---:|---:|---:|
| gleif.visible_link.auc | 0.9820385514018691 | 246 | 110 |
| gleif.no_visible_link.auc | 0.6855807743658211 | 242 | 110 |
| gleif.alias.auc | 0.8436915887850467 | 274 | 110 |
| gleif.rename.auc | 0.8420317999757252 | 368 | 110 |
| gleif.all.auc | 0.8424971613241331 | 428 | 110 |

## Not run

- Quantized models, rerankers, calibrated rejection thresholds

Material keys count distinct gold catalogue IDs. Identity keys count source-query entities for vendors and connected LEI components for GLEIF. Groups are never pooled. No-match requests are excluded from recall.
