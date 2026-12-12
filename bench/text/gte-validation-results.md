# GTE validation and proposed floors

Validation only. No held-out fixture was opened or scored. No gates were changed.
All backends use the E5 metric definitions and identical validation features/truth.
E5 values reuse its saved validation predictions, after checking input identity.

| Metric | n | HF | ggml fp32 | E5-small ggml | validation − 0.02 | lower 95% |
|---|---:|---:|---:|---:|---:|---:|
| materials.all.recall_at_1 | 279 | 0.494624 | 0.494624 | 0.430108 | 0.474624 | 0.436430 |
| materials.all.recall_at_10 | 279 | 0.802867 | 0.802867 | 0.713262 | 0.782867 | 0.752208 |
| materials.all.recall_at_50 | 279 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.986418 |
| materials.EN.recall_at_1 | 119 | 0.537815 | 0.537815 | 0.495798 | 0.517815 | 0.448459 |
| materials.EN.recall_at_10 | 119 | 0.840336 | 0.840336 | 0.781513 | 0.820336 | 0.764050 |
| materials.EN.recall_at_50 | 119 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.968728 |
| materials.DE.recall_at_1 | 160 | 0.462500 | 0.462500 | 0.381250 | 0.442500 | 0.387029 |
| materials.DE.recall_at_10 | 160 | 0.775000 | 0.775000 | 0.662500 | 0.755000 | 0.704287 |
| materials.DE.recall_at_50 | 160 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.976554 |
| materials.cross_language.recall_at_1 | 80 | 0.212500 | 0.212500 | 0.087500 | 0.192500 | 0.137124 |
| materials.cross_language.recall_at_10 | 80 | 0.525000 | 0.525000 | 0.237500 | 0.505000 | 0.416956 |
| materials.cross_language.recall_at_50 | 80 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.954182 |
| materials.DE_to_EN.recall_at_1 | 50 | 0.180000 | 0.180000 | 0.140000 | 0.160000 | 0.097702 |
| materials.DE_to_EN.recall_at_10 | 50 | 0.580000 | 0.580000 | 0.300000 | 0.560000 | 0.442334 |
| materials.DE_to_EN.recall_at_50 | 50 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.928652 |
| materials.EN_to_DE.recall_at_1 | 30 | 0.266667 | 0.266667 | 0.000000 | 0.246667 | 0.141827 |
| materials.EN_to_DE.recall_at_10 | 30 | 0.433333 | 0.433333 | 0.133333 | 0.413333 | 0.273775 |
| materials.EN_to_DE.recall_at_50 | 30 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.886487 |
| vendors.all.recall_at_1 | 143 | 0.986014 | 0.986014 | 1.000000 | 0.966014 | 0.950443 |
| vendors.all.recall_at_10 | 143 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.973839 |
| vendors.all.recall_at_50 | 143 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.973839 |
| vendors.EN.recall_at_1 | 14 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.784689 |
| vendors.EN.recall_at_10 | 14 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.784689 |
| vendors.EN.recall_at_50 | 14 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.784689 |
| vendors.DE.recall_at_1 | 113 | 0.982301 | 0.982301 | 1.000000 | 0.962301 | 0.937755 |
| vendors.DE.recall_at_10 | 113 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.967122 |
| vendors.DE.recall_at_50 | 113 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.967122 |
| vendors.other.recall_at_1 | 16 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.806392 |
| vendors.other.recall_at_10 | 16 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.806392 |
| vendors.other.recall_at_50 | 16 | 1.000000 | 1.000000 | 1.000000 | 0.980000 | 0.806392 |
| gleif.all.auc | 176 | 0.770403 | 0.770403 | 0.708807 | 0.750403 | 0.693953 |
| gleif.rename.auc | 166 | 0.742716 | 0.742716 | 0.685897 | 0.722716 | 0.657485 |
| gleif.other_alias.auc | 98 | 0.986364 | 0.986364 | 0.887500 | 0.966364 | 0.959091 |

The owner chooses floors. The −0.02 column is exact, without rounding or clipping.
The confidence column is the lower endpoint of a two-sided 95% interval: Wilson for recall;
AUC independently resamples positives and negatives (10,000 draws, seed 20261212).
AUC n is positives plus negatives; class counts are in the JSON report.
These intervals are conditional on this validation fixture. Repeated entities/templates
and model selection limit population-level interpretation.

| Backend | Minimum cosine vs HF | Materials R@1 | R@10 | DE→EN R@10 | Alias AUC |
|---|---:|---:|---:|---:|---:|
| f32 | 0.999999999995 | 0.494624 | 0.802867 | 0.580000 | 0.986364 |
| q8 | 0.999981058127 | 0.494624 | 0.806452 | 0.580000 | 0.986364 |
| q8_broad | 0.999153860300 | 0.498208 | 0.806452 | 0.600000 | 0.986364 |

q8: cosine ≥0.999 and maximum per-cohort R@10 drop ≤0.005: PASS (golden minimum cosine 0.999990583412; maximum drop 0.000000).

q8_broad: cosine ≥0.999 and maximum per-cohort R@10 drop ≤0.005: FAIL (golden minimum cosine 0.998996682654; maximum drop 0.000000).

q8 candidates are not registered; absolute quality floors have not been frozen.
Weight sizes (bytes): fp32 = 1,221,765,976, q8_vocabulary = 657,657,640, q8_broad = 324,996,808.
No throughput measurements or claims were made.
Fresh-data evaluation after owner-approved floors remains a merge requirement.
