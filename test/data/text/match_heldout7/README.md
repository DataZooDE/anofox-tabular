# Heldout7 blind matching exam

Unscored exam fixtures, constructed from heldout6 fixture generator commit
44c24e0 and only the permitted Proposed heldout7 specification / Owner decisions
sections at f430c1b476f928bf223a5e9ee03290a953703875. No matcher implementation,
matcher test/resource, model, scoring output or exam result was consulted to
construct these rows. No scoring is performed. Keep inputs and truth private
from the implementation lane until the single authorized exam.

## Eligible support and reports

Per EN and DE: vendors 100 positives/300 negatives; person, address and customer
records each 200/600; materials 240/720. Material DN, PN, size, grade and elastomer
conflicts each have at least 40 negatives per language. Cross-language materials
retain 100 positives per direction, report-only, without AUC. Address retains at
least 40 different-unit negatives per language. Vendor country counts are
report-only in vendor_country_counts.csv; only overall/EN/DE are gated.

Name-only same-name/different-person pairs are preserved with report_only=true;
fresh distinct-name negatives replenish the eligible person denominator. The
record and address cohorts retain their own eligibility and identity gold.

All GLEIF pairs are report-only, following the final owner decision. The visible-
link group retains 100 positives/300 negatives and the no-link group 60/180.
PREVIOUS_LEGAL_NAME and trading/operating relationship types are preserved from
GLEIF in company_cases.csv, never inferred from scores. Language follows the
source legalName language, uppercased; UND means unspecified, not invented EN.
There is no gated GLEIF cohort to replenish after the owner removed that gate.
The frozen visible-link rule remains unchanged and is used only for fixture
classification, never matching scores.

KIND equal/different/missing groups retain 40 per language each, covering 24
new product families. Each has two ordinary jointly filled fields, name/email.
All eight minimum-field contracts retain 10 per language each. expected_status,
expected_score (null/0/ordinary), expected_kind_conflict and compare_without_kind
are gold-only. In particular insufficient support wins over different KIND;
malformed email abstains; equal KIND must agree with the same pair without KIND.

Use audit.csv for row/template/family counts and positive availability, and
surface_audit.csv for support by surface family. Templates mask digit runs with
`#`; ordered scalar texts are joined with a tab before SHA256. Customer record
patterns retain the inherited typed-noise pattern accounting. Numeric repeats
are not independent families. For intervals, cluster customer/person/address by
customer or address identity, vendors by vendors_truth entity_id, GLEIF by LEI,
and materials by family_id/MATNR. Do not compute independent-row intervals.
No intervals or metrics are produced by fixture generation itself.

## Surfaces and semantics

Main address pairs mix bare units, Flat, Apt, Unit, Whg and App, floor prefix/suffix
OG and EG, English house-first/last and St./Street forms. The controlled floor
fixtures assume the unit identifies one occupied floor location. Additional
matching-unit, missing-unit, different-street, different-house, different-postcode
and bare-postcode controls are report-only, separately labelled in surface_cases.
Different-unit negatives remain in the eligible cohort. These surfaces exercise
English-parser and explicit-evidence paths without consulting parser outputs.

Main material positives include equivalent L200mm/200 mm and EPDM German/English
name spellings. Additional report-only controls cover diameter symbols/names,
1/2-inch versus decimal notation, B×H with whitespace/decimal variants, one-side-
absent attributes and ambiguous multi-valued descriptions. The multi-valued row
is a deliberately distinct source configuration; its binary provenance label
must not be interpreted as evidence that text alone resolves the ambiguity.
All additional controls are excluded from gated AUC. The explicit scalar-pair
schemas remain unchanged. Surface support is published separately so numerical
substitutions cannot inflate claims of semantic diversity.

The independently authored seal_aliases.csv covers NBR, HNBR, FKM, VMQ, EPDM,
PTFE, FFKM, CR and FVMQ with German/English generic names and contextual trade
names. Its provenance records public Parker, Trelleborg and COG references and
owner-provided examples; generation_manifest.json pins its SHA256 and sources.
PTFE is a fluoroplastic, not an ISO 1629 rubber. Viton, Teflon and Neoprene are
trade-name references used only in explicit sealing-material contexts, not
claims of interchangeability or compatibility for every branded grade. No
matcher source or normalization resource supplied this vocabulary.

## Schemas and record modes

The inherited eight-column scalar pair schema is pair_id,left_id,right_id,
left_text,right_text,is_match,difficulty,split. Customer pairs reference the
unchanged fourteen-column customer observation schema. Join pair_cases.csv for
language, family_id, template_id and report_only; join company_cases.csv for GLEIF
relationship metadata. MTART/identity/eligibility truth never enters scalar input.
columns.csv explicitly marks input versus label/metadata fields.

record_report_explicit.csv and record_report_headerless.csv are lossless input
reports of the same observations. The latter has no header; record_report_schema
provides the ordered columns. They are NOT scored reports. Both contain country
hints. All populated phones, including national strings in both languages, must
validate with phonenumbers==9.0.43 and the row's country. No customer phone is
intentionally invalid; the malformed-email edge contract is explicitly labelled.

Parser availability is an exam-runner condition, not fixture gold: if the English
address parser is unavailable, record that fact and separate parser-unavailable
abstentions from explicit-evidence results. Preserve every failure/abstention;
do not drop rows, silently use DE parsing for EN, infer success, or change floors.
The generator does not load or inspect the matcher/parser implementation.

## Freshness, sources and limitations

Fresh seeds: 202612210801 and 202612210802. Source customer generation reuses only
the MIT Faker-ported vocabulary and SQL logic, with new entity coordinates,
compound-surname populations and authored street prefixes/house ranges. These
synthetic populations deliberately exclude previously seen surfaces; the unusual
shared surname/street components are a limitation, not population realism.
Twenty new authored vendor roots and 24 new complete equipment families use
QUERN series and fresh MATNRs. Shared engineering terminology is allowed; prior
product families, entities and masked surface templates are excluded.

Pinned dev-v3 and heldout6 ledgers, canonical entities, material families and
surface/template hashes live in sources/match_heldout7 with read-only commit
provenance. Every new source entity and secondary control is reserved in
exclusions.csv, including unused GLEIF candidates and material template hashes.
Public source-name exclusions cover earlier GLEIF snapshots as well as prior
paired names, not merely selected positive LEIs.

GLEIF CC0 acquisition pins GB otherNames=Limited, sort=lei, pages 29–40 with size
200. gleif_acquisition.json records URLs, UTC times, golden-copy metadata and
raw/projected hashes. filter_source_names.py removes candidates with any prior
legal/alias name and records the exclusion hash and pre-filter snapshot hash.
Acquisition/filtering is explicit and is never part of offline regeneration.
Do not refresh sources after freezing. Existing Faker MIT and GLEIF CC0 notices
apply; no ABAP or licensed product descriptions were copied.

The exam is a controlled synthetic/public-alias sample, not a population survey.
Attribute specifications are procurement text, not certified equipment designs.
Repeated families, shared canonical endpoints, bilingual translations and source
relationships constrain effective sample size. Alias trade names are factual
terminology only; synthetic contact details must not be contacted.

## Reproduction

```sh
bash tools/text_fixtures/heldout7/regenerate.sh
uv run --script tools/text_fixtures/heldout7/check.py --damage-tests
sha256sum -c test/data/text/match_heldout7/SHA256SUMS
```

DuckDB 2.0.1 and the inline pinned phonenumbers dependency are required. The core
record generation is SQL; deterministic Python orchestrates pairs and enriched
controls. Normal regeneration has no online fetch or model call. Schema, support,
exclusion, phone, report-mode and damaged-file checks must pass. Every file is
strictly below 2,000,000 bytes. SHA256SUMS freezes inputs, scripts, sources and
outputs; two complete regenerations must produce byte-identical CSVs.
