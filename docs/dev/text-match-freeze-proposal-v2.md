# Typed text matching v2 — owner freeze proposal

Status: **proposal, not approved or frozen**. Heldout6 is spent development data. No heldout7 inputs have been read. No weights or acceptance floors are changed by this document. Independent SQL parity passes on all 8840 v3 scalar pairs, 6760 spent6 scalar pairs and 1600 explicit spent6 records. Complete cross-version validation is recorded in the commit plan.

## Rule changes

- Material vetoes add L-prefixed lengths, explicit millimetres, diameter symbols, inch fractions and width × height dimensions. Seals include EPDM, NBR, FKM/Viton, PTFE, VMQ/silicone/Silikon, HNBR and FFKM, with German chemical names. Only singleton attributes stated on both sides can conflict; absence and multiple values abstain. No implicit unit conversion is introduced.
- Address units include short bare numbers after the house/street segment and labelled Flat/Apt/Unit/Whg/App/OG/EG forms. Street, house and postcode must corroborate before a unit veto. House-first English formatting and St./Street normalize for this check; OG prefix/suffix and bare EG normalize as floors. Bare five-digit values are excluded to avoid mistaking German postcodes for units. Existing parser-availability behavior is unchanged.
- Edge g: fewer than two usable ordinary fields yields insufficient before other record status decisions. Invalid-column counts remain reported, including invalid phones that abstain. KIND remains excluded from the ordinary eligibility count.

## Combined-development evidence

The [reproducible analysis](../../bench/text/match-v3/combined_dev_v2.py) combines dev v3 and spent heldout6. It reuses original cached HF C/JW/ME components and recomputes attribute/address vetoes from text; records use frozen field weights and corrected v3 phones with pinned phonenumbers 9.0.43. It does not tune weights or consult labels while scoring. Five repeats of three cluster-grouped folds use seed 16214, as before; combined populations require newly generated assignments. Tiny or single-class language strata are explicitly undefined, with no row-level fallback. No language is inferred for GLEIF rows lacking language metadata.

The following CV values use the **proposed** eligible population below, not an already-approved change. All-population results, support, split intervals, fold hashes, report-only groups and provenance are in [combined-dev-v2.json](../../bench/text/match-v3/combined-dev-v2.json).

| Type | Language | N | CV mean AUC |
|---|---|---:|---:|
| address | all | 3200 | 0.9939678912525309 |
| address | DE | 1525 | 0.9986232748867732 |
| address | EN | 1675 | 0.9893556285199032 |
| company_name | all | 702 | 0.888340835276832 |
| company_name | EN | 310 | 0.8404679851738676 |
| company_name | unknown | 392 | 0.9389171087378785 |
| material_text | all | 6336 | 0.9956925518453673 |
| material_text | DE | 3168 | 0.9955704065674678 |
| material_text | EN | 3168 | 0.9954218110076081 |
| person_name | all | 2926 | 0.9998738223249551 |
| person_name | DE | 1356 | 0.999777489856893 |
| person_name | EN | 1570 | 0.9999932794476241 |
| records | all | 3200 | 0.9996685800750015 |
| records | DE | 1525 | 0.9996602071213658 |
| records | EN | 1675 | 0.9997061890335852 |
| vendor | all | 1223 | undefined |
| vendor | CS | 8 | undefined |
| vendor | DE | 741 | 0.9649566435373547 |
| vendor | EN | 462 | 0.92348296907612 |
| vendor | IT | 6 | undefined |
| vendor | PL | 6 | undefined |

Vendor similar_root uses all vendor positives plus only similar_root negatives, reported separately:
- all: whole-file AUC 0.7755280528052805, CV undefined, n=503.
- EN: whole-file AUC 0.7375438596491228, CV 0.7372544208871445, n=214.
- DE: whole-file AUC 0.8077127659574468, CV 0.8079693052235596, n=288.

Company and EN vendor results remain below .95 even after the proposed exclusions. This proposal does **not** make them report-only or reduce their floors. No clear-gain weight-selection experiment was performed; all original weights remain unchanged. SQL parity is recorded separately in the dev-parity, spent6-parity and spent6-records-parity reports. Passing implementation parity does not establish readiness for blind acceptance.

Intentional reference score-change counts: v3 material 7, address 0; spent6 material 480, address 84, records 84. Person/company/vendor scores are unchanged. SQL parity confirms these changes; record parity uses per-customer country hints for phones, as in the reference.

## Proposed report-only cohorts — owner approval required

1. Same-name/different-person pairs in **name-only** person cohorts: identity is not recoverable from the compared name. Retain the cases, labels, support and AUC in a report-only slice. Their customer-record counterparts remain gated. Do not blanket-exclude all name collisions or hard negatives.
2. GLEIF PREVIOUS_LEGAL_NAME rename cases: historical identity can require relationship provenance absent from the compared names. Retain a separate rename report, including actual visible-link class. Preserve the existing no-visible-link report-only treatment used by dev v3. Do not exclude ordinary vendor similar_root negatives.

Every other gated cohort retains AUC ≥ .95. Existing strict-attribute zero-score, availability, KIND and a–h exact-contract requirements remain unchanged; this proposal does not silently waive an unsatisfied attribute-family or role-evidence check. Obtain owner approval before modifying frozen manifests or gate classification.

## Proposed heldout7 specification

Use the heldout6 schemas and generation/provenance requirements from data commit 44c24e0, with split heldout7 and fresh disjoint entities, source names, material families, templates and seeds. The generation lane must remain blind to scores and models; truth and relationship sidecars never enter compared input. Exclude both v3 and spent6 entities/families and surface hashes. Publish a manifest and disjointness audit before scoring.

Preserve eligible-cohort support per language: vendors 100 positives/300 negatives; person, address and customer records each 200/600; materials 240/720. Preserve GLEIF visible-link 100/300 and existing no-link report-only 60/180; approved rename/name-only exclusions must be recorded separately and eligible support replenished, not quietly reduced. GLEIF language coverage follows actual sources, not invented EN/DE tags. Vendor EN/DE/overall are gated; country slices remain report-only. Preserve the 100 positive-only cross-language material pairs per direction as report-only, without invented AUC.

Keep KIND equal/different/missing cases (40 per group per language) and all eight edge contracts (10 each per language), with ordinary fields separated and usable-field eligibility verified. Maintain cluster-aware intervals and report positive availability alongside AUC. National phone fixtures must independently validate with their country hints; include explicit and header-less record reports.

Enrich the attribute/unit surfaces without score-guided selection: L200mm/200 mm, diameter symbols, inch fractions, B×H with whitespace/decimal variants; all listed seal names and German aliases; absent-one-side and ambiguous multi-valued controls. Address cases should mix bare units, Flat/Apt/Unit/Whg/App, floor prefix/suffix OG and EG, English house-first/house-last forms, and St./Street. Add matching-unit controls, missing-unit controls, different-street/house/postcode controls, and bare German postcode controls. Test English parser and explicit-evidence paths; document parser-unavailable behavior. Report support by surface family rather than treating numeric substitutions as independent semantic families.

Freeze the implementation, rule/resource hashes, approved eligibility specification and unchanged floors **before** the independent heldout7 lane produces the blind exam. Run one authorized exam; retain all failures and abstentions. Further remediation belongs to another development/freeze cycle. Do not declare the freeze ready until U6 evidence is reviewed.

## Owner decisions (2026-12-17)

- Both proposed report-only cohorts are approved for heldout7: same-name/different-person pairs in
  name-only person cohorts, and GLEIF PREVIOUS_LEGAL_NAME renames. Eligible support is replenished,
  not reduced.
- Company and vendor names: develop a company-specific rule on the development data
  (position-independent legal form, a distinctive word on one side only lowering the score). It is
  frozen only if the cross-validated AUC clearly reaches .95; otherwise the owner is asked again. All
  other floors stay at .95.
- Phase V result (company-v-cv.md): the company rule reaches the vendor gates with margin (nested CV:
  all .979, EN .993, DE .976, every lower split ≥ .974) but not GLEIF trading names (all .910,
  EN .781 with 10 positives). Owner decision: the company rule goes in for `company_name`, and the
  GLEIF alias cohort becomes report-only in heldout7, like renames and no-link aliases. Vendor names
  overall, EN and DE stay gated at AUC ≥ .95.

## Phase W selected company rule (validated)

Full-development inner selection used the unchanged phase V objective, 5×3
cluster folds with seed 16214, the .05 weight grid and penalties [.1,.2,.3,.4].
The selected score is clip(.15 cosine + .80 core_monge_elkan + .05 legal_jaccard
− distinctive_penalty, 0, 1). Penalty is .10 per unmatched distinctive token,
capped at .60; a token is unmatched when its best opposite-core JW is below .90.
Frozen generic words and legal forms do not incur that penalty.
Legal forms are extracted position-independently using the frozen resource.
Jaccard is .5 if either form set is missing. A legal_conflict is evidence only.
Core ME excludes legal forms; an exact initialism match sets the core component
to one and removes the unmatched-token penalty. Granite remains a component.

The full-data selection statistics are training statistics, not new performance.
Reported performance remains the phase V nested estimate:

| Population | Nested AUC | Lower split |
|---|---:|---:|
| company_all | 0.910134 | 0.896080 |
| company_EN | 0.781029 | 0.687477 |
| vendor_all | 0.979255 | 0.978113 |
| vendor_EN | 0.993395 | 0.992274 |
| vendor_DE | 0.975928 | 0.974257 |

| Heldout7 cohort | Gate |
|---|---|
| Vendors overall, EN, DE | AUC ≥ .95 |
| GLEIF aliases, including renames and no-link aliases | Report-only (owner approved) |
| Name-only same-name/different-person | Report-only (owner approved) |
| Other person, address, material, customer-record cohorts | Existing AUC ≥ .95 floors retained |
| Strict attribute, availability, KIND and edge contracts | Existing requirements retained |

Phase W validation is complete. V3 scalar parity covers 8,840 pairs (max |Δ|
3.55e-7) plus 423 supplementary vendor pairs (7.34e-8). Spent6 covers all 6,760
scalar pairs (3.75e-7). No pair exceeds .001. The new company rule changes
1,032 v3 company scores and 416 supplementary vendor scores; spent6 changes
640 company and 771 vendor scores. Person, address and material reference
scores are unchanged from phase U.

Customer-record parity covers 1,600 pairs per population, each with and without
company fields. Company fields change 215 v3 and 233 spent6 record scores;
without-company reference scores are unchanged. Maximum SQL/reference error is
2.87e-7. The record check uses explicit kinds and the customer country context
for phones, as in the original HF reference; it does not claim header-less parity.
See `bench/text/match-v3/dev-parity.{json,md}`, `spent6-parity.{json,md}` and
`company-w-records-parity.{json,md}` for the complete results.

Both Ninja release builds and full suites pass: DuckDB 2.0.1 has 38,515 assertions
in 497 cases (94 gated skips); 1.5.6 has 34,420 assertions in 457 cases (104 skips).
The model-enabled text_match suite passes 418 assertions in 27 cases on each
line, with the postal gate checked separately (6 assertions per line).
Documentation checks pass 353 snippets with zero failures/stale entries;
plugin checks pass all seven skills. V3 throughput is 39.889 pairs/s during
concurrent validation; this is not a controlled comparison with the historical
9.35 pairs/s baseline.

All 26 resource fingerprints are frozen in `frozen-resources.json`, aggregate
SHA-256 `4846768aa48e1bbfeeecf543d5edc57cd35ab6046aab523b8a805277bebc2666`.
The implementation and parameters are ready for owner review before the blind
heldout7 lane; no blind heldout7 data were read.

## v2.1 owner decisions 2026-12-17


Company matching clips cosine to [0,1] and uses .10 cosine + .85 core
Monge–Elkan + .05 legal Jaccard, minus the unchanged distinctive-token penalty.
Exact initialisms also use all non-legal words (IBM and AIG). Connective tokens
stay in the core unless part of a recognized multi-token legal form; empty cores
fall back to the full expanded name. Missing company results expose the same
13 component keys. Auto detection recognizes trailing legal forms only.

Apartment/unit and floor evidence are separate and only contradict attributes
present on both sides, with matching street, house and postcode required.
Inch evidence preserves mixed fractions and normalized double-prime markers;
decimal spellings 1.0, 1,0 and 1 compare equally without floating-point rounding.

The owner approved adopting the unchanged selection procedure’s output. Weights
change from .15/.80/.05 to .10/.85/.05; penalty .10 and cap .60 remain.
The grid, 5×3 cluster folds, seed 16214 and selection objective are unchanged.
The change follows the approved initialism, connective and cosine corrections;
full-development selection statistics remain distinct from nested performance.

| Population | Previous nested AUC | New nested AUC | New lower split |
|---|---:|---:|---:|
| company_all | 0.9101338743107119 | 0.9009651395979409 | 0.8905589177822325 |
| company_EN | 0.7810285576693475 | 0.7932883269899661 | 0.6998981706053053 |
| vendor_all | 0.9792546419348188 | 0.97868531227458 | 0.9765687465014538 |
| vendor_EN | 0.9933948766534468 | 0.9927050264979478 | 0.9904792888406533 |
| vendor_DE | 0.9759279810625212 | 0.9755453585037328 | 0.9731270100372756 |

Scalar changes against Phase W: v3 company 806; spent6 company 566 and vendor
771. Person/address/material scores are unchanged on these populations. See
`bench/text/match-v3/phase-x-changes.json` and `phase-x-cv-comparison.md` for
counts and the full combined-CV before/after table. The comparison explicitly
labels the earlier combined-report baseline, which predates the company rule.

The v2.1 resource manifest contains 26 verified fingerprints, aggregate SHA-256
`9c9aa8109062ec0cbcc2599116123270566e2e8561964a99e1d5a92b077e4dc0`.
The heldout7 gate and report-only cohort decisions are unchanged.

Jaro–Winkler components and the inner measure of Monge–Elkan come from the
host DuckDB. Scores for non-ASCII text can differ slightly between supported
DuckDB lines. The weights and normalization rules are the same on both lines;
parity compares against classical reference components recomputed on that host.

Measured on 16,023 v3 and spent6 scalar pairs (including 423 supplementary
vendor pairs), comparing DuckDB 2.0.1 with 1.5.6:

| Kind | Pairs | Different (> 1e-6) | Max score delta | Mean score delta |
|---|---:|---:|---:|---:|
| address | 3200 | 0 | 0 | 0 |
| company_name | 2895 | 206 | 0.0740537969 | 0.0003228694074 |
| material_text | 6728 | 353 | 0.01702517789 | 7.26482589e-05 |
| person_name | 3200 | 427 | 0.05069444444 | 0.0006234123226 |

Means include unchanged pairs. Differences are usually small, but the measured
maximum is 0.074054 for company names. These are cross-host differences, not
SQL/reference errors: each host is checked against its own classical primitives
with the unchanged 0.001 parity tolerance. Exact unequal counts (including
floating-point noise) and per-population breakdowns are recorded in
`bench/text/match-v3/host-score-differences.json`.
