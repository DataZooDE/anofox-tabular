# Task 14: fixed-weight selection preparation

Task 15 has now run on Lane E's practice data. See the [current evidence and blockers](text-match-practice.md).
This document preserves the preparation protocol and small-data rehearsal, not final constants.

2026-12-16. Owner decisions supersede task 13's mean/max recommendation and .75 record
coverage rule. **No production weights are selected or frozen in this task.** Lane E's
additional practice data have not been supplied; no search for that branch's fixtures or
access to check/heldout data is needed. The task-13 report remains historical evidence.

## Record contract

Only jointly filled fields count. SQL NULL or whitespace-only on either side excludes
the field from both numerator and weight denominator. Require at least **two** jointly
filled fields; otherwise return `insufficient`, NULL score. Zero is filled. A missing
field contributes neither agreement nor disagreement. There is no coverage option or
coverage threshold. `record_compared_columns` counts usable comparisons and
`record_coverage=compared/requested` is reported independently. Two usable fields out of
ten suffice; appending empty fields cannot change the score or eligibility.

A malformed *filled* field is not missing. The proposed continuation of the strict
validation contract is to return an invalid/ambiguous/unavailable/too_long record status
and NULL if any jointly filled field has that status, preserving every field result.
Insufficient jointly filled support takes precedence. Validated disagreement remains a
usable zero. This avoids silently making an invalid identifier disappear.

Field scores use the fixed constants for their types. Record aggregation normalizes
fixed per-kind aggregation weights over jointly filled usable fields. No dynamic fitting,
user weights, or identity veto is introduced. If differentiated aggregation weights prove
useful on customer development pairs, select and freeze them there. Do not select record
weights from the company-name rehearsal. The research `record()` helper tests missingness
with supplied synthetic constants; it is not product code or a selected record formula.

## Selector contract

[selection.py](../../bench/text/match-v3/selection.py) accepts a JSON feature matrix with
`scope: "development-only"`. Each row has unique `id`, `partition: "dev"`, `cluster`,
`cohort`, binary `label`, `features` keyed by component name, and optional `hard_negative`.
One matrix/search per type. Components are finite similarities in [0,1], label-independent
and precomputed with pinned normalization. Missing/nonfinite components fail closed, not
imputed to zero. Strict invalid/insufficient rows belong in a separate support report,
not an imputed training matrix. Final quality reporting must include them as misses.

The command refuses an input path containing `heldout` before opening or hashing it and
rejects every non-dev row/undeclared manifest. This is a guard, not a way to prove provenance:
the Lane E importer must verify split/cluster metadata before feature calculation. No file
glob or automatic split fallback is permitted. The existing-cache importer checks partition
metadata before accessing feature scores and never emits a check/boundary row.

Fixed preparation protocol:

1. Enumerate nonnegative simplex weights in integer twentieths (step .05), summing to one.
   Up to five components. Include one-component baselines. Max is not a candidate. Uniform
   multi-component sums (plain means) are retained as ablations but **excluded from
   selection**, implementing the owner's “not mean” instruction literally.
2. Five repetitions of three grouped folds, seed 16214. A cluster stays wholly in one fold.
   Deterministic shuffled group assignment is retried up to 1,000 times to ensure each
   prespecified cohort has both classes in every validation fold; otherwise fail closed.
   No row-wise fallback, fold reduction or removal of a difficult cohort. Label balancing
   is fixed before scoring; it never consults component values.
3. Score each fixed formula on each validation fold. No features, normalizers or weights
   are fit inside a fold: the grid consists of constants. Optimize equal-weight macro AUC
   over prespecified cohorts and folds, averaged over repetitions. Existing company cohorts
   are vendors and visible-link aliases; no-link/rename positives are not selection rows.
   Final Lane E cohorts must be declared before its search, never selected by observed score.
4. Compute SE as SD of the five repeat-mean AUCs / sqrt(5). This describes **conditional
   split variability**, not a population confidence interval: repeats reuse the same data.
   CV selection estimates are optimistic after grid search and are not release evidence.
5. Admit a multi-component candidate only if every active component improves the paired
   repeat objective by more than one paired SE versus the best grid restricted to its
   other active components. This is the operational “measurably helps” rule; it is not a
   multiplicity-adjusted significance claim. A redundant feature gets zero, even if its
   inclusion looks attractive in a single fold. A one-component result means no weighted
   combination proved useful; flag it rather than forcing a nonzero useless component.
6. Among admitted candidates within one SE of the best admitted mean, prefer fewer active
   components, then round constants: multiples of .5, then .1, then .05. Remaining ties
   use the declared component order (C, JW, then optional components). Record all grid
   scores, inclusion comparisons, support and exact fold assignments, not just the winner.

The historical Round 8 grouping is retained for this rehearsal: GLEIF connected components
including negative links; vendor source entity conditional on its fixed candidate pool.
It does **not** make vendor target entities unseen across folds. Lane E must provide the
intended entity/record cluster IDs; pair orientations, aliases and augmentations must not
leak between folds. Document whether negative-pair ownership is conditional or both-endpoint
disjoint. If stricter connected grouping makes CV impossible, stop and resolve fixture
construction rather than silently switching to row-wise CV. The existing source-cluster
policy is not proof of unseen-entity generalization.

## Components and final handoff

Initial cached rehearsal uses Granite C and DuckDB 2.0.1 normalized whole-name JW. Candidate
extensions are optional, not pre-approved nonzero weights:

- Symmetric token Monge-Elkan: strip only the frozen terminal legal-form tokens with a
  nonempty core; tokenize using the frozen name normalizer. Compute each token's maximum
  **DuckDB** JW against the other list, average within each direction, then average the two
  directions. This is a component, not a max-based final score. Empty token lists make the
  component unavailable, never perfect. Bound token count to the existing lexical budget.
- Levenshtein or Damerau similarity: `1-distance/max(host_length(a),host_length(b))` using
  the host built-in; nonblank operands only. Both need positive incremental CV evidence;
  do not retain redundant edit features just because they are available.
- Address C and parsed-parts score, with the existing strict unit/sub-building conflict
  rule outside the convex combination. Select address weights on labelled address pairs,
  not company names. Person-name normalization and weights are independent of companies.

The generic selector can consume these precomputed components. Token/edit feature extraction
and record-weight search against Lane E data are **not claimed implemented** by this
preparation; any added extractor gets synthetic tests and host-core parity before selection.
No product classic algorithm is copied. No-link aliases remain report-only under the
unchanged visible-link rule.

When Lane E's path arrives: verify its development partition/provenance and cluster IDs;
fix the candidate component list and cohort objective before computing CV results; compute
features once; run one prespecified search per type; retain ablations/hard negatives;
write exact constants into the rule resource and docs, including a weights hash. Freeze
rules and proposed quality floors by owner commit before the separately authorized fresh
heldout6 exam. Do not use the check partition to choose weights or components. Threshold
calibration and user-specific optimization remain in anofox-similarity.

## Existing-data tooling rehearsal

[task14-rehearsal.json](../../bench/text/match-v3/task14-rehearsal.json) records the full
21-point C/JW grid and fold assignments. Only development rows entered scoring:
423 vendor pairs (103 positives), 72 visible-link GLEIF pairs (eight positives). Cached
cosine values slightly exceeded one on seven pairs, maximum 1.0000001446. The selector
correctly rejected them first. The importer now audits and clips numerical overshoot
≤1e-6 to one; larger deviations fail. The design retains raw cosine and bounds score C
to [0,1]. This correction did not touch task-13 scores or any heldout data.

The tooling rehearsal returns **.80 C + .20 JW**, macro validation-fold AUC .9893.
The best admitted mean was .60 C + .40 JW at .9908, SE .00185; .80/.20 is within that
one-SE band and wins the declared roundness/component-order tie-break. Mean(.50,.50) is
a diagnostic grid row only. This is **not the once-per-type
selection** and must not be copied into product constants: the alias sample is small,
additional features have not been tested, and person/address/customer data are pending.

Hard negatives are explicitly reported. In the existing development population, the fixed
diagnostic tag is negative label plus normalized JW≥.90. There is only **one** such pair:
C=.88996, JW=.90404, weighted rehearsal score about .89278. This does not establish safety
against hard negatives. The synthetic **Deutsche Bank AG / Deutsche Bahn AG** example gives
DuckDB 2.0.1 JW=.975 and Levenshtein distance 2, demonstrating the prefix reward. It is not
an inferred entity label or an evaluated Granite result. With .20 JW weight its JW term
alone is .195; the full score still depends on C. Lane E must include labelled confusable
names/word-order variants and explicit unit/address conflicts; report component scores,
score quantiles, high-score negatives and paired differences for that cohort. Diagnostic
.90 counts are not a calibrated identity threshold. No hard-negative slice changes the
formula or selects a second set of weights.

## Tests and reproduction

Red checkpoint: synthetic selection tests failed because `selection.py` did not exist.
Green: tests exercise exact simplex enumeration, non-dev rejection, cluster isolation,
impossible folds, redundant/complementary components, plain-mean exclusion, one-SE
simplicity, record two-field/empty invariance, invalid-filled status, and range checks.
The cache adapter test puts no score at the check row's index, proving it skips that row
before accessing features. These are research tests, not product tests or a release gate.

```bash
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  pytest -q bench/text/match-v3/test_selection.py bench/text/match-v3/test_spike.py

# MATCH_STAGE points to the existing task13 local cache; no fixture glob.
uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/prepare_selection.py \
  --cache "$MATCH_STAGE/field-pair-scores.json" --output "$MATCH_DEV_MATRIX"
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/selection.py --input "$MATCH_DEV_MATRIX" \
  --components C JW --output bench/text/match-v3/task14-rehearsal.json
```

No model inference, product implementation, benchmark, gate-floor edit or commit in task 14.
The tool reads the old validation cache to filter development metadata; no check feature
is evaluated or used for selection. It never opens a heldout file.
