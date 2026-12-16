# Proposed floors for heldout5

**Proposal only: nothing is frozen; gates.json is unchanged.**

These thresholds ask whether Granite can repeat its last-exam level on fresh requests. They use the spent heldout4 exam, not the easier practice requests. Numeric mapping uses the owner’s Tversky rule `t = |Q∩C| / (|Q∩C| + |Q\C| + 0.25|C\Q|)`, score `cosine + 0.75t`. The approximations below were chosen by the orchestrator; the owner chose the last-exam reference, new pipeline and size-aware joint 5% objective.

**Common q = 0.003650182509125455; calibration joint failure 4.980%; independent check 4.875%.** Each uses 20,000 replicates, with seeds 20261215 and 20261216. The next quantile step yields 5.070%, above 5%. Floors were fixed before the independent check and were not retuned.

The reference reflects observed failures, not an assurance of passing the next exam. In particular, messy DE→EN mapping is 89.17% under the new rule on H4, versus 90.00% in the Jaccard exam and 98.75% on practice data. Lower thresholds acknowledge this observed level; they do not demonstrate improved retrieval.

| Pipeline | Group / cohort | Old floor | H4 exam observed | H4 with current rule | Reference estimate | H5 n / keys | New floor | Calibration failure | Independent failure |
|---|---|---:|---:|---:|---:|---|---:|---:|---:|
| dense | original / EN_to_DE | 0.286666667 | 0.356666667 | 0.356666667 | 0.356666667 | 300 requests / 100 keys | 0.236666667 | 0.335% | 0.305% |
| tversky | original / EN_to_DE | 0.863333333 | 0.920000000 | 0.916666667 | 0.916666667 | 300 requests / 100 keys | 0.836666667 | 0.265% | 0.250% |
| dense | original / DE_to_EN | 0.406666667 | 0.466666667 | 0.466666667 | 0.466666667 | 300 requests / 100 keys | 0.340000000 | 0.360% | 0.345% |
| tversky | original / DE_to_EN | 0.980000000 | 0.973333333 | 0.973333333 | 0.973333333 | 300 requests / 100 keys | 0.930000000 | 0.280% | 0.235% |
| dense | original / same_EN | 0.750000000 | 0.840000000 | 0.840000000 | 0.840000000 | 300 requests / 200 keys | 0.763333333 | 0.305% | 0.275% |
| tversky | original / same_EN | 0.980000000 | 0.993333333 | 0.993333333 | 0.993333333 | 300 requests / 200 keys | 0.963333333 | 0.185% | 0.165% |
| dense | original / same_DE | 0.723333333 | 0.750000000 | 0.750000000 | 0.750000000 | 300 requests / 200 keys | 0.680000000 | 0.295% | 0.405% |
| tversky | original / same_DE | 0.953333333 | 0.993333333 | 0.993333333 | 0.993333333 | 300 requests / 200 keys | 0.963333333 | 0.195% | 0.170% |
| dense | messy / EN_to_DE | 0.208333333 | 0.350000000 | 0.350000000 | 0.350000000 | 120 requests / 77 keys | 0.258333333 | 0.235% | 0.150% |
| tversky | messy / EN_to_DE | 0.833333333 | 0.841666667 | 0.841666667 | 0.841666667 | 120 requests / 77 keys | 0.775000000 | 0.255% | 0.230% |
| dense | messy / DE_to_EN | 0.300000000 | 0.466666667 | 0.466666667 | 0.466666667 | 120 requests / 75 keys | 0.325000000 | 0.315% | 0.385% |
| tversky | messy / DE_to_EN | 0.950000000 | 0.900000000 | 0.891666667 | 0.891666667 | 120 requests / 75 keys | 0.808333333 | 0.345% | 0.385% |
| dense | messy / same_EN | 0.641666667 | 0.841666667 | 0.841666667 | 0.841666667 | 120 requests / 92 keys | 0.716666667 | 0.280% | 0.220% |
| tversky | messy / same_EN | 0.933333333 | 0.958333333 | 0.958333333 | 0.958333333 | 120 requests / 92 keys | 0.883333333 | 0.190% | 0.160% |
| dense | messy / same_DE | 0.575000000 | 0.750000000 | 0.750000000 | 0.750000000 | 120 requests / 94 keys | 0.650000000 | 0.295% | 0.265% |
| tversky | messy / same_DE | 0.916666667 | 0.966666667 | 0.966666667 | 0.966666667 | 120 requests / 94 keys | 0.925000000 | 0.240% | 0.250% |
| dense | vendors / all | 0.968337480 | 0.994226343 | 0.994226343 | 0.994226343 | 201 positive pairs / sampled negatives vary | 0.983036267 | 0.360% | 0.450% |
| dense | gleif / visible_link | 0.919819820 † | 0.893693694 † | 1.000000000 | 0.993589744 | 32 visible positives / 214 negatives | 0.979556075 | 0.340% | 0.350% |

† The historical alias floor and exam value concern **all aliases**; the new gate concerns **visible_link only**, so they are not like-for-like. For mapping, the old exam column is Jaccard 0.5 and the current-rule column is Tversky β=0.25, weight=0.75. Dense/vendor results do not depend on numbers.

## Reference verification and target design

Before using the new numeric outcomes, all 1,740 Round-7 Jaccard baseline winners matched the saved exam mapping checkpoint. All eight dense cohort values and the vendor AUC reproduce from the exam’s 3,850 cached ggml vectors. Tversky winners also reproduce all 1,740 saved post-hoc outcomes from those vectors. Post-hoc H4 results are reference data, not evidence of fresh-data generalisation. No model was loaded or run.

H5 counts come from `git show 840f39b:test/data/text/README.md`. The frozen Round-6 `alias_link` rule was applied only to name pairs from the same commit: **32 visible-link positives**, **28 no-visible-link positives**, 60 aliases in total, and 214 negatives. No H5 materials/vendor payload, embeddings, ranking or model AUC was accessed or computed.

Original cohorts retain 300 requests over 100 / 100 / 200 / 200 keys (EN→DE, DE→EN, same EN, same DE). Messy cohorts have 120 requests over 77 / 75 / 92 / 94 keys. No-match requests remain excluded. Vendors have 201 positive pairs; the README’s 135,259 negatives describe the full universe, not the evaluation pair sampler.

## Non-degenerate visible-link alternative

H4 has AUC 1.0 on 17 visible positives against 74 negatives. A pure empirical H4 bootstrap would always yield 1.0, with floor 1.0 and zero simulated failure. That would hide uncertainty from the small positive cohort and demand another perfect ranking.

Proposed alternative: pool those pairs with the Round-3 validation visible-link cohort (9 positives / 88 negatives, AUC 0.979797980). The pooled reference has 26 positives / 162 negatives and AUC 0.993589744. Its source-qualified LEI-component bootstrap supplies the alias floor in the table. This admits observed non-perfect rankings and is conservative relative to the degenerate H4-only floor, but it is not a distribution-free confidence guarantee. Cross-source positive/negative comparisons assume comparable Granite score scales; no scores are calibrated or shifted.

**Reported only, no floor:** H4 no-visible-link AUC 0.754677755 (13 positives / 74 negatives); H4 all-alias AUC 0.893693694 (30 positives / 74 negatives). Their H5 scores were not computed.

## Orchestrator-chosen approximations and calibration

- **materials:** Uniform source-key draws with replacement, then uniform within-key requests; source pools can be ragged. Target multiplicities are the most even layout, including original same-language 100 keys once/100 twice. This ignores association between a source key’s multiplicity and difficulty.
- **messy:** Exactly 30 slots per kind, randomly assigned across the most-even key slots. If the sampled key lacks the requested kind, draw only from that key’s other messy requests in the same cohort; report fallback rates.
- **vendor:** Draw H4 source-query clusters uniformly with replacement until 201 positive pairs are accumulated. Keep each selected cluster’s negatives, including negative-only draws. Randomly trim positives in the last cluster to 201. Negative count and duplicate-group count vary; the 135259 full-universe H5 negatives are NOT the frozen top-three/hard-negative evaluation pool. This scaling does not reconstruct 400 entities or exactly 60 groups.
- **alias:** Pool H4 and Round-3 validation visible-link positives and all negatives, with source-qualified connected-LEI components. Compare positives and negatives across the pooled source sets. Draw components with replacement, sharing labels until quotas fill; random final-component trimming gives 32 visible positives and 214 negatives. This conservative empirical alternative assumes comparable score scales across sources and is not a formal coverage guarantee.
- **joint:** Dense and Tversky share request draws within each group/cohort. Groups, cohorts, vendors and aliases are independent for joint simulation; real cross-cohort shared-key dependence is not reconstructed.

Missing-kind fallback in the calibration simulations (the two pipelines share each draw):

- EN_to_DE: 1,629,817/2,400,000 = 67.909%; 34 keys once / 43 twice per simulated cohort.
- DE_to_EN: 1,503,578/2,400,000 = 62.649%; 30 keys once / 45 twice per simulated cohort.
- same_EN: 1,628,247/2,400,000 = 67.844%; 64 keys once / 28 twice per simulated cohort.
- same_DE: 1,624,968/2,400,000 = 67.707%; 68 keys once / 26 twice per simulated cohort.

Vendor replicates retain exactly 201 positives and 689–1794 negatives (mean 1142.32); source-cluster draws range from 185 to 542. No model is used to infer H5’s negative-pool size.

The a10/a12 common-quantile search is reused: maximize q subject to a union failure rate ≤5% over all 18 floors. Recall rounds down to 1/n; visible-link AUC rounds down to 1/(2×32×214). Vendor AUC uses the lower observed q order statistic on that replicate’s 1/(2 P N) lattice. Failure is strictly below the floor. All original/messy groups remain separate. The independent seed uses the same reference model and assumptions, but fresh draws and fixed thresholds. Sampling/model-transfer uncertainty remains; this is a conditional predictive simulation, not a population-wide 95% guarantee.

Entry-level joint rates: dense 3.085% calibration / 3.120% check; Tversky 1.950% / 1.835%. Full source/tool hashes, q boundary evidence, per-floor rates and independent fallback counts are in [granite-floors-h5.json](granite-floors-h5.json).

Parity remains per-text cosine ≥0.999 against HF fp32, and first-hit agreement except swaps whose HF gap is ≤0.002. This proposal does not execute parity or change runtime behavior. No build, commits, uploads or H5 model scoring were performed.

Reproduce (reads spent H4/cache and allowed H5 names only):

```sh
OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1 uv run --frozen --project tools/export_text/granite python tools/export_text/granite/floors_h5.py
```
