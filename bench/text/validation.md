# BGE-large validation

Only the spike validation snapshot was used. E5-small HF fp32 supplies the exact top-50 candidates; BGE reranking runs through ggml fp32. Identity scores use max(a,b; b,a); material scores use record→candidate. Language cohorts are country-derived (CH grouped as DE), matching the fixture convention; no linguistic detection is claimed. Cross-language material cohorts overlap EN/DE. Material metrics cover 279 matched queries; the spike excludes 30 no-match queries. No rejection threshold is calibrated here.

| Metric | ggml | Floor | Result |
|---|---:|---:|---|
| material.EN.recall50 | 1.0000000000 | 0.9800000000 | PASS |
| material.EN.top1 | 0.8907563025 | 0.8500000000 | PASS |
| material.DE.recall50 | 1.0000000000 | 0.9800000000 | PASS |
| material.DE.top1 | 0.9062500000 | 0.8500000000 | PASS |
| material.EN_to_DE.top1 | 0.5666666667 | 0.5466666667 | PASS |
| material.DE_to_EN.top1 | 0.7200000000 | 0.7000000000 | PASS |
| gleif.alias.auc | 0.9943181818 | 0.9500000000 | PASS |
| vendor.all.auc | 0.9959491368 | 0.9500000000 | PASS |
| vendor.DE.auc | 0.9976396727 | 0.9500000000 | PASS |
| vendor.EN.auc | 1.0000000000 | 0.9500000000 | PASS |
| vendor.other.auc | 0.9967213115 | 0.9500000000 | PASS |
| vendor.country:AT.auc | 1.0000000000 | 0.9500000000 | PASS |
| vendor.country:CH.auc | 1.0000000000 | 0.9500000000 | PASS |
| vendor.country:CZ.auc | 0.9846938776 | 0.9500000000 | PASS |
| vendor.country:DE.auc | 0.9970033296 | 0.9500000000 | PASS |
| vendor.country:GB.auc | 1.0000000000 | 0.9500000000 | PASS |
| vendor.country:IT.auc | 1.0000000000 | 0.9500000000 | PASS |
| vendor.country:US.auc | 1.0000000000 | 0.9500000000 | PASS |
| vendor.language:CS.auc | 0.9846938776 | 0.9500000000 | PASS |
| vendor.language:DE.auc | 0.9976396727 | 0.9500000000 | PASS |
| vendor.language:EN.auc | 1.0000000000 | 0.9500000000 | PASS |
| vendor.language:IT.auc | 1.0000000000 | 0.9500000000 | PASS |

GLEIF diagnostic AUC: all pairs 0.8544679752066116, renames 0.8365384615384616. Alias AUC compares 10 positive aliases with all 88 negatives; rename AUC compares 78 positive renames with the same negatives.

| GLEIF stratum | Pairs | Zero token overlap | Zero overlap excluding legal forms |
|---|---:|---:|---:|
| all | 176 | 17 | 122 |
| rename | 78 | 9 | 36 |
| alias | 10 | 0 | 1 |
| negative | 88 | 8 | 85 |

Unavailable two-class AUC cohorts: country:AT/CH, country:AT/DE, country:CH/DE, country:GB/US, country:PL, language:PL.

Parity: `{"max_score_error": 5.695558564944303e-06, "max_logit_error": 8.96453857421875e-05, "identical_complete_rankings": 279, "material_queries": 279, "metrics_exactly_equal_hf": true}`.

Held-out: not opened or scored; owner freeze commit required. q8 is rejected on small-set parity and has no quality-acceptance claim.
