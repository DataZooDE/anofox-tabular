# Combined development v2

fixed weights; five repeats x three cluster-grouped folds; seed 16214; no tuning; report-only populations retained in all-population rows

| Type | Language | N | Whole-file AUC | CV mean AUC |
|---|---|---:|---:|---:|
| address | all | 3200 | 0.9936951834130782 | 0.9939678912525309 |
| address | DE | 1525 | 0.9986009981361158 | 0.9986232748867732 |
| address | EN | 1675 | 0.9893303815080445 | 0.9893556285199032 |
| company_name | all | 1672 | 0.8053654144059583 | 0.7835699238004554 |
| company_name | EN | 640 | 0.7048567708333333 | 0.7049020450465981 |
| company_name | unknown | 1032 | 0.8574805200008012 | 0.8593869350957156 |
| material_text | all | 6728 | 0.9940579556968347 | None |
| material_text | DE | 3268 | 0.9951560756416388 | 0.9951066059002059 |
| material_text | EN | 3268 | 0.9958577435039057 | 0.9956939352599072 |
| material_text | unknown | 192 | None | None |
| person_name | all | 3200 | 0.9123565104166667 | 0.910520649737989 |
| person_name | DE | 1525 | 0.8848022222222223 | 0.8852839888116832 |
| person_name | EN | 1675 | 0.9365441176470588 | 0.9365142988671848 |
| records | all | 3200 | 0.9996359375 | 0.9996685800750015 |
| records | DE | 1525 | 0.9996711111111111 | 0.9996602071213658 |
| records | EN | 1675 | 0.9996882352941177 | 0.9997061890335852 |
| vendor | all | 1223 | 0.9511981632945903 | None |
| vendor | CS | 8 | 1.0 | None |
| vendor | DE | 741 | 0.9652283482744026 | 0.9649566435373547 |
| vendor | EN | 462 | 0.9245815688646905 | 0.92348296907612 |
| vendor | IT | 6 | None | None |
| vendor | PL | 6 | None | None |

## Vendor similar_root (all positives plus matching negative slice)

```json
{
  "all": {
    "n": 503,
    "positive": 303,
    "clusters": 229,
    "auc": 0.7755280528052805,
    "changed": 0,
    "cv": {
      "unavailable": "cannot construct class-supported grouped folds; no row-level fallback"
    }
  },
  "EN": {
    "n": 214,
    "positive": 114,
    "clusters": 104,
    "auc": 0.7375438596491228,
    "changed": 0,
    "cv": {
      "mean_auc": 0.7372544208871445,
      "se": 0.0009121620664975842,
      "ci95_split": [
        0.7347218530784276,
        0.7397869886958615
      ],
      "repeat_auc": [
        0.7400043311808018,
        0.7357768865121807,
        0.7384880793809364,
        0.7370582056351952,
        0.7349446017266087
      ]
    },
    "fold_sha256": "c00be13c797ac62ec3e1da35e2d082a04a880fc99210eb5d244485a96969e7ff"
  },
  "DE": {
    "n": 288,
    "positive": 188,
    "clusters": 124,
    "auc": 0.8077127659574468,
    "changed": 0,
    "cv": {
      "mean_auc": 0.8079693052235596,
      "se": 0.0013486236402669262,
      "ci95_split": [
        0.8042249258606586,
        0.8117136845864605
      ],
      "repeat_auc": [
        0.8121365718004373,
        0.8044324548001018,
        0.8098144539445636,
        0.8066060072600235,
        0.8068570383126715
      ]
    },
    "fold_sha256": "77ee4877897265a312f01355d721023670c7360a8551f7b2a46a9e3bb8e62f90"
  }
}
```

Record aggregation and proposed report-only eligibility comparisons are included in combined-dev-v2.json. Floors are unchanged.
