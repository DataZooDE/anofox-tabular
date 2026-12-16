# Task 15: Lane E practice selection and proposed heldout6

Task 16 supersedes the zero-Granite person rule and repairs address evidence; it audits
the phone failure and adds MAKT practice. See [current rules and results](text-match-task16.md).
This document preserves the task-15 evidence and historical blockers.

2026-12-16. **Development only. Freeze blocked pending the decisions below.** This note
supersedes the task-14 tooling rehearsal as the weight-selection evidence. It does not
change historical gates or FAIL verdicts. The Lane E data card was read in full; source
commit is `d07a2d53b600a246aba5439fac5f78c40c884714` (PR #167). Source fixtures were read
without modification; allowlisted hashes were checked against their manifest.

The [complete report](../../bench/text/match-v3/task15/task15-results.md) contains baseline
tables, paired cluster intervals, status shares and hard examples. The
[JSON](../../bench/text/match-v3/task15/task15-results.json) includes exact constants and
diagnostics. Separate `*-selection.json` files retain every grid candidate and fold
assignment; `record-inner-selections.json` records the nested field-weight choices.

## Selected constants, not yet frozen

| Type | Selected formula | CV AUC | Conditional split 95% interval |
|---|---|---:|---|
| company_name | **.50 C + .10 JW + .40 ME**; D=0 | .985147 | [.984754,.985540] |
| person_name | **1.00 ME**; C/JW/D=0 | .984791 | [.984394,.985187] |
| address | **1.00 C after the strict-conflict veto**; A/JW=0 | .882376 | [.881745,.883006] |
| Record aggregation | **person=.50, company=.30, address=.10, each strict field=.10** | .999763 | [.999682,.999844] |

C is clipped Granite cosine. JW uses the host DuckDB whole-string implementation. ME is
symmetric token Monge-Elkan with **DuckDB token-pair JW**, frozen name tokenization, and
terminal legal-token stripping for companies only. D is normalized host Damerau distance.
Address A is the previously documented parsed-parts score. The address veto applies to
every candidate; it is not selected away by giving A zero weight. For records, the .10
strict coefficient applies separately to email, phone, VAT and IBAN. Their shared search
parameter avoids four separately tuned weights. The four search-group constants sum to
one; the score divides the sum of **individual available-field** weighted scores by the
sum of those fields' weights. This is not a mean over four group averages.

Every nonzero component of a multi-component selection passed the task-14 paired
one-SE benefit check. Company D was redundant; person C/JW/D and address A/JW did not earn
nonzero weights. Single-component results are explicitly flagged for owner acceptance
instead of forcing an unsupported feature merely to make the formula look like a blend.
Only Granite is used where embeddings are needed; no BGE product path returns.

These are fixed developer-selected constants, not per-user fitting or a probability
calibration API. No additional tuning was performed after inspecting the selected results.
Any rule repair below is a separate development change, requiring new evidence before the
owner freezes constants and floors. No heldout6 file has been opened or hashed.

## Protocol and interpretation

The task-14 .05 simplex, five repeats × three grouped folds, seed 16214, component admission
and one-SE simplicity rules were retained. Plain means and max remain diagnostic baselines,
not admissible selected blends. Company candidates were C/JW/ME/D; person candidates the
same; address candidates C/A/JW with the fixed conflict veto. Components and formulas were
implemented before looking at selection results. Normalization uses the frozen round6
module SHA `7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511`.

Company selection combines 193 visible-link aliases plus **all 774 designated negatives**
with 423 old vendor **development** pairs (103 positives), optimizing equal macro-cohort
AUC. No-link positives (65) are excluded from selection and reported against the same
774 negatives. The frozen visible-link rule was checked unchanged. Existing vendor check
and boundary rows never enter feature calculation or selection. Company CV is macro
cohort/fold AUC; the pooled descriptive AUC .9616 is a different statistic and includes
cross-cohort score comparisons. Both are retained rather than substituted for each other.

GLEIF uses connected LEI components over positive and negative links (335 components;
largest 359 rows). Person/address/customer folds use source customer entity, conditional
on the fixed candidate pool, as task 14 allowed. Fully connecting all customer negatives
would put 1,515/1,600 pairs in one component. Source grouping prevents source variants
crossing folds but **does not imply unseen target entities** or unseen family addresses.
This limitation must remain in any quality claim and in the fixture-owner review of the
fresh exam. Country/language cohorts are the left record's explicit language. They are
not inferred from names. GLEIF has no reliable per-pair language column here, so only the
pooled visible-link alias cohort is proposed as gated; EN/DE alias balance is not claimed.

Record field weights are cross-fitted: each outer validation fold selects person/address
weights using only its training source clusters, with the same repeated grouped grid.
Company weights are selected on the separate GLEIF/vendor data. Record aggregation then
uses the out-of-fold field scores. Final record field constants are the full-development
choices above. Only positive aggregate weights are eligible, preserving the documented
rule that a filled strict field cannot silently acquire zero influence. Reduced-component
diagnostics can abstain if they have no weighted available field; such abstentions receive
zero pairwise credit when measuring component benefit, never a synthetic inference score.

CV intervals are t(4) intervals of the five repeat-mean AUCs: **conditional split variability,
not population uncertainty**. Selecting a grid winner on the same CV still introduces
selection optimism. The report also gives 10,000 paired cluster-bootstrap intervals, seed
625814, for descriptive practice scores; those too are not selection-adjusted. Record
bootstrap scores average five outer out-of-fold predictions, with final-field scores
reported separately. No independent confirmation or ggml parity is claimed.

Historical BGE is available only on the cached vendor pairs. New GLEIF/person/address/
customer BGE is N/A; no unrelated old BGE score or name-only proxy is presented as their
reference. C-only/JW-only/mean/max baselines use identical rows. Address baselines are raw
scores without the conflict veto, deliberately exposing its harm. Record baselines use
the indicated fuzzy-field method plus unchanged strict equality, uniformly aggregating
usable fields; thus comparisons include aggregation changes, not just component ablation.

## What blocks a freeze

**Address parsing:** EN address AUC is .7675 [.7333,.8010], versus raw C-only CV across
languages .9886. The selected strict rule creates false unit conflicts on **95 EN positive
pairs** and one DE positive building-name conflict. Example:
`High Street 159, S1 2HH, Sheffield, GB` is parsed with unit `159`, while its equivalent
`High Street 159, Flat 59, S1 2HH, Sheffield, GB` has unit `flat 59`. The absent unit should
not have become a conflicting house number. A true `Flat 2` versus `Flat 1` negative does
correctly score zero. Preserve that protection; do not lower the EN floor to .76.

**Phone validation and records:** 119/1,600 pairs are invalid under the existing phone
parser. For example, GB `0114 9943060` and `+441219601647` return `invalid_pattern`; DE
`0731 5792531` is valid. The fixture data card promises synthetic phones and formatting,
not that every generated string satisfies the extension's metadata. No validator or
fixture was altered. The 1,481 scored records have excellent discrimination, but **23/400
positive pairs are missed**, all EN. Positive comparison availability is EN .885, DE 1.0,
overall .9425. Record status shares are ok 92.5625%, invalid 7.4375%, insufficient 0%,
ambiguous 0%. EN invalid share is 12.1143%; DE 1.7931%. Do not hide these misses behind
the scored AUC .9996. Kind is explicitly supplied by schema; this is not evidence that
automatic detection has zero ambiguity.

**Support:** vendor EN has only 14 positives/48 negatives; DE has 88/253. The other-language
slice has 1/19. The required 20/20 support rule blocks an EN freeze/verdict; the old pool
cannot supply that missing evidence by relabelling a check split as development. GLEIF
visible links, person EN/DE, address EN/DE, and scored record EN/DE meet 20/20.

**Hard negatives:** the full report exposes component scores. Bank/Bahn's JW is .975 but
the selected company score is .882917, still high and not an identity probability. The
fictitious family-name pair Ingo/Vito Tintzmann scores .833333; the highest family record
scores .849863. Identical-name different-person Mona Müller/Mona Müller scores 1.0 on
name alone. No outside-information identity label can be recovered from identical names;
these negatives remain in evaluation. Unit and family cases must not be hidden in easy
negative averages. No-link companies remain “not recognisable from the name”, report-only.

## Floors proposed to freeze after repair and owner review

| Mandatory cohort | Proposed floor | Current development evidence |
|---|---|---|
| GLEIF visible-link aliases, pooled | AUC ≥.95 | .9694 [.9538,.9841], support met |
| Vendors overall and each EN/DE cohort | AUC ≥.95 | Overall/DE pass; EN support insufficient |
| Person names EN and DE | AUC ≥.95 each | .9870/.9818, support met |
| Address EN and DE | AUC ≥.95 each | EN fails, DE .9976 passes; repair before freezing |
| Scored records EN and DE | AUC ≥.95 each | .9996/.9999 cross-fit descriptive AUC |
| Positive record comparison availability EN/DE | ≥.95 each, **owner approval needed** | EN .885 fails; DE 1.0. Operational abstention loss, not score-threshold recall |
| Every mandatory AUC cohort | ≥20 positives and ≥20 negatives | Insufficient support blocks freeze/verdict |
| Contracts and parity | Exact strict/NULL/missing/conflict cases; Granite/HF errors ≤1e-3; classic measures identical to DuckDB | Future product tests; 2.0.1 quality reference |

The availability proposal replaces the earlier optional penalized-concordance proposal
with an easier-to-interpret aggregate miss budget; **neither is frozen**. It is not a
per-pair coverage ratio: two jointly filled fields still suffice, and empty fields neither
help nor hurt. Threshold precision/recall and calibration remain downstream. No-link,
one-class hard-negative slices and unsupported optional language subdivisions are reported,
not treated as automatic passes. Keep all original floors/verdicts unchanged.

## Proposed heldout6 specification (stays closed)

One fresh, owner-committed blind exam, only after the blockers are resolved and rules,
constants/resources, cohort definitions, gates and implementation are frozen. Suggested size:

- **Customers:** 2,400 observations, 1,800 source entities: 600 entities with two observations
  plus 1,200 singletons, balanced EN/GB and DE/DE. 2,400 paired candidates: 600 positives
  (300 per language), 1,800 negatives. Person-pair gold follows identity; address-pair gold
  follows canonical location independently, so family co-residence changes address gold.
- **Negative challenges:** 60 same-name/different-person, 60 same-building/different-unit,
  60 family-at-one-location, 60 look-alike-company, 360 shared-city and 1,200 easy negatives.
  Keep challenge tags separate from input fields and report each. These negative-only slices
  do not satisfy an AUC denominator; mandatory AUC gates are the prespecified language/type
  cohorts with at least 20 positives and 20 negatives each.
- **Positive/missingness challenges:** independently seeded typos, order swaps, initials,
  abbreviations, transliteration and contact changes; at least 60 observed email changes
  and 60 observed phone changes across languages. Preserve the 30% phone/20% email/60% unit
  missingness regime, including one-sided unit absence. Add a separately labelled contract
  slice for fewer-than-two jointly filled fields, malformed structured values and conflicting
  auto evidence; do not mix deliberately invalid contract cases into a clean-record quality
  denominator after seeing results. Publish both denominators in the freeze.
- **Companies:** ≥200 visible-link alias positives and 600 negatives from fresh source
  LEIs; report ≥80 no-link positives separately against the same negatives. Include authored
  and real source hard negatives without changing the frozen visible-link rule. Gate pooled
  visible links; if the owner additionally requires EN/DE alias floors, obtain separately
  supported development and blind cohorts before freezing them.
- **Vendors:** 600 pairs, 150 positives/450 negatives, with at least 75 positives per EN/DE
  cohort. Fresh business entities and candidate populations. Collect additional **development**
  vendor EN positives first; a sufficiently sized exam cannot retroactively repair selection
  support in this practice run.

The authoritative Lane E `exclusions.csv` contains **6,447 rows**: all 1,100 customer IDs,
1,074 location IDs and **all 4,273 inspected source LEIs**, including unused candidates.
Use the entire union, not only scored endpoints. Exclude canonical person and location
tuples from `customer_entities.csv` even when new IDs are assigned; include co-located
people, observation/case mappings, and legal/other-name surfaces under the fixture owner's
surface policy. Retain source-file SHA, source key, row ordinal and seed provenance.
Never reuse seeds **202612160301, 202612160302, 202612160303**. Vocabulary seed 42 is upstream
provenance, not permission to reuse entities.

The fixture owner must union this ledger with the prior inspected vendor/GLEIF/development
and spent-exam exclusion ledgers, attest entity/surface separation and required support,
and commit a generation/source manifest. Lane B does not open old spent files or the new
exam to verify that attestation. Shared unlabelled vocabulary is allowed; reused canonical
people, locations or LEIs are not. Reserve all newly inspected source candidates for later
exclusion as well. A fresh seed alone is not proof of disjointness.

The one-shot runner needs exclusive start marking, HF fp32 alongside ggml, immutable
incremental component/raw scores, a resumable unfinished-stage ledger, and full status/
support reporting. No tuning/re-runs after reading scores. A genuine bug stops for owner
review. Product auto/record/strict-contract tests and host-version parity precede the exam.

## Owner decisions

1. **Address conflict evidence:** recommend a separate development repair using reliable
   explicit unit/house evidence (and country hints where applicable) before applying a
   veto; retain true apartment conflicts and test absent-unit cases. Alternative: abstain
   on uncertain parsed parts. Do not remove all unit protection or lower the .95 floor.
2. **Phone/record invalidity:** audit fixture intent against parser metadata first. Recommend
   retaining strict invalid status and repairing whichever side is wrong through its owner.
   An alternative is to exclude invalid filled fields if two other comparisons remain, but
   that changes the agreed strict-record contract and requires a separate development run.
3. **Degenerate type sums:** recommend accepting ME-only person names if the final exam
   supports it; no extra component earned weight. Address C-only is not ready because its
   veto is faulty. If a positive Granite weight is mandatory for every fuzzy kind, that
   conflicts with “nonzero only if it helps” on this practice result; choose explicitly.
4. **Freeze scope:** approve the proposed floors/availability metric and fresh-exam sizes
   after repairs and additional EN vendor development support. Keep the exam closed now.

## Execution and audit

Research-only tools are `practice.py`, `analyze_practice.py`, `report_practice.py` in
`bench/text/match-v3/`; no product code changed. Read-only data/model paths are CLI arguments.
Granite vectors and raw features/statuses are cached under the local task staging directory;
only reports, grids and protocol evidence are in the worktree. Threads were bounded to eight;
no throughput or RSS claims. No downloads, commits or uploads.

The feature pass initially stopped on an incorrect PII result-key assumption; the IBAN
path was corrected to the existing dedicated `pii_detect_ibans` validator and cached
embeddings were reused. A subsequent command had an incorrect extension path and failed
before scoring; the correct local build path completed. Neither correction used selection
results, changed a rule/weight, modified a fixture or involved an exam restart.

Reproduce with `MATCH_DATA` pointing to Lane E's `match_dev_v3`, `SPIKE_ROOT` to the spike
checkout's `spike/text`, and `MATCH_STAGE` to a local cache containing sibling `task13/`:

```bash
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  TOKENIZERS_PARALLELISM=false DATAZOO_DISABLE_TELEMETRY=1 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/practice.py --data "$MATCH_DATA" --stage "$MATCH_STAGE" \
  --spike-root "$SPIKE_ROOT" --duckdb build/release/duckdb \
  --extension build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/analyze_practice.py --stage "$MATCH_STAGE" \
  --output bench/text/match-v3/task15
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/report_practice.py --stage "$MATCH_STAGE" \
  --output bench/text/match-v3/task15
```

The analyzer reuses saved type/inner selections to resume; a new protocol must use a fresh
output/stage, not overwrite those caches. Old task-13/task-14 artifacts remain historical.

The four largest selection grids are stored gzip-compressed (`*-selection.json.gz`, `material_text-grid.json.gz`); decompress them with `gunzip -k` before rerunning the report scripts.
