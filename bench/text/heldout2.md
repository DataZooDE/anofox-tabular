# text_match heldout2: FAIL

Gates frozen in `195f67e`. Precision was selected on validation before heldout2 access: **fp32**. E5-small HF fp32 supplies the top-50 candidates; BGE-large ggml reranks them. GTE-multilingual-base is the future embedding default and is not substituted into this frozen evaluation.

The source split was evaluated once per model/backend. No tuning or repeated inference. Identity pairs use the maximum of both orders; materials use record→candidate. Country-derived vendor language cohorts and GLEIF alias/rename negative reuse match validation.

| Floor | ggml | HF fp32 | Minimum | ggml verdict | HF verdict |
|---|---:|---:|---:|---|---|
| material.EN.recall50 | 1.0000000000 | 1.0000000000 | 0.9800000000 | PASS | PASS |
| material.EN.top1 | 0.8692307692 | 0.8692307692 | 0.8500000000 | PASS | PASS |
| material.DE.recall50 | 0.9928571429 | 0.9928571429 | 0.9800000000 | PASS | PASS |
| material.DE.top1 | 0.8500000000 | 0.8500000000 | 0.8500000000 | PASS | PASS |
| material.EN_to_DE.top1 | 0.5211267606 | 0.5211267606 | 0.5466666667 | FAIL | FAIL |
| material.DE_to_EN.top1 | 0.5494505495 | 0.5494505495 | 0.7000000000 | FAIL | FAIL |
| gleif.alias.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.all.auc | 0.9974793767 | 0.9974793767 | 0.9500000000 | PASS | PASS |
| vendor.DE.auc | 0.9962638545 | 0.9962638545 | 0.9500000000 | PASS | PASS |
| vendor.EN.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.other.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.country:AT.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.country:CH.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.country:CZ.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.country:DE.auc | 0.9947469109 | 0.9947469109 | 0.9500000000 | PASS | PASS |
| vendor.country:GB.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.country:IT.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.country:PL.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.country:US.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.language:CS.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.language:DE.auc | 0.9962638545 | 0.9962638545 | 0.9500000000 | PASS | PASS |
| vendor.language:EN.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.language:IT.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |
| vendor.language:PL.auc | 1.0000000000 | 1.0000000000 | 0.9500000000 | PASS | PASS |

## Failed-floor uncertainty

95% Wilson score intervals for material queries; DeLong normal intervals for AUC. AUC intervals assume independent pairs and are not adjusted for shared entities. These are descriptive intervals; frozen gates use point estimates.

| Failed floor | n | ggml 95% CI | HF 95% CI | HF fails too |
|---|---:|---|---|---|
| material.EN_to_DE.top1 | 71 | [0.4068599735, 0.6332247609] | [0.4068599735, 0.6332247609] | True |
| material.DE_to_EN.top1 | 91 | [0.4472928937, 0.6476023147] | [0.4472928937, 0.6476023147] | True |

## E5-small candidate recall@50

These candidate metrics remain visible independently of the future embedder choice. Directional cohorts overlap EN/DE.

| Cohort | Queries | Recall@50 |
|---|---:|---:|
| all | 540 | 0.9962962963 |
| DE | 280 | 0.9928571429 |
| EN | 260 | 1.0000000000 |
| cross | 162 | 0.9876543210 |
| EN_cross | 71 | 1.0000000000 |
| DE_cross | 91 | 0.9780219780 |

## Diagnostics

| GLEIF stratum | Pairs (positive) | ggml AUC | HF AUC |
|---|---:|---:|---:|
| other_alias | 153 (29) | 1.0000000000 | 1.0000000000 |
| rename | 219 (95) | 0.7829371817 | 0.7829371817 |
| all | 248 (124) | 0.8337018730 | 0.8337018730 |

Only alias AUC is gated. Rename and all-pair AUC are diagnostics.

| GLEIF stratum | Pairs | Zero token overlap | Zero overlap excluding legal forms |
|---|---:|---:|---:|
| alias | 29 | 0 | 1 |
| all | 248 | 45 | 177 |
| negative | 124 | 36 | 120 |
| rename | 95 | 9 | 56 |

Unavailable two-class vendor AUC strata: country:AT/CH, country:AT/DE, country:CH/DE, country:GB/US.

Numerical comparison: max score error 4.02116273e-05; max raw-logit error 0.000413417816; 538/540 complete rankings identical. Quality metrics exactly equal HF: True.

Complete-ranking identity: **FAIL**. Top-1 candidates identical: 540/540. Ranking identity has a descriptive 95% Wilson interval [0.9865976290, 0.9989837226], n=540. The HF self-reference is identical by definition; this is a backend parity failure.

- `material:H2M0195` differs at ranks 42, 43; top-1 unchanged: True.

- `material:H2M0197` differs at ranks 23, 24; top-1 unchanged: True.

These small lower-ranked score differences still fail the strict identity gate. No tolerance, tie-breaking or model adjustment was made after evaluation.

Matched-material denominators exclude 60 no-match queries, as in the frozen harness. No rejection threshold was calibrated. Full provenance, raw-output hashes and run markers are recorded in [match-heldout2.json](match-heldout2.json).

Throughput was not run, per owner instruction while other builds are active. No throughput claims are made.
