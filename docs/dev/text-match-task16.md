# Task 16: mandatory Granite, evidence repairs and SAP material practice

2026-12-16. Development only, read-only Lane E fixture commit
`c75c71fab077f6d654269c8e21d2db8cb1481f44`. The updated data card was read in full.
No product implementation, source-fixture edit, old gate change or blind exam.
See the [complete report](../../bench/text/match-v3/task16/task16-results.md),
[machine-readable results](../../bench/text/match-v3/task16/task16-results.json), and
[phone audit for lane E](../../bench/text/match-v3/task16/phone-audit.json).

## Constants and cost of mandatory Granite

| Fuzzy kind | Development-selected rule | CV AUC | Selected minus unconstrained optimum |
|---|---|---:|---:|
| company_name | .50 C + .10 JW + .40 ME | .985147 | .000000 |
| person_name | .70 C + .30 ME | .981388 | −.003402 |
| address | C, with repaired explicit-evidence conflict veto | 1.000000 | .000000 |
| material_text | .60 C + .10 JW + .30 ME, with explicit attribute-conflict veto | 1.000000 | .000000 |
| free_text | C, unchanged | Not re-evaluated | No alternative search |

C is clipped Granite cosine; ME is symmetric token Monge-Elkan using host DuckDB JW.
Whole-string JW and ME use the same task-15 normalization. Material N (shared NUMBER plus
typed attributes) earned **zero scalar weight**; its strict conflict evidence still acts
before the weighted sum. Address parts and whole-string JW earned zero weight. There is
no max or plain-mean final blend. Constants are selected on development and **not frozen**.

All fuzzy searches require C≥.05. If the best admitted C≥.10 mean is within one SE of the
best C≥.05 mean, use the .10 feasible set before one-SE simplification. That condition
holds for all four searches. All selected C weights happen to exceed .10. C alone is
exempt from the component-benefit check by the binding owner decision; other nonzero
components must still help. Person's paired split interval for the −.003402 cost is
[−.003655,−.003149]. This is a real measured cost, not a claim that C helped person names.
The report separates optimum-only constraint cost from one-SE simplification cost.

The .05 grid, five repeats × three grouped folds, seed 16214, cohort macro AUC and roundness
tie-breaking are unchanged. Company/person reuse their complete task-15 CV grids; address
and material use new grids. No check or cross-language row selects weights. Split intervals
are conditional repeat variability; cluster intervals are descriptive, not selection-adjusted.
Perfect practice AUC is not a promise of perfect unseen-family behavior. Raw C/JW/mean/max
and rule-aware C baselines are in the report. BGE is available only for the historical
vendor subset documented in task 15, never fabricated for the new material pairs.

## Address repair

The former veto trusted raw libpostal labels and mistook a trailing house number for a
unit. The research comparison now extracts evidence independently from the visible text:

- Country hints come from a visible GB/DE suffix; libpostal receives that hint. No gold
  registry or sidecar address tuple is a feature.
- Unit evidence requires a unit marker (`Flat`, `Apt`, `Apartment`, `Unit`, `Wohnung`,
  `Whg`, `Suite`) and an identifier. A bare house number is never unit evidence.
- House evidence requires a recognizable street designator and a leading/trailing number
  in the street segment. Supported postcode patterns use the visible country. Level,
  entrance and staircase conflicts likewise require explicit markers.
- Only two explicit differing values of the same supported attribute veto. A value absent
  on either side does not conflict. Parsed strict labels without this evidence are removed
  from parts scoring; arbitrary parsed building names no longer trigger a veto. Other
  parser parts remain diagnostics. This is a conservative evidence grammar, not a claim
  to parse every international address.

All 96 former false positive-pair vetoes disappear (95 EN units, one DE building name).
All **25 true different-apartment pairs still score zero**. EN and DE address AUC are 1.0
on practice. Synthetic tests cover `High Street 159` with no unit versus the same address
with `Flat 59`, explicit `Flat 59` versus `Flat 60`, and German house/unit evidence.
The absence of a unit cannot establish sameness of apartments; it simply does not prove a
contradiction. Unsupported/uncertain evidence must not become a hidden identity assertion.

Implementation should extend the shared postal helper rather than copy this research
parser. Keep the existing unavailable-parser abstention. The conservative GB/DE evidence
grammar and handling of other countries need owner approval before freezing product behavior.

## Phone audit and requested lane E repair

Audited **all 1,050 nonempty observations**, including every endpoint of the 23 missed
positive pairs, against **phonenumbers 9.0.43**, the exact metadata version in the extension.
There are **zero validity mismatches**: GB has 408 valid and 102 invalid observations; DE
has 540 valid and none invalid. Converting to E.164 and parsing without a region preserves
reference validity. The comparison path uses each endpoint's correct country; neither
region selection nor national/E.164 conversion explains the failures.

The generator's `city_phone` (`tools/text_fixtures/dev_v3_macros.sql`, lines 76–78) appends
unrestricted random subscriber digits to an area prefix. `customers_dev_v3.sql` formats
the result and can generate a changed phone, but does not intentionally create invalid
phone challenges. Its checks exercise E.164/national **shape**, not reference validity.
These are ordinary synthetic contacts with invalid generated prefixes/subscriber ranges:
**a fixture validity defect, not evidence for weakening the parser**.

Request lane E to rejection-sample valid fixed-line numbers with the pinned reference
metadata (or use documented valid subscriber ranges), for both canonical and changed
phones; render formats through that reference. Preserve entity sharing, independent
contact-change flags, missingness quotas and every non-phone field. Update the practice
commit, manifest and data card. Do not patch this lane's source copy. The audit JSON lists
all 102 invalid observation IDs/values and the 23 affected positive pair IDs for the handoff.

Recommendation: **keep strict invalid handling**. Alternatives are (a) intentionally
declare these invalid-phone cases and accept their record abstentions, or (b) explicitly
change records to skip invalid filled fields if two other comparisons remain. Both change
the quality population/contract and require owner approval; neither is needed to fix a
parser/region defect, because none was found.

Record aggregation constants remain task 15's .50 person/.30 company/.10 address/.10 per
strict field. Applied to the newly selected fuzzy rules, descriptive scored AUC is .999863
overall, .999905 EN and .999834 DE. This is **not new nested record CV** or a new aggregation
selection. Statuses remain 1,481 ok and 119 invalid, including 23 EN missed positives; no
insufficient or ambiguous cases occur under explicit kinds in this population. Rerun the
record development evaluation after lane E repairs the intended-valid phone inputs.

## SAP MAKT material rule

The feature input is only the actual short text, never MATNR, MARA type labels, typed
attribute sidecars, family IDs, BOM edges, difficulty or gold. All same-language short pairs
are used (480 positives/1,728 negatives per EN and DE). The 192 cross-language positives
are report-only. Repeated language/perturbation rows group by source MATNR, conditional on
the fixed candidate pool, matching the earlier material gold-key convention. This does
not establish unseen-target-MATNR CV; fresh heldout6 keys/families remain essential.

N reuses the existing frozen NUMBER tokens and adds explicit attributes for DN, PN, mm
dimensions/tuples, diameter, steel grades (including 1.4301/1.4571), rubber family/hardness,
power, pole/blade counts and efficiency. Only a singleton attribute on both sides with
different values establishes a conflict. Missing or multi-valued evidence does not.
Any such explicit conflict returns score zero before the fixed weighted sum; otherwise
use .60 C+.10 JW+.30 ME. Generic order quantities are not dimensions. No numeric sidecar
or BOM relationship is consulted by the scorer.

All 192 negatives per kind/language that differ only in **size, pressure, grade or rubber**
score zero. Their exact-conflict contract is stronger than an arbitrary learned cutoff.
ME/JW/C distinguish the remaining cases; N's soft agreement adds no measured gain after
the veto and therefore gets zero weight. Same-language CV AUC is 1.0 in both cohorts;
pooled-language descriptive AUC is .999965. The full report includes each hard-kind score
distribution, same-language AUC against all 480 positives, all positive perturbations,
separation margins and highest-scored examples. Reused positives across hard slices are
not independent additional evidence.

**Limits requiring explicit interpretation:**

- DE spare-module versus finished-pump scores reach **.916151**, and DE BOM parent/component
  reaches .855231. They rank below positives within language here, but are not calibrated
  low identity probabilities. No global identity threshold is proposed. If these must also
  receive hard zeros, add a separately approved **text-only product-kind conflict** rule
  and test it; never use gold BOM/MARA type labels as an inference shortcut.
- The practice card explicitly declares FKM75/Viton75 equivalence in its fictitious
  families. This run uses that **profile-scoped** alias before NUMBER extraction. It is
  not a universal engineering-substitution claim. Recommendation for a generic product
  default: unapproved brand names are unknown evidence, not automatically equivalent or
  contradictory; alternatively expose an approved domain rule profile. Decide and verify
  that policy before shipping/freeze.
- Cross-language pair scores have mean .935573, 95% cluster CI [.929954,.941430], n=192.
  There are **zero negatives**, so AUC is undefined; do not manufacture a cross-language
  floor or claim negative discrimination from that cohort.

## Mapping diagnostic, separate from pair selection

All 800 requests were also evaluated with the **unchanged Lane F rule**: Granite cosine
+ .75 Tversky with catalogue-only penalty .25, full-catalogue scoring and max over each
key's **available projected descriptions**. Full bilingual MAKT was not substituted. No
reranker, top-50 prefilter, parameter selection or #165 floor change was introduced.

| Direction | n | C-only top-1 | Fixed mapping top-1 | Cosine recall@50 |
|---|---:|---:|---:|---:|
| DE→DE | 300 | .7300 | .9167 | .9967 |
| EN→EN | 300 | .7900 | .9400 | 1.0000 |
| DE→EN, report only | 100 | .5800 | .7900 | .9800 |
| EN→DE, report only | 100 | .2200 | .5900 | .8100 |

The report contains cluster intervals. All requests are matched, so there is no evidence
about no-match rejection or precision. Mapping outcomes did not select comparison weights.
Any new SAP mapping floor belongs with lane F/owner, separately from the scalar-pair gate.
Do not silently migrate the new attribute veto into catalogue mapping.

## Floors proposal and vendor development request

Retain mandatory pair AUC ≥.95 for visible-link companies, vendors overall/EN/DE, and
person/address EN/DE. Add **material pair AUC ≥.95 per EN/DE**. Every mandatory AUC cohort
needs **≥20 positives and ≥20 negatives**; unsupported cohorts block a freeze/verdict.
Current material cohorts exceed that support. Cross-language material cohorts remain
report-only. No-link company rules and historical floors/verdicts remain unchanged.

Add synthetic exact-conflict contracts (100%): unequal supported unit/house/attribute
evidence yields zero; one-sided absent unit/attribute does not veto; malformed/missing
structured values keep their statuses. For the material contradiction slices, propose
**≥99% score zero**, with ≥40 negatives per language and each of size/pressure/grade/rubber.
That is an explicit contradiction test, not a calibrated identity threshold. Hard-slice
AUCs may be reported against the common positive cohort; one-class slices alone have no AUC.

Keep the proposed scored-record AUC ≥.95 per EN/DE. The **aggregate positive comparison
availability ≥.95** proposal still requires owner approval and currently fails EN (.885)
until the intended-valid phone fixture is repaired; it is not a return of the .75 per-pair
coverage rule. At least two jointly filled fields still suffice. Host-core exact parity
and Granite/HF component/cosine/final-score ≤1e-3 remain implementation gates.

**EN vendors needed:** current 14 positives/48 negatives. The bare minimum addition is
**6 positives from 6 fresh entities**. Recommendation: **46 positives +138 negatives**,
bringing EN to 60 positives/186 negatives (246 pairs), including legal-form, word-order
and Bank/Bahn-style confusions. Group variants by source entity and reserve all inspected
sources in the exclusion ledger. Do not borrow the check partition to fill the gap.

Mapping remains diagnostic in this Lane B proposal. If the owner wants a separate new
SAP mapping gate, discuss ≥.90 same-language top-1 with lane F using its own protocol and
support/uncertainty analysis; this is **not a change to any existing mapping floor**.

## Heldout6 additions and exclusions

Keep the task-15 customer/company/vendor size proposal and one-shot procedure, but do not
open the exam before the source repair, support and rule resources are approved/committed.
Add a fresh SAP-style material section:

- At least 1,200 fresh material identities with new authored product-family instances,
  ≤40-character canonical/variant MAKT texts, leading-zero MATNRs, SAP-shaped provenance
  and BOM truth. Use new family/series names, not renamed IDs for practice identities.
- Per EN and DE: 300 positive and 900 negative pairs. Negatives: 150 each of size, pressure,
  grade and rubber contradictions; 100 actual BOM parent/component; 100 spare/finished;
  100 easy. Repeated MATNRs/negative relations across language versions remain clustered.
  Use the common positive pool for hard-slice AUC diagnostics, not invented positive labels.
- 200 cross-language positive pairs, report-only; AUC still undefined unless the owner
  separately specifies fresh cross-language negatives before the freeze.
- If lane F/owner includes mapping: 800 new requests, 300 DE→DE, 300 EN→EN, 100 each cross
  direction, against a frozen projected catalogue. Reserve new template families, keep
  exact target-language availability, and do not claim no-match behavior without a separate
  no-match cohort. Freeze the mapping evaluator independently of pair-weight selection.

The authoritative exclusion ledger is now **8,512 entries**: 1,100 people, 1,074 locations,
4,273 inspected source LEIs, **all 2,050 MATNRs**, and **all 15 authored material text families**
(nine product instances, six request templates). Exclude all of them, including unused
catalogue candidates, plus prior inspected/spent-development exclusion ledgers. Canonical
person/location tuples, complete material identity (series + product kind + specification),
observed/long/request surfaces and template-family identity matter even if IDs change.
Generic engineering vocabulary/corruption operators may be shared; authored instances may not.
Do not reuse seeds 202612160301/302/303 or 202612170401/402/403. Preserve source hashes,
row ordinals and key provenance. Fixture owner attests separation; Lane B does not open
old spent or fresh blind payloads to inspect it. Commit the expanded gate, then obtain a
separate exam go, exclusive marker and incremental resumable HF/ggml score ledger.

## Remaining owner decisions

1. **Approve lane E phone validity repair and vendor size.** Recommend pinned-reference
   valid phones and the 46-positive/138-negative vendor addition. No parser relaxation.
2. **Approve conservative address evidence.** Recommend the explicit-evidence veto and
   missing-unit behavior; retain parser-unavailable abstention and document GB/DE scope.
3. **Material profile and semantic conflicts.** Recommend unknown handling for undeclared
   brands, explicit scoped aliases only, and keep BOM/spare scores diagnostic unless a
   text-only product-kind veto is separately approved. Their high scores must stay visible.
4. **Approve floors and exam scope after repaired-data verification.** Mandatory C is already
   binding; its measured person-name cost is reported, not offered as a reason to remove C.
   Keep mapping ownership with lane F and decide the positive-record availability gate.

## Audit and reproduction

Research tools: `rules16.py`, `select16.py`, `practice16.py`, `analyze16.py`, `report16.py`,
`audit_phones.py` under `bench/text/match-v3/`. Seven new synthetic tests went red before
the rule module existed and green after implementation; 30 research tests pass overall.
The existing postal research helper gained an optional country argument; no product code
changed. Python ran through uv, at most eight threads, with local pinned model assets.

Material features were finalized to reuse shared NUMBER tokens before selection; cached
embeddings were reused. Analysis resumed after a NumPy integer serialization correction;
the report renderer had a quoting correction. Neither changed a score, rule or threshold
in response to results. An initial broad search incidentally matched old heldout-named
SQL check scripts; no heldout payload was opened, hashed, scored or used in this work.

Set `MATCH_DATA` to Lane E's read-only practice directory, `MATCH_STAGE` to a new task16
cache beside task15, and `SPIKE_ROOT` to the spike checkout's `spike/text`:

```bash
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 DATAZOO_DISABLE_TELEMETRY=1 \
  uv run --offline --frozen --project python python bench/text/match-v3/audit_phones.py \
  --data "$MATCH_DATA" --duckdb build/release/duckdb \
  --extension build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension \
  --output bench/text/match-v3/task16/phone-audit.json
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 TOKENIZERS_PARALLELISM=false \
  DATAZOO_DISABLE_TELEMETRY=1 uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/practice16.py --data "$MATCH_DATA" --stage "$MATCH_STAGE" \
  --spike-root "$SPIKE_ROOT" --duckdb build/release/duckdb \
  --extension build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/analyze16.py --stage "$MATCH_STAGE" --output bench/text/match-v3/task16
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/report16.py --stage "$MATCH_STAGE" --output bench/text/match-v3/task16
```

No commits, uploads or throughput benchmark. Source data remain unchanged and new floors
remain proposals; old reports are historical, not rewritten to the new rule.
