# Heldout6: blind text matching exam

Exam-only data for #162. Do not expose these inputs, labels, source names or hashes
to the implementation lane before the single authorized exam. No model was run
in constructing these fixtures. No embeddings, rerankers, matching scores or
implementation outputs are consulted. This worktree is the handoff artifact;
no push or upload is performed by generation.

The specification is the **Proposed heldout6 specification** section at commit
459df84, plus the owner's clarification: there are no gated vendor countries;
EN, DE and overall are gated. Country counts are report-only. Edge contracts below
are the owner's eight explicitly supplied requirements. The frozen implementation
and floors are neither imported nor altered.

## Counts and loaders

| Cohort | Per-language positives | Per-language negatives |
|---|---:|---:|
| Vendors, EN and DE | 100 | 300 |
| Person, EN and DE | 200 | 600 |
| Address, EN and DE | 200 | 600 |
| Customer records, EN and DE | 200 | 600 |
| Materials, EN and DE | 240 | 720 |

GLEIF has 100 visible-link positives / 300 visible-link negatives, plus 60 no-link
positives / 180 no-link negatives, the latter report-only. Every pair in each
GLEIF cohort satisfies the unchanged alias-link rule for that cohort; negatives
have different LEIs. Public source names and alias relationship types are
preserved. These counts are not per-language GLEIF requirements: this snapshot is
GB/English. Each cross-language material direction has 100 positives, report-only;
there are no cross-language negatives and no cross-language AUC.

`audit.csv` is the authoritative row/template/family count table. For text pairs,
a template is the SHA256 of the ordered two texts joined by a tab after replacing
each digit run with `#`; all other spelling, case and punctuation remain. Customer
record template counts describe the noise/missingness challenge patterns rather
than inventing a scalar concatenation of typed fields. KIND/edge audit templates
mask digits in the six input field values. These are descriptive support counts,
not independent observations or model statistics. Numeric repeats and bilingual
translations must not be treated as independent semantic families.

The eight-column text-pair schema matches the existing development pair loaders:
`pair_id,left_id,right_id,left_text,right_text,is_match,difficulty,split`.
The six-column customer-pair schema uses record IDs into `customers.csv`, whose
14-column schema matches dev v3. `customers_truth.csv`, `customer_cases.csv` and
`customer_entities.csv` contain gold/provenance, never matching inputs.
`vendors.csv` and `vendors_truth.csv` provide the vendor observations and identity
labels. `materials.csv` resolves material IDs to new series and semantic families.

Join any ordinary pair to `pair_cases.csv` by pair_id for language, family_id,
template_id and report_only. Only use non-report rows in main binary metrics.
The `material_pairs.csv` report-only rows explicitly carry difficulty
`cross_language`. Join `company_cases.csv` for source LEIs, relationship source,
actual visible-link class and report-only flag. IDs and labels must not enter
scalar text matching inputs. `vendor_country_counts.csv` is report-only.

## KIND and minimum-field contracts

`kind_pairs.csv` contains, per language, 40 different-kind, 40 equal-kind and 40
missing-kind pairs, with all 24 new equipment families represented in each group.
Each pair has two ordinary jointly filled fields, name and a valid email, in
addition to KIND. The fields are explicitly separate, not a concatenated text.
Different-kind expects status `ok`, score `0`; equal and missing KIND expect `ok`
and an ordinary score. The ordinary fields are identical within each pair, so the
KIND behavior is isolated. These are contract checks, not binary AUC examples.

`record_edge_contracts.csv` contains 10 pairs of each contract per language
(160 total). `expected_status` is `ok` or `insufficient`; `expected_score` is the
literal string `null`, `0` or `ordinary`. It also records expected_kind_conflict
and compare_without_kind. Missing input cells are empty strings in CSV and must
be loaded as missing values.

| Contract | Joint ordinary usable fields | Expected status | Score | KIND evidence |
|---|---:|---|---|---|
| a | 2 | ok | ordinary | absent |
| b | 1 | insufficient | null | absent |
| c | 0 | insufficient | null | absent |
| d | 1 | insufficient | null | kind_conflict retained |
| e | 2 | ok | 0 | kind_conflict |
| f | 2 | ok | ordinary | KIND missing on one side, no effect |
| g | 1 after malformed email abstains | insufficient | null | absent |
| h | 2 | ok | ordinary | equal KIND; compare to the same pair with KIND omitted |

The sole deliberately invalid field is `right_email=invalid@@` in contract g.
All populated customer phones are intended valid and independently checked with
**phonenumbers==9.0.43**, the extension metadata pin. There are no deliberately
invalid customer phones. Customer missing fields and changed-contact duplicates
come from the reused SQL generator with new seeds and entity coordinates.

## Source, provenance and disjointness

Generation reuses the Faker-ported vocabulary and dev-v3 customer SQL/macros from
read-only commit **0ee60b3**, replacing entity coordinates, company roots and seed.
The vocabulary is the existing Faker MIT snapshot; no ABAP is copied. Synthetic
fixtures and authored equipment/company vocabulary use the repository's MIT
licence. The additional pair orchestration is deterministic Python using the
standard library; record generation remains DuckDB SQL. The required runtime is
DuckDB 2.0.1. The phone test dependency is pinned by inline uv script metadata.

Fresh seeds are **202612190701** (customer fields/noise) and **202612190702**
(pair ordering, vendor identities and material IDs). Shared vocabulary seed 42
is reference provenance only. Neither forbidden development seed is used.
All newly consumed source entities and secondary-probe families are reserved in
`exclusions.csv`; KIND/edge probes resolve to the same 24 new material families.
The customer SQL emits its original 1,100 source entities / 1,500 observations.
Unused source entities remain reserved. Two observations occur for the first 400
entities, evenly split EN/DE. Address negatives explicitly include at least 40
same-address/different-unit cases per language. Same-name people, family-related
addresses, company near-names, typos, transliteration, abbreviations, case and
reordering are represented. Phone/email/unit missingness is inherited from the
frozen generator; changed contacts are labelled in customer_cases.csv.

The source snapshots in `tools/text_fixtures/sources/match_heldout6` pin the entire
dev-v3 exclusion ledger, seed registry, material family registries, canonical
customers, material identifiers and masked material surface hashes. Old entities,
source LEIs and material surfaces/series are checked against these snapshots and
all earlier root-level heldout fixtures. The 24 new equipment families are complete
process-equipment types, not the prior pump/motor/seal/impeller/housing/fitting/
valve families or product-kind component/role templates. Engineering terms DN,
PN, mm, metal grades and elastomers are shared vocabulary only. New ZELQ series
and MATNRs do not reuse old catalogue keys. Material conflict slices each have
120 negatives per language for DN, PN, length/size, grade, elastomer and family.
All material families have the same attribute schema; five/six numerical values
are not five/six independent families. Short and long description performance
are not separately claimed: these rows use full specifications, not MAKT-limited
40-character fields.

GLEIF source pages are pinned GB otherNames=Limited, sort=lei, page size 200,
pages 21–28. The acquisition file records exact URLs, UTC retrieval timestamps,
GLEIF golden-copy metadata, raw-response hashes and projected snapshot hashes.
1,590 new GENERAL source entities survive exclusion of all earlier source LEIs
and the entire dev-v3 ledger. All are reserved, including unused references.
Raw public records are projected to names, alias types and source positions.
GLEIF data is **CC0-1.0**; retain the existing GLEIF CC0 notice. Alias classification
uses the byte-identical frozen rule and source provenance; no classifier tuning
or interpretation of model outputs occurs. The visible-link rule is not a model
and is called only to assign the pre-agreed cohorts. Selection requires at least
three distinct negative entities satisfying the same visible-link class.

## Reproduction and validation

From the repository root:

```sh
bash tools/text_fixtures/heldout6/regenerate.sh
uv run --script tools/text_fixtures/heldout6/check.py --damage-tests
sha256sum -c test/data/text/match_heldout6/SHA256SUMS
```

Online source acquisition is explicit and is not run by regeneration. Do not
refresh the public snapshot after the exam is frozen. Offline regeneration uses
only pinned local files. The manifest freezes every source, script and output;
`columns.csv` inventories CSV schemas. Gold cases and expected-score fields are
always test metadata even if a generic loader would otherwise read a string.
Two regenerations must match byte-for-byte; schema/count, source disjointness,
phone validity and intentionally damaged fixtures must pass their respective
positive/negative checks. Each file stays below 2,000,000 bytes. Do not contact
synthetic email/phone identifiers: validity does not imply they are unallocated.

Limitations: authored equipment families and vendor naming patterns are controlled
examples; equipment attributes describe procurement specifications, not verified
engineering designs. Public alias selection is deliberately enriched, not a
population sample. No real-world name uniqueness or registration is asserted for
synthetic companies. Repeated families, canonical record endpoints and catalogue
keys constrain effective support. Only the single owner-authorized exam may
produce scores; this fixture build does not execute it.
