# Material rule v3 — freeze proposal (pending owner decision)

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

Preserve the heldout7 AUC .95 floors and availability gates. By owner decision,
spelled-out-vs-abbreviation seal negatives are report-only and excluded from
the heldout8 strict-zero slice. All other strict-zero requirements remain unchanged. Retain the report-only treatment of GLEIF aliases/renames/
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
Freeze pending owner decision.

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


## Phase Z review caveats and heldout8 controls

The nested AUC is an in-distribution estimate: spent7 failures informed the grid
before selection. It is not a blind generalization estimate. No folds, candidates or selected parameters have been changed.

The 9162-pair dev parity result did not cover the Unicode/underscore extraction
failures identified in review. Targeted model-free parity now covers the 32 review inputs; a low
dev error alone does not establish extractor equivalence. Alias coverage remains
11/26 audited spellings. Spelled-out seals are not recognized by the strict veto
in general; the owner decided to keep spelled-out names outside the strict veto. None of
the strict-seal rows in v3 (384), spent6 (240), spent7 (240) use spelled-out names;
alias preprocessing would change zero veto results on those slices.

Additional heldout8 controls must include QX-12/QX12, underscore variants,
M12x50/M12 x 50, M20×1,5, umlauts in uppercase words, attached kW/V/bar/Hz,
Viton75/FKM75, uncovered NITRIL/PERBUNAN, shared X5CrNi18-10 or S235JR,
masked C100/H200, AB12/34 versus AB12/56, and uppercase descriptions with
lowercase mm. These are known false-conflict or conflict-suppression shapes,
not new rules. Any shared code suppresses the penalty even when other codes
conflict. See the v4 ideas note for possible future experiments; none is run.

The Python reference itself has an additional Unicode exception: calling
`codes('O-Ring NİTRILE BUTADIENE RUBBER', True)` raises `KeyError` because
case-insensitive matching admits dotted-I while the alias lookup uses `lower()`.
Phase Z reports this reference bug without changing the frozen Python grammar or
expanding the alias map. Extractor equivalence is not claimed for inputs on which
the reference is undefined. The existing strict attribute parser also retains its
own boundary semantics; this phase changes only material-v3 normalization/codes.

Outer-test diagnostics are in `material-z-review-diagnostics.json` and the
per-fold fields of `material-v3-selection.json`. Cross-language support ranges
from 0 to 112 positive pairs, with no negatives; AUC is therefore undefined in
every partition. Repeat 3/fold 0 has no cross-language support. Nonempty
outer-test mean scores range from .8810267773 to .9999999762. Each strict slice
reports its own support and zero rate; absent slices have a null rate, not a
claimed 100%. The full-pool .9279213288 mean is descriptive only.

Expanded component validation also exposed 48 spent7 diameter controls where the
legacy C++ millimetre attribute used an ASCII boundary after `Ø`. Matching the
reference's Unicode boundary removes that extra attribute from `numeric_jaccard`.
This does not change the selected material formula or the reference grammar.

Phase Z final validation is recorded in `bench/text/match-v3/material-z-review.md`. Both lines pass all material components/evidence and unchanged-kind checks, full suites and text-match model suites. Freeze pending owner decision.

### Heldout8 strict-seal scope — owner decision

Spelled-out seal names remain outside the strict veto. Spelled-out-vs-abbreviation seal negatives do not count in the strict-zero slice; they are report-only. The implementation and selected rule are unchanged.
