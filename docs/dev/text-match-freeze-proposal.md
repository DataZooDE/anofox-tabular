# Proposed freeze for #162

Owner decisions of 2026-12-16 govern this proposal. This is a design and development
result, not a shipping claim or a frozen exam gate. No heldout6 data was read.

## What the functions do

`text_match_score(a, b, kind := 'auto', ...)` returns one STRUCT containing score,
status, components and evidence. It does not return a probability. Conflicting
structured evidence in auto mode returns `ambiguous` with a NULL score. Auto may
choose different formulas per row; pin `kind := 'company_name'` for comparable
name scores. Row-constant model/rule metadata belongs in `text_model_status()`.
Both scalar and record comparison land in #162, with canonical `anofox_tab_*`
names and short aliases. Exact signatures, component schemas and errors remain
in [the design](text-models-design.md).

Every fuzzy field uses the same pinned Granite 278M multilingual embedder as
text_embed and mapping. There is no BGE download, registry entry, or BGE test in
the final product. Historical experiments remain historical evidence.

## Final comparison rules

C means Granite cosine clipped to [0,1]. JW is host DuckDB Jaro–Winkler. ME is
symmetric token Monge–Elkan: average each token's best JW against the other list,
then average the two directions. It is not a learned component. The constants
below were selected on development only; no user-specific learning is proposed.
Calibration and decision thresholds belong in anofox-similarity.

| Type | Detection and normalization | Score and veto |
|---|---|---|
| email | Existing local syntax validator; trim, preserve local part, lowercase domain; no DNS | Normalized equality |
| phone | Existing country-aware parser; E.164 plus extension, strict invalid handling | Normalized equality including extension |
| VAT / IBAN | Existing country/syntax/checksum validation; retain country prefix | Normalized equality |
| number | Native exact number or numeric header; excludes identifiers | Exact decimal equality |
| date | Native DATE or unambiguous ISO parse | Exact date equality |
| money | Validated currency and exact decimal amount | Currency and amount equality; no FX |
| identifier | Identifier header or significant leading zeros; retain punctuation/case/zeros | Exact normalized equality; UUID canonical case exception |
| company_name | Legal-form/name evidence or explicit header; reviewed legal normalization | .50 C + .10 JW + .40 ME |
| person_name | Person header or name-shaped words/initials without structured evidence | .70 C + .30 ME |
| address | Postal evidence with country hint; retain unit, house, postcode and sub-building evidence | C; explicit corroborated conflicting attributes → 0. Missing one side is not conflict. Parser unavailable → abstain |
| material_text | Description header or NUMBER/attribute tokens and words | .60 C + .10 JW + .30 ME; contradictory singleton DN, PN, dimension, grade or elastomer values → 0 |
| free_text | Unstructured fallback only, no conflicting structured evidence | C |
| kind (records only) | Explicit `kinds` map or exact normalized header `mtart`, `material_type`, `product_kind` | Different jointly present values → record score 0, evidence `kind_conflict`; equality or missing side does not affect the blend |

No text-only product-kind veto remains. Task 19 was negative. A one-sided closed
role marker (Ersatzteil, spare, Rep.-Satz and the reviewed closed marker class)
is reported as `role_asymmetry` with the side and matched span. It never changes
a scalar score or implies a different product. No Granite role classifier or
residual cosine threshold is shipped for that evidence. Preserve matched markers
through abbreviation/typo alignment; test the eight historical false-asymmetry
examples. Unknown evidence remains unknown.

Native types are authoritative when either side is typed. For text columns,
reuse the shared detector: up to 200 distinct nonblank values from both sides,
deterministic hash/value sampling; structured support .80, lexical support .90
and .10 lead; below 20 observations require unanimity. Overrides win. Decide is
an optional fallback only. Kind header hints select a categorical constraint,
not a fuzzy description. Header names must match exactly after normalization;
never infer kind from differing values or gold metadata.

Records compare jointly filled fields, require at least two, and report compared
count and coverage separately. Missing fields neither reward nor penalize the
score. Fixed aggregation weights are person .50, company .30, address .10 and
.10 per strict field, renormalized over usable jointly filled comparison fields.
Invalid jointly filled fields abstain instead of disappearing. No .75 coverage
rule. KIND is a constraint, not an equality bonus or a weighted field.

Record weight addendum (owner decision, 2026-12-16, before heldout6): `material_text`
fields weigh .50 and `free_text` fields .10 in the record aggregation, with the same
renormalization over usable jointly filled fields.

Precedence (owner decision, 2026-12-16): **insufficient wins**. A record pair needs
two jointly filled non-kind comparison fields; with fewer, the status is
`insufficient` and the score NULL, even when the kinds differ (the kind conflict is
still listed in the evidence). With enough fields, different kinds give score 0,
status `ok` and `kind_conflict` in the evidence. Kind columns do not inflate
comparison count or coverage, so “equal kinds have no effect” holds literally. Preserve the existing flat `record_*`
columns and slim per-field output.

## Development evidence at 0ee60b3

[Reverification JSON](../../bench/text/match-v3/task20/reverification.json) records
input checks and results. Six relevant pair/truth payloads are byte-identical to
the prior runs. No weights were reselected. Prior repeated cluster-grouped CV
estimates remain applicable to those unchanged inputs:

| Type | Prior CV AUC | 95% interval across CV repeats |
|---|---:|---|
| company | .985147 | [.984754, .985540] |
| person | .981388 | [.980901, .981875] |
| address | 1.000000 | [1,1] |
| material | 1.000000 | [1,1] |

These are split-variation intervals, not population confidence or a fresh exam.
Material results concern the original attribute-matching cohort, not proof that
assembly/component identity can be inferred from descriptions.

New data were evaluated with the fixed rules, using 10,000 source-cluster bootstrap
replicates. These descriptive results are not newly selected CV estimates:

| Cohort | Positive / negative | AUC [95% cluster interval] |
|---|---:|---|
| New EN vendor addition | 46 / 138 | .999527 [.998110, 1] |
| Similar-brand/different-business slice, versus all new positives | 46 / 46 | .998582 [.994329, 1] |
| Repaired EN customer pairs | 200 / 675 | .999919 [.999735, 1] |
| Repaired DE customer pairs | 200 / 525 | .999838 [.999547, 1] |

All 1,600 customer pairs now have status ok. All 1,050 populated phones were
independently checked against the exact phone reference and the SQL parser;
no validity disagreements remain. Non-phone field features were reused after
input identity checks. KIND is a new contract: these customer results do not
claim validation of an implemented KIND mechanism.

Combined EN vendor support is 60/186; its fixed-rule AUC is
0.987366 [0.964531, 1.000000]. No weights were retuned.

## Floors proposed for owner approval

Each mandatory AUC cohort needs at least 20 positives and 20 negatives; insufficient
support blocks that verdict, never silently turns it into a pass. Gate the point
AUC and publish family/entity-cluster 95% intervals alongside it.

- AUC ≥ .95: visible-link GLEIF aliases; vendors overall and EN/DE (plus any
  predeclared supported country cohort); person, address, material and records,
  separately EN and DE.
- Records: report every status. Abstentions count as misses. Propose positive
  comparison availability ≥ .95 per language in addition to scored-pair AUC;
  this is a cohort gate, not a per-pair coverage threshold. Threshold precision/
  recall belongs downstream.
- Material attribute negatives: ≥99% score zero for each size/pressure/grade/
  elastomer slice in EN and DE, each with ≥40 negatives.
- Exact contracts: 100% of explicit supported KIND conflicts with at least two jointly filled other fields return score 0 (fewer: insufficient);
  equal/missing KIND values have no score effect. Role evidence has exactly zero
  score effect. Supported address/attribute conflict and missing-side contracts
  must pass all synthetic tests.

Report only: no-visible-link aliases (“not recognisable from the name”), rename
and all-pairs alias diagnostics; cross-language material pairs; text-only
BOM/spare and identical-text/different-MTART cases; independent kind-probe outcome;
mapping quality owned by #165. Do not mix these into a frozen matching floor.

## Proposed heldout6 specification

Lane E generates new entities after the owner commits the gates. Exclude every
entity, source LEI, root, address, material series/family and template in the
current exclusion ledger and all earlier exclusion supplements. Keep an explicit
ledger for the secondary probes too. Shared engineering vocabulary is permitted;
reusing authored families or entities is not. No data or labels are inspected by
the implementation lane before the single authorized exam.

| Cohort | Proposed support |
|---|---|
| Vendors | Per EN/DE: 100 positives, 300 negatives; ≥20/20 per gated country |
| Visible-link GLEIF | 100 positives, 300 negatives; frozen visible-link rule |
| No-link aliases, report only | 60 positives, 180 negatives |
| Person | Per EN/DE: 200 positives, 600 negatives |
| Address | Per EN/DE: 200 positives, 600 negatives; ≥40 explicit different-unit negatives |
| Customer records | Per EN/DE: 200 positives, 600 negatives, including missingness and changed contacts |
| Material text | Per EN/DE: 240 positives, 720 negatives; ≥40 in each attribute-conflict slice |
| Cross-language material, report only | 100 positives per direction; no AUC without negatives |
| KIND contract supplement | Per EN/DE: 40 different-kind, 40 equal-kind, 40 missing-kind pairs; ≥20 families |

Count templates and semantic families beside rows; numeric variations are not
independent support. Include same-name people, family members, same-address
units, Bank/Bahn-style companies, typos, abbreviations and reordered attributes.
KIND supplemental rows need two ordinary jointly filled fields, plus separate
minimum-field edge contracts. Keep MTART truth out of scalar text inputs.

Run once beside HF fp32, save scores incrementally, exclusive start marker,
resume only unfinished work without rescoring finished pairs. No tuning after
seeing results. Report pass/fail for every floor and whether HF also fails.

## C++ red/green plan

1. Red contract tests: STRUCT/NULL/errors/auto ambiguity/native precedence,
   15 phones + 5 dates, mutually exclusive number/identifier, lazy model loading.
2. Extract one shared type detector from SemanticColumnSQL for profiling and
   matching, with parameterized denominator and label set. Optional
   profile_semantic_types fallback must not override validated evidence.
3. Extract/reuse #165 NUMBER normalization and Tversky helpers; do not copy them.
   Tversky remains a shared helper/diagnostic unless the existing mapping formula
   needs it; matching weights above do not acquire a Tversky term.
4. Green the shared scalar scorer with Granite, host DuckDB JW/edit measures,
   fixed ME aggregation, strict validators and conservative address evidence.
   Classic measures must use host implementations, not Python/C++ substitutes.
5. Red then green closed role evidence with unchanged scores, uppercase/reorder/
   abbreviation/typo tests; remove all product-kind text caps and BGE product paths.
6. Red then green KIND bind/override/header detection, exact normalization,
   missing/equal/conflict behavior and conflict precedence. Use trimmed NFC
   categorical values, preserving case/zeros; reject arbitrary STRUCT kinds.
7. Record tests: minimum two jointly filled ordinary fields, invalid statuses,
   renormalized fixed weights, informational coverage, flat output names, no
   collision with mapping, and one shared scalar scoring path.
8. Parity: Granite HF fp32 embedding-component, cosine and composite score max
   absolute error ≤1e-3; classic measures identical to the same host DuckDB on
   normalized operands. DuckDB 2.0.1 is the quality reference; 1.5.6 non-ASCII
   behavior differs and gets compatibility/parity tests against its own built-ins.
9. Build with ninja and at most eight threads; run match C++/SQL tests, Python
   export tests, make check-docs and make check-plugin. Review API, README,
   configuration and skill together before the gate-freeze commit.

**Approved by the owner on 2026-12-16 as proposed** (KIND precedence: insufficient wins).
This commit freezes the rules, weights, vetoes and floors above. The precise
normalization and attribute synonym resources are frozen with the implementation,
by their hash, before heldout6 is run. No further weight search and no text-kind cap.

Review addendum (owner decisions, 2026-12-16, before heldout6; rules and weights unchanged):
- Auto mode, disagreeing text kinds: when neither side carries structured evidence and one side
  is `free_text`, the other side's kind is used. Two different specific text kinds (for example
  company against person) are compared as `free_text` with the evidence `unresolved_text`.
  `ambiguous` is reserved for conflicting structured evidence.
- KIND values compare as text after trimming and NFC, whatever the native column type:
  `10` equals `'10'`, but `'010'` differs from `'10'`.

