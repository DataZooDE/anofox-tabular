# Material rule v3 — owner decision 2026-12-17

The selection follows preregistration 3edc7c7 and amendment 1 (7dbb28a).
All 128 candidates were evaluated without adding grid points. The combined
pool contains 4,608 v3, 2,120 spent6 and 2,434 spent7 material pairs.

## Selected rule

Use seal-alias canonicalization and unambiguous single metric-length normalization
for both Granite and the classical measures. L275mm and 275 mm become 275mm;
exact decimal-string normalization avoids floating-point rounding. Do not merge
diameter, tuple or inch attributes. Preserve NFKC casefolding. Independently
authored aliases and sources are listed in the committed preregistration.

Retain weights .60 cosine / .10 whole-string host JW / .30 symmetric token ME.
Extract mixed alphanumeric model codes and uppercase alphabetic codes according
to the preregistered grammar, after masking dimensions, grades and seal names.
Subtract .10 once when both code sets are nonempty and disjoint, then clip to
[0,1]. Equal codes and a code on only one side do not penalize. No code veto or
product-noun classifier was selected. Expose code_conflict and code_penalty;
material_code_conflict is non-veto evidence. Existing strict attribute vetoes
still see original text. Other kinds, weights and host-JW behavior stay fixed.

## Selection evidence

Positive-pair and same-family identities define 66 components. Every training
and test split excludes pairs whose endpoints straddle that split. The amended
fold audit records exclusions by population, language, label and difficulty for
every outer and inner fold. No cross-split pair is reassigned.

Nested 5x3 outer and 5x3 inner CV, seed 16214 and declared inner seeds:

| Language | Nested AUC | Lower split bound | Upper split bound |
|---|---:|---:|---:|
| EN | 0.9932564137067004 | 0.9921591013548381 | 0.9943537260585626 |
| DE | 0.9941622968462708 | 0.9925951040896983 | 0.9957294896028432 |

Every labelled strict-conflict slice remains at 100% zero. The 192 cross-language
pairs are positive-only; their AUC is undefined and they remain report-only.
Final full-pool inner selection fixes the rule above; those inner statistics
are not presented as nested performance. Reports and per-candidate results are
in bench/text/match-v3/material-v3-selection.{json,md}. HF fp32 vectors were
computed for each distinct original/transformed input rather than reusing a
cosine from a different input string.

## Heldout8 specification proposal

Keep exactly the heldout7 gate definitions, floors and report-only cohorts;
this proposal does not lower any floor or convert an additional cohort to
report-only. Preserve the AUC .95 gates and the existing strict-zero and
availability gates. Retain the report-only treatment of GLEIF aliases/renames/
no-link cases, same-name name-only persons, ambiguous address-unit cases and
surface cohorts already marked report-only by heldout7.

Generate fresh, disjoint entities, material families and seeds. Exclude all
v3 (0ee60b3), spent6 (44c24e0) and spent7 (123baaa) entities, families, seeds,
surface hashes and templates; publish exclusion provenance and immutable hashes
before the blind exam. Do not use any heldout8 text for feature design or selection.

Enrich German material surfaces with uppercase and mixed-case descriptions,
spelled-out seal chemical names, hyphen/space variants, single-length notation
variants and family negatives that change both the product name and series code
while retaining DN/PN/length/grade/seal. Include equal-code, missing-code,
multiple-code and dimension-as-code controls, plus cross-language report-only
pairs. Retain the ordinary EN/DE material and all other-kind/record populations.

## Validation status

Research selection, production integration and both-line validation are complete.
The material v3 rule is ready for the owner’s freeze and blind heldout8 exam.

## Descriptive ablation and alias coverage

Full-pool DE AUC (descriptive, not nested performance): baseline .9746782543;
selected rule .9929798616; same rule with original-input cosine .9892146436.
The selected code extractor reports conflicting codes on 80 positive DE pairs;
these false-positive signals are disclosed in material-v3-ablation.json, along
with support, one-sided evidence and changed-score counts by population/language.

The independently authored alias map covers 11 of the 26 spellings in the spent7
seal list. This post-selection audit did not expand the resource or rerun
selection. material-v3-seal-coverage.json lists all covered and uncovered
spellings. The map is finite; this is not a claim of exhaustive ISO/ASTM synonym
coverage. Regenerating feature vectors after reference refactoring preserved the
complete prediction-matrix checksum.

## Final phase Y validation

Both DuckDB lines pass full and model suites, and all 9162 material pairs pass
SQL/reference parity (max error 2.77241e-7). Both lines also pass all v3/spent6/
spent7 customer records with full and without-company projections. Person (3200),
company (2895) and address (3200) scores are bit-for-bit unchanged from saved
pre-Y outputs on each host. Full/model suites cover the unchanged strict and
free_text paths; no whole-population pre-Y cache exists for those kinds.

Record parity uses explicit kinds and country-normalized phones. Projections run
separately in sequential 512-row batches (threads=8). A prior large record query
also terminated abnormally; this validation does not establish large-query safety.
The previously documented native libpostal concurrent-UNION
limitation is outside this material-only change. Reports do not claim new
header-less record coverage or parallel-parser safety.

See material-v3-validation.json for per-host population counts and errors.
All 28 resource fingerprints verify. Docs: 353 PASS / 0 FAIL / 0 STALE; plugin:
seven skills / zero problems. No gates or report-only cohorts were relaxed.
