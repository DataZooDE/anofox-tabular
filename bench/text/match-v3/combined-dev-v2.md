# Combined development v2

fixed weights; five repeats x three cluster-grouped folds; seed 16214; no tuning; report-only populations retained in all-population rows

| Type | Language | N | Whole-file AUC | CV mean AUC |
|---|---|---:|---:|---:|
| address | all | 3200 | 0.9936951834130782 | 0.9939678912525309 |
| address | DE | 1525 | 0.9986009981361158 | 0.9986232748867732 |
| address | EN | 1675 | 0.9893303815080445 | 0.9893556285199032 |
| company_name | all | 1672 | 0.802799462771762 | 0.7864297430185617 |
| company_name | EN | 640 | 0.7185677083333334 | 0.7182530524259858 |
| company_name | unknown | 1032 | 0.8487370550647998 | 0.8522374332327907 |
| material_text | all | 6728 | 0.9940579556968347 | None |
| material_text | DE | 3268 | 0.9951560756416388 | 0.9951066059002059 |
| material_text | EN | 3268 | 0.9958577435039057 | 0.9956939352599072 |
| material_text | unknown | 192 | None | None |
| person_name | all | 3200 | 0.9123565104166667 | 0.910520649737989 |
| person_name | DE | 1525 | 0.8848022222222223 | 0.8852839888116832 |
| person_name | EN | 1675 | 0.9365441176470588 | 0.9365142988671848 |
| records | all | 3200 | 0.9996380208333333 | 0.9996693875685416 |
| records | DE | 1525 | 0.9996733333333333 | 0.9996614960136918 |
| records | EN | 1675 | 0.9996882352941177 | 0.9997061890335852 |
| vendor | all | 1223 | 0.9715848758788922 | None |
| vendor | CS | 8 | 1.0 | None |
| vendor | DE | 741 | 0.9680754876688085 | 0.970176342485356 |
| vendor | EN | 462 | 0.9883040935672515 | 0.989844844856249 |
| vendor | IT | 6 | None | None |
| vendor | PL | 6 | None | None |

## Vendor similar_root (all positives plus matching negative slice)

```json
{
  "all": {
    "n": 503,
    "positive": 303,
    "clusters": 229,
    "auc": 0.909950495049505,
    "changed": 467,
    "cv": {
      "unavailable": "cannot construct class-supported grouped folds; no row-level fallback"
    }
  },
  "EN": {
    "n": 214,
    "positive": 114,
    "clusters": 104,
    "auc": 0.9736842105263158,
    "changed": 202,
    "cv": {
      "mean_auc": 0.9754273504273504,
      "se": 0.0006005756120750181,
      "ci95_split": [
        0.9737598852720828,
        0.977094815582618
      ],
      "repeat_auc": [
        0.9743589743589745,
        0.975,
        0.975,
        0.9777777777777779,
        0.975
      ]
    },
    "fold_sha256": "c00be13c797ac62ec3e1da35e2d082a04a880fc99210eb5d244485a96969e7ff"
  },
  "DE": {
    "n": 288,
    "positive": 188,
    "clusters": 124,
    "auc": 0.8799468085106383,
    "changed": 264,
    "cv": {
      "mean_auc": 0.8846580138319886,
      "se": 0.001019545401409559,
      "ci95_split": [
        0.8818273020999721,
        0.8874887255640052
      ],
      "repeat_auc": [
        0.8884575400704433,
        0.8850378787878789,
        0.8835100038988374,
        0.8835271585605501,
        0.8827574878422336
      ]
    },
    "fold_sha256": "77ee4877897265a312f01355d721023670c7360a8551f7b2a46a9e3bb8e62f90"
  }
}
```

Record aggregation and proposed report-only eligibility comparisons are included in combined-dev-v2.json. Floors are unchanged.
