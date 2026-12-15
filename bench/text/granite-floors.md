# Proposed Granite floors

**Proposed, not frozen or approved.** No heldout4 file was opened, read or hashed. Design counts come only from the two fixture README files at main `13cefe5`. The orchestrator chose the approximations on 2026-12-15; the owner chose size-aware bounds and the joint 5% failure level.

Development materials are frozen **v2-confirm**, with 240 requests per group/cohort. Dense outcomes come from the spike; Granite + numbers matches the 1,920/1,920 PR #165 parity record. Identity metrics use round-3 validation pairs. No v2-select outcomes or new inference are used.

| Pipeline | Group | Cohort / metric | Development estimate | Heldout4 n / keys | Floor at q | Per-floor failure (calibration) | Old 2.5% floor |
|---|---|---|---:|---|---:|---:|---:|
| dense | original | EN_to_DE / recall@1 | 0.408333333 | 300 / 100 | 0.286666667 | 0.345% | 0.316666667 |
| granite+numbers | original | EN_to_DE / recall@1 | 0.933333333 | 300 / 100 | 0.863333333 | 0.335% | 0.883333333 |
| dense | original | DE_to_EN / recall@1 | 0.537500000 | 300 / 100 | 0.406666667 | 0.345% | 0.440000000 |
| granite+numbers | original | DE_to_EN / recall@1 | 0.995833333 | 300 / 100 | 0.980000000 | 0.245% | 0.986666667 |
| dense | original | same_EN / recall@1 | 0.829166667 | 300 / 200 | 0.750000000 | 0.330% | 0.773333333 |
| granite+numbers | original | same_EN / recall@1 | 0.995833333 | 300 / 200 | 0.980000000 | 0.130% | 0.986666667 |
| dense | original | same_DE / recall@1 | 0.804166667 | 300 / 200 | 0.723333333 | 0.325% | 0.746666667 |
| granite+numbers | original | same_DE / recall@1 | 0.983333333 | 300 / 200 | 0.953333333 | 0.215% | 0.963333333 |
| dense | messy | EN_to_DE / recall@1 | 0.337500000 | 120 / 78 | 0.208333333 | 0.240% | 0.241666667 |
| granite+numbers | messy | EN_to_DE / recall@1 | 0.925000000 | 120 / 78 | 0.833333333 | 0.335% | 0.858333333 |
| dense | messy | DE_to_EN / recall@1 | 0.445833333 | 120 / 77 | 0.300000000 | 0.230% | 0.341666667 |
| granite+numbers | messy | DE_to_EN / recall@1 | 0.987500000 | 120 / 77 | 0.950000000 | 0.115% | 0.966666667 |
| dense | messy | same_EN / recall@1 | 0.770833333 | 120 / 88 | 0.641666667 | 0.365% | 0.675000000 |
| granite+numbers | messy | same_EN / recall@1 | 0.983333333 | 120 / 88 | 0.933333333 | 0.140% | 0.950000000 |
| dense | messy | same_DE / recall@1 | 0.704166667 | 120 / 85 | 0.575000000 | 0.365% | 0.608333333 |
| granite+numbers | messy | same_DE / recall@1 | 0.970833333 | 120 / 85 | 0.916666667 | 0.280% | 0.933333333 |
| dense | vendors | all / AUC | 0.985125172 | 400 entities / 60 duplicate groups / 521 rows; pair n varies | 0.968337480 | 0.365% | 0.973552289 |
| dense | gleif | alias / AUC | 0.967045455 | 30 positive + 74 negative / components approximated | 0.919819820 | 0.350% | 0.936486486 |
| dense | gleif | rename / AUC | 0.812500000 | 44 positive + 74 negative / components unknown | report only | not gated | not gated |
| dense | gleif | all / AUC | 0.830061983 | 74 positive + 74 negative / components unknown | report only | not gated | not gated |

**Common quantile q = 0.003700185009250462** (quantile level 0.370018501%). **Calibration joint failure: 4.905%** across all 18 gated floors; dense entry 3.215%, mapping entry 1.785%. The old per-floor 2.5% thresholds had joint failure 30.375%.

**Independent check joint failure: 4.455%** on 20,000 fresh replicates with seed 20261216; dense entry 2.880%, mapping entry 1.615%. Floors were fixed before this check; its results were not used to select or adjust q. Per-floor check rates are in the JSON.

The monotone search selects the largest feasible floating-point q on [0,1]. Its adjacent next q = 0.0037001850092504623 gives union failure 5.035%, above 5%; no closer feasible failure rate is available under the specified rounding rules. The union is computed on jointly indexed replicates, pairing pipelines within a cohort and assuming independent cohorts, groups and identity tasks. The 5% calibration is conditional on these approximations and the empirical development model, not a population-wide guarantee.

## Method and orchestrator-chosen approximations

NumPy PCG64 seed 20261215; 20,000 replicates. First resample development keys with replacement, then requests within each sampled key. Original directional cohorts use 100 keys × 3 requests; same-language cohorts use 100 × 1 and 100 × 2. No-match requests are excluded. Dense and mapping always use the same request draw. Failure means strictly below the floor.

- **messy:** Most even multiplicities: n-k keys twice, 2k-n once. Randomly assign exactly 30 slots per kind. Draw within sampled key/kind; if absent, draw only from that key’s other messy requests in the same cohort.
- **vendor:** Scale validation source-query clusters by sampling until 60 positive-bearing (duplicate) cluster draws. Keep every selected cluster’s own positive and negative pairs, including negative-only clusters drawn before the 60th duplicate cluster. Pair counts vary; this is not an exact 400-entity/521-row reconstruction.
- **gleif:** Uniform LEI-component resampling with replacement until 30 alias positives and 74 negatives are filled. Retain both labels from each shared component draw while their quotas remain open. Only alias-bearing components supply positives; all validation negatives are eligible. Randomly permute and trim a component’s rows of each label at its quota; ignore that label after it is full. This approximates unknown target component incidence.
- **joint:** Dense and mapping share key/request draws within each group/cohort. Cohorts, groups and identity tasks are independent. The all-floor joint failure probability is approximate under this assumption.

Messy missing-kind fallback counts (both pipelines share each fallback):

- EN_to_DE: 450,081/2,400,000 (18.753%); 36 keys once, 42 twice per replicate. Fallback counts a/b/c/d: 45158 / 164506 / 165516 / 74901.
- DE_to_EN: 554,396/2,400,000 (23.100%); 34 keys once, 43 twice per replicate. Fallback counts a/b/c/d: 119488 / 165362 / 164281 / 105265.
- same_EN: 1,034,227/2,400,000 (43.093%); 56 keys once, 32 twice per replicate. Fallback counts a/b/c/d: 254602 / 240013 / 285203 / 254409.
- same_DE: 1,050,558/2,400,000 (43.773%); 50 keys once, 35 twice per replicate. Fallback counts a/b/c/d: 247737 / 262475 / 277321 / 263025.

Vendor validation has 248 source-query clusters, 48 positive-bearing. Scaling to 60 duplicate draws gives 134–265 positive and 735–1512 negative pairs per replicate. No fixed heldout pair denominator is inferred from 400 entities / 60 duplicate groups / 521 rows.

Recall uses the linear q quantile rounded down to 1/n. Alias AUC uses the same q rounded down to 1/(2 × 30 × 74), allowing half-credit ties. Vendor AUC uses the lower observed q order statistic, on that replicate’s 1/525732 lattice; its denominator varies under the specified scaling. The old 2.5% comparison uses the exact same calibration replicates and rounding rules. All AUCs collapse the two orientations by maximum score. Alias uses alias positives and all negatives; rename and all-pairs AUC are reported only as development estimates.

These predictive plug-in bounds assume development outcomes represent future requests. They are not confidence bounds for the unknown population performance. Sparse empirical pools cannot generate unseen errors. Choosing q on calibration replicates can be optimistic; the separate seed check measures failure without retuning. Monte Carlo variation and the labelled design approximations remain. Material streams use each run’s seed directly, and identity streams use SeedSequence([seed, 1]).

Parity is unchanged: per-text cosine ≥ 0.999 against HF fp32; first hit identical except swaps whose HF score gap is ≤ 0.002. Neither q8 registration nor other gate entries are changed.

Exact values, fallback counts, development counts and source/tool hashes are in [granite-floors.json](granite-floors.json). Reproduce with:

```sh
OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 uv run --frozen --project tools/export_text/granite python tools/export_text/granite/floors.py --spike ../anofox-tabular-text-spike/spike/text/round4/r4b --mapping ../anofox-tabular-text-f/bench/text/catalogue-granite-parity.json --output bench/text/granite-floors.json --gates bench/text/gates.json
```
