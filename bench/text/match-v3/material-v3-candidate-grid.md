# Material v3 preregistration — 2026-12-17

Status: prepared before selection; MUST be committed by the orchestrator before
any candidate evaluation. No selection has run. This file is the experiment
contract; changing it after evaluation requires a new owner-approved experiment.

## Fixed scope

Only explicit/auto material_text scoring changes. Other kinds, record weights,
existing attribute vetoes, host DuckDB JW and the .60 cosine / .10 whole JW /
.30 symmetric token ME weights stay fixed. Existing NFKC casefold of classical
inputs is retained in every candidate (capitalisation is already folded there).
Granite uses original input unless the candidate explicitly selects normalized
input. Evaluate that choice with freshly computed HF fp32 cosines, never with
cosines cached for different text. Do not select different rules per language.

## Grid and order

Cartesian product, in the order listed (128 candidates):

1. Classical normalization: baseline, seal aliases, dimensions, both.
2. Cosine input: original, same normalization as classical plus NFKC casefold.
3. Code extractor: mixed-alphanumeric only, mixed-alphanumeric plus uppercase
   alphabetic model token.
4. Code treatment: none, conflicting-code penalty .10/.20/.30/.40,
   singleton-conflict veto, one-sided-or-conflicting penalty .10/.20.

A penalty is applied once per pair, not per token. Final score clips to [0,1].
A conflict requires nonempty disjoint code sets. The veto requires exactly one
code on each side and unequal codes. One-sided means exactly one set is empty.
The baseline candidate (original cosine, no transformations, no code treatment)
is retained; duplicate candidates retain their original ordering for tie breaks.

Code extraction uses original text before folding. Mixed codes must contain an
ASCII letter and digit, be 3–24 characters, with optional internal hyphens.
Uppercase alphabetic tokens must be 5–12 ASCII letters and occur in text with at
least one lowercase letter. All-uppercase descriptions therefore abstain from
this extra extractor; mixed codes remain eligible. Equal codes never penalize.
Mask complete dimension/grade/pressure/nominal-diameter spans first, including
DN25, PN16, L275mm, BxH tuples, inch fractions, metric lengths and steel grades.
Exclude recognized seal names and unit tokens. Do not use family truth, IDs,
sidecars or a vocabulary learned from labelled pairs as scoring features.

No product-noun mismatch candidate: multilingual noun equivalence is not yet
justified independently of the labelled failure examples. Alphabetic model
coverage and all-uppercase abstention must be reported, including false positives.

Dimension normalization canonicalizes only unambiguous single metric lengths:
L275mm, L 275 mm and 275 mm become 275mm, with exact decimal-string normalization.
Do not conflate diameter, width/height, inch and millimetre evidence or convert
units. Existing strict attribute extraction still sees the full original text.
Seal alias recognition is longest-first, bounded by Unicode word boundaries;
spaces and hyphens are equivalent inside chemical names. Canonical lowercase
abbreviations replace recognized spans in measurement inputs. Missing attributes
on one side never create a strict veto.

## Authored alias scope and sources

Author the alias map independently using public nomenclature tables, then audit
coverage against the spent seal lists (never import those lists as the resource).
Initial scope: EPDM (ethylene propylene diene rubber; Ethylen-Propylen-Dien-
Kautschuk), NBR (nitrile butadiene rubber; Nitrilkautschuk), HNBR (hydrogenated
nitrile butadiene rubber; hydrierter Nitrilkautschuk), FKM (fluorocarbon rubber;
Fluorkautschuk; existing Viton alias), FFKM (perfluoro rubber; Perfluorkautschuk),
VMQ (methyl vinyl silicone rubber; silicone rubber; Silikonkautschuk; Silikon),
FVMQ (fluorosilicone rubber; Fluorsilikonkautschuk). Preserve the distinction
between VMQ and FVMQ, EPDM and EPM, and NBR and HNBR. Preserve existing PTFE
recognition separately: PTFE is not a rubber abbreviation to merge into VMQ.
German surface spellings and trade-name aliases must be labelled as such, not
misrepresented as quotations from either standard.

Public sources inspected before selection:
- ASTM D1418 nomenclature scope and rubber classes:
  https://store.astm.org/d1418-21.html
- Trelleborg O-Rings catalogue, nomenclature table (ISO 1629 / ASTM D1418):
  https://www.trelleborg.com/-/media/tss-media-repository/tss_website/pdf-and-other-literature/catalogs/o_ring_gb_en.pdf
- German chemical names and trade-name descriptions:
  https://www.linnemann-online.com/dichtungen.html

## Selection protocol

Pool v3 0ee60b3, spent6 44c24e0 and spent7 123baaa. Record exact input hashes.
Read spent7 inputs only with git show from the authorized text-e commit.
Union connected family/entity identities across sources before assigning folds;
never split a family/entity across train and test. Report any identity mapping
ambiguity before evaluating. Reuse selection.folds with 5 repeats, 3 folds,
outer seed 16214. For outer repeat r/fold f, inner seed is
16214+1000+r*3+f, again 5x3 folds, using outer training rows only.

Within inner training/evaluation splits, disqualify candidates with any nonzero
score on a labelled strict-conflict slice. Select maximum minimum of mean EN
and DE fold AUC, then macro mean EN/DE AUC, then earliest declared candidate.
Evaluate the selected candidate once on the untouched outer test fold, reporting
all strict-slice zero rates there (never use outer failures to reselect).
Class-unsupported folds are an error, not silently omitted.

Report EN, DE and cross-language (report-only) outer AUC, repeat values, and the
phase-W split interval (mean +/- 2.776445 * sample-SD / sqrt(5)). Report all
strict slices separately, including size, grade, seal, DN and PN. Run the same
inner procedure once over the full pool to fix the final candidate; label its
CV as selection statistics, not nested performance. Store fold assignments,
input/resource hashes, candidate indices and per-candidate inner results.

No automatic floor relaxation. Confirm all other kinds and records without
material are unchanged on each host. Compare against per-host classical
references with existing .001 tolerance. Record cosine-input ablation and code
coverage by language, population, label and strict slice, without fitting to
outer-test diagnostics.

## Amendment 1 (orchestrator, 2026-12-17, before any candidate evaluation)

The fold-feasibility audit (`material-v3-fold-audit.md`) shows that cross-family
negative pairs connect each population into one component, so pair-level
family/entity isolation cannot form folds. Amended rule, chosen because it is the
only option without leakage:

- Assign folds to the family/entity components formed by positive pairs and
  same-family identities only (left and right entity of a positive pair, the
  declared family of each entity, shared identities across sources).
- A pair is evaluated in a training or test split only if both of its endpoint
  components fall in that split. Cross-split pairs are excluded from that split,
  never moved.
- Report per outer fold and per inner fold the number and share of excluded
  pairs by population, language, label and strict slice. Class support (EN and
  DE positives and negatives, and every strict slice that has rows) must still
  hold; otherwise it is an error, as before.
- The final full-pool selection uses all pairs.

Everything else in this preregistration is unchanged.
