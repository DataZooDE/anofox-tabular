# Match development v3 — practice data card

**DEVELOPMENT / PRACTICE, not a blind exam.** Lane B may inspect these records,
tune rules and select floors for the reworked `text_match_score` /
`text_match_records` (#162). Heldout4 and heldout5 are spent and none of their
entities or rows is reused here. This set must not be presented as heldout6.
Task 11 base: `origin/main` **dff8da0**; branch `test/match-dev-v3`.
Task 12 extends task 11 commit **d07a2d5** (PR #167) with the SAP-style material
practice section below; the original customer/company payloads remain unchanged.
No model was run and
no model-performance floor was selected while constructing these fixtures.

## Files and loader contract

All files are UTF-8, LF, CSV with headers; empty CSV fields mean NULL. Read
record fields with `all_varchar=true` to preserve leading zeroes. Pair truth
can be read with boolean inference. `columns.csv` identifies input, metadata
and label columns; do not concatenate labels or registry rows into model input.

| File | Rows | Purpose |
|---|---:|---|
| customers.csv | 1,500 | EN/DE customer observations, explicit record fields |
| customers_truth.csv | 1,500 | `record_id,entity_id`, same truth convention as vendor splits |
| customer_cases.csv | 1,500 | Source ordinal, variant, planned noise, challenge and contact-change flags |
| customer_entities.csv | 1,100 | Canonical synthetic people/addresses and source-row ledger |
| customer_pairs.csv | 1,600 | 400 positives and 1,200 negatives; difficulty labels |
| person_pairs.csv | 1,600 | 400 person-identity positives and 1,200 negatives |
| address_pairs.csv | 1,600 | 425 location positives and 1,175 negatives |
| company_reference.csv | 4,273 | Fresh GLEIF references; exact heldout5 reference schema |
| company_pairs.csv | 1,032 | 258 recorded trading aliases and 774 negatives; exact heldout5 pair schema |
| company_difficulty.csv | 1,032 | Source-alias, three sector challenges, or easy negative |
| company_link_truth.csv | 1,032 | Frozen visible-link class, reasons and rule version |
| exclusions.csv | 8,917 | All earlier reservations plus 275 product-kind MATNRs and 38 product-kind families |
| seeds.csv | 9 | Eight generation/sampling seeds plus the existing vocabulary's upstream seed |
| columns.csv | generated | Roles for every column in the 37 other CSVs |

Customer records use the existing logical customer fields `person`, `company`,
`street`, `postal_code`, `city`, `country`, `email`, `phone`, `vat`, `iban`, with
`unit`, `record_id`, `language`, `split` explicit. `street` includes the house
number. Company is optional. Candidate pairs use
`pair_id,left_id,right_id,is_match,difficulty,split`; join IDs to customers to
load structured records. Person/address pair sets add `left_text,right_text`.
Every split value is `development_v3`. These are explicit practice loaders;
there is no change to the prior heldout payload schemas or files.

The GLEIF pairs retain
`pair_id,lei,other_lei,legal_name,variant_name,name_type,is_match,is_rename,split,pair_kind,token_overlap`.
`token_overlap` stays NULL. Visible-link classification lives in its separate
truth file, so existing GLEIF loaders can read the original schema unchanged.

## Customer construction and gold

There are **1,100 fictitious customer/person entities**: 400 have exactly two
observations and 700 are singletons, giving 1,500 records (750 EN/GB and 750
DE/DE). The original Faker-ported vocabulary and identifier helpers are reused,
with a fresh seed for every new vocabulary choice, identifier and corruption.
Record IDs are hash ordered and gold is in separate sidecars.

Noise includes transposition/deletion/duplication typos, umlaut transliteration,
name initials and case, a few swapped family/given names, street abbreviations
and street typos. Noise kinds are hash-selected independently of country.
The selected operator is recorded even if it is a no-op on a particular surface
(e.g. transliterating a name without diacritics). Contact-change flags are
independent and can coexist with text noise. Forty duplicate entities have a
changed email and another forty a changed phone before missingness; after masking,
**26 email changes and 21 phone changes are visible on both sides**. Primary
candidate difficulty prioritizes those observed changes; the full construction
history remains in `customer_cases.csv`.

Missingness is exact globally: **phone 30% (450), email 20% (300), unit 60%
(900)**. The country breakdown is below. Canonical apartment challenge records
retain units so those hard negatives are observable; the missingness budget is
redistributed over other rows. There are 502 strict E.164 and 548 national phone
strings among the 1,050 nonmissing phones. Company is present on 531 observations
(35.4%); only those have VAT. IBAN is present on 507 observations (33.8%).
Emails use reserved `.example` domains. Identifiers are synthetic; checksum
validity is not registration or account validity. GB VAT follows the existing
syntax convention; DE VAT and both IBAN formats have checksum checks.

All 400 positive record pairs are included. Negatives are stratified into
**25 each** of same-name/different-address people, shared street/different
apartment, family members sharing an apartment, and look-alike companies;
plus 300 shared-city candidates and 800 easy different-city candidates.
Company challenges use authored Wiesenbank/Wiesenbahn and Bracken
Financial/Bracken Freight names rather than impersonating real firms.
Pair order and negative selection use a separate fixed seed.

`person_pairs.csv` retains person identity gold. **28 negative pairs have exactly
the same visible name**, so name-only matching cannot resolve all gold. Of 400
positive name pairs, 221 have different visible strings. Address gold means the
same canonical country/street/house/unit/postcode/city tuple, **not the same
person**: the 25 family pairs therefore become address positives. Different
apartments remain negative. There are 1,074 distinct canonical locations;
277 of 425 address-positive pairs have different visible strings. Gold describes
underlying generated entities even when missing fields hide distinguishing facts.

## Company aliases and the frozen split

All **258 positives** are exact GLEIF `TRADING_OR_OPERATING_NAME` relationships,
with the same LEI on both sides. Previous legal names are not substituted for
aliases. The frozen rule produces **193 visible-link positives across 191 LEIs**
and **65 no-visible-link positives across 65 LEIs**. There are 199 visible-link
negatives and 575 no-visible-link negatives. Keep the two classes separate when
reporting development results; a visible link is not a match label.

The 774 negatives have different LEIs and no shared normalized legal/other-name
surface. They include **100 each** sharing Immobilien, Verwaltungs or Holding,
and 474 easy different-country pairs. The frozen rule can call sector-sharing
negatives visible-link; its token lists are deliberately not adjusted for this
set. Most positive aliases are English/GB; German sector negatives complement
those, but this is not balanced EN/DE alias coverage. Candidate class ratios and
the enrichment queries are intentional development sampling, not population
prevalence estimates.

`tools/text_fixtures/frozen_alias_rule.py` is a **byte-for-byte copy** of
`tools/export_text/granite/scoring_rules.py` from commit
`10009c95a5e96a116ff6e9d1d7d82dfcf14c0c25`, supplied by lane F's portable rule.
The alias API reports **round6-v1**. Its NFKC/casefold normalization, legal-form
expansions, fixed generic-token sets, whole-token acronym check, shared
non-generic token condition and 0.90 orthographic boundary are unchanged.
No evaluated examples or new vocabulary changed that rule. Its complete source
hash is `7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511`;
`alias_rule_provenance.json` records its origin. Annotation calls only
`alias_link` and `alias_link_reasons`; it performs no model inference.

## Sources, licences and retrieval

Synthetic records and SQL logic are MIT. The frozen vocabulary was ported from
`erpl-sap-demo/abap/zcl_ffd_faker.clas.abap`, originally built with **Faker 40.6.0,
seed 42**, Python hash seed 0. The vocabulary and its upstream hashes remain in
`tools/text_fixtures/vocab/`; no Faker runtime is required. Retain the
[Faker MIT notice](../licenses/Faker-MIT.txt). The unchanged portable alias rule
is also from this MIT-licensed repository.

Public GLEIF records retain **CC0-1.0**, with the existing
[GLEIF CC0 notice](../licenses/GLEIF-CC0.txt). They were retrieved **2026-12-16**
from `https://api.gleif.org/api/v1/lei-records`, golden copy **00:00 UTC**.
The pinned query is GB `otherNames=Limited`, LEI ascending, pages 1–20 at 200/page;
three additional DE `legalName` queries select Immobilien, Verwaltungs and
Holding, page 1 at 200/page. All 23 exact URLs, the retrieval date, golden copy
and projected SHA are in `tools/text_fixtures/sources/match_dev_v3/gleif_provenance.json`.

Only category GENERAL, GB/DE records are retained, excluding every LEI in the
original and heldout2/3/4/5 snapshots. Duplicate query hits collapse by LEI with
a fixed query/page/row order. All 4,273 resulting records and their exact other
names are frozen in `gleif_candidates.jsonl`, including unused candidate rows.
Source-query, page and ordinal are preserved per entity. The snapshot SHA is
`c47170df675b498d8bd7b67ab6778768dc62f5f22e88574fe201bd8b22d4eb80`. It is 1,624,972 bytes; all source and payload
files are individually ≤2,000,000 bytes. Online fetching is explicit and is never
called by normal regeneration. Raw API responses are transient, not uploaded.

## Heldout6 exclusion contract

**Do not reuse generation seeds 202612160301, 202612160302, 202612160303,
202612170401, 202612170402, 202612170403, 202612180501 or 202612180601.**
The shared upstream vocabulary seed 42 is documented for provenance and does
not assign new entities. `exclusions.csv` is the authoritative union of all
**1,100 synthetic person IDs, 1,074 address IDs, 4,273 source LEIs,
2,050 original MATNRs, 15 original material text-family IDs, 92 EN vendor IDs,
275 product-kind MATNRs and 38 product-kind family IDs** used or inspected here.
The vendor ledger source keys also reserve all 46 authored company roots; exclude
these roots as well as entity IDs when generating heldout6.
Exclude the entire LEI list, not only endpoints selected into pairs.

Each ledger row records its domain, entity ID, generation/sampling seed, source
file, 1-based data-row/JSONL-line index, source key and source-file SHA-256.
Customer source keys retain the generator's zero-based row ID. An address ledger
row points to its first canonical customer source row; all co-located people
remain represented in the customer ledger. GLEIF source keys
retain the query name, page and 1-based ordinal within the API response.
`customer_entities.csv` additionally records all canonical person, company,
address and `address_entity_id` values: heldout6 must exclude those canonical
people/location tuples and address IDs too, even if it changes its ID format.
Observation IDs and variant mappings are in `customer_cases.csv`; the complete
GLEIF source preserves every recorded legal/other name for later surface
exclusion if required. The source ledger is intentionally broader than the pair
sample so unused candidates cannot silently become a later blind exam.

## Reproduction and tests

Run from the repository root with DuckDB **2.0.1** and Python **3.14.0** managed
by uv. Records, pairs and registries are generated in SQL. Python is used only
to execute the unchanged published split rule and standard-library tests.

```sh
bash tools/text_fixtures/regenerate_match_dev_v3.sh
duckdb -no-agent < tools/text_fixtures/check_match_dev_v3.sql
uv run --python 3.14.0 --no-project python -B tools/text_fixtures/classify_aliases_dev_v3.py --check
uv run --python 3.14.0 --no-project python -B tools/text_fixtures/test_match_dev_v3.py
sha256sum -c test/data/text/match_dev_v3/SHA256SUMS
duckdb -no-agent < tools/text_fixtures/summary_match_dev_v3.sql
```

The wrapper runs SQL generation, frozen-rule annotation and SQL registries in
that order. It does not update expected checksums. An intentional fixture
revision must update the data card and manifest together. Generation uses one
DuckDB thread, checks at most four, and downloads used at most four workers.
All prior fixture and source manifests still verify; heldout4/5 payloads are
unchanged. Two complete regenerations produced byte-identical CSVs.

Checks cover exact schemas, cluster/pair counts, label correctness, phone/email/
unit rates, observable apartment challenges, identifier checksums, frozen-rule
bytes and labels, source attribution and heldout2/3/4/5 disjointness. Red first:
the initial check failed before files existed. Isolated damaged copies reject a
missing observation, extra schema column, flipped customer or apartment gold,
missing ledger entry, and an injected heldout5 LEI; restored copies pass.
The frozen classifier's original examples and 0.90 boundary are checked in both
directions. No model weights, model scores, commits, pushes or uploads are part
of this generation workflow.

## SAP-style material master extension (Lane E task 12)

This addition is still **practice data for rule/floor development**, not an exam.
All text is newly authored using the existing MIT pump-maker vocabulary concepts,
SQL helper logic and parameterized material construction. No ABAP source or
manufacturer catalogue prose was copied. The fictitious series VARO, TAVO,
SILO, NERO, FERO, HERA, BORA and KARO establish fresh product families. Standard
terms such as DN, PN, GG25, 1.4301 and NBR are shared vocabulary, not reused
fixture entities. The VARO spare-module family is separate from the complete
VARO pump family. Seeds are **202612170401** (masters/observations),
**202612170402** (pairs), and **202612170403** (order requests).

### SAP-shaped data and short-text limits

| File | Rows | Purpose |
|---|---:|---|
| material_mara.csv | 2,050 | MATNR, MTART, MATKL, MEINS |
| material_makt.csv | 4,100 | MATNR, SPRAS, MAKTX, MAKTG; one D and one E row per material |
| material_attributes.csv | 2,050 | Typed dimensions, PN, grade/rubber, motor/impeller/fitting specs, text family and generator row |
| material_observations.csv | 5,060 | 4,100 canonical plus 960 plant/legacy variants; observation IDs and provenance |
| material_long_texts.csv | 5,060 | Long-text-style description per observation ID |
| material_mast.csv | 250 | Pump assembly BOM headers: MATNR, WERKS, STLAN, STLNR, STLAL |
| material_stpo.csv | 750 | Three component links per assembly: STLNR, STLKN, POSNR, POSTP, IDNRK, MENGE, MEINS |
| material_pairs.csv | 4,608 | Short-text pairs with gold and difficulty; same eight-column schema as person/address pairs |
| material_pair_cases.csv | 4,608 | MATNR endpoints, language cohort, cross-language and report-only flags |
| materials_catalogue.csv | 2,050 | Existing wide catalogue schema, using exact MAKT short texts |
| materials_messy.csv | 800 | Free-text order lines with existing request schema |
| materials_cases.csv | 800 | Existing component-truth schema |
| material_mapping_cases.csv | 800 | Request/template/product family IDs and explicit source/target languages |
| material_text_families.csv | 15 | Nine authored product-family instances plus six order-request templates |

MATNR spans **000000000872600000–000000000872602049**: exactly 18 digits with
leading zeroes. Always read it as VARCHAR. There are 250 each of pumps, motors,
mechanical seals, O-rings, impellers, housings, fittings and valves, plus 50 spare
pump modules. MTART includes FERT, HALB, ROH and ERSA; base MEINS is ST (pieces).
These are simplified, single-client, SAP-shaped subsets, not complete SAP table
exports. MAKT remains plant-independent; WERKS and source-system provenance live
in the observation table. Canonical observations use plant 1000/SAP, while true
duplicates use plant 2000 or 3000 and LEGACY_ERP or MIGRATION_CSV.

**Every MAKTX and MAKTG is at most 40 Unicode characters**, including variants.
MAKTG is exactly `upper(MAKTX)`. Canonical short texts reach 38 characters;
variants reach 40. No text is truncated: expanded-name and unit variants are
selected only where the complete specification fits. Separate assertions prove
that all size, pressure, grade/rubber, motor, blade and fitting attributes still
occur in actual short and long input strings. Long texts are stored separately,
as with long-text-style SAP data, and can be joined to the same pair IDs.

Representative authored forms include `KR-Pumpe VARO DN50 PN16 GG25`,
`GLRD SILO 32mm PN16 FKM75`, `O-Rg NERO 45X3mm NBR70` and
`Laufrad FERO D160 Z6 1.4408`. Expanded variants use Kreiselpumpe,
Gleitringdichtung and Pumpenlaufrad. The finished pump and its housing,
impeller and seal share appropriate specifications but have different MATNRs.
A spare hydraulic module is distinct from a complete pump assembly even when
DN, PN and grade agree.

### Matching cohorts

There are **1,152 positives and 3,456 negatives**, exactly **1:3 overall**.

| Positive cohort | Pairs | Distinct materials | Use |
|---|---:|---:|---|
| DE | 480 | 415 | Development matching |
| EN | 480 | 469 | Development matching |
| DE↔EN | 192 | 192 | Report only |

Each same-language cohort has 80 pairs for each of six perturbations:
abbreviation/expanded product name, uppercase MAKTG form, reordered attributes,
unit spellings, product-word typo, and FKM75/Viton75 spelling. ST, Stk and PC are
piece-unit aliases; mm/MM and spacing changes preserve numeric dimensions.
Typos affect product words, never specification numbers. FKM75/Viton75 is a
**declared synonym inside these fictitious product families**, not a universal
engineering substitution rule. Repeated MATNRs across perturbations are not
independent samples; group uncertainty/splits by material, not by pair row.

| Negative difficulty | DE | EN | Unique material relations |
|---|---:|---:|---:|
| Different size, otherwise equal | 192 | 192 | 192 |
| Different pressure, otherwise equal | 192 | 192 | 192 |
| 1.4301 versus 1.4571, otherwise equal | 192 | 192 | 192 |
| NBR versus FKM, otherwise equal | 192 | 192 | 192 |
| Actual BOM parent versus component | 192 | 192 | 192 |
| ERSA spare module versus FERT assembly | 50 | 50 | 50 |
| Easy different-family negatives | 718 | 718 | 718 |

The language versions of a negative relation are dependent observations.
BOM edges are checked against MAST/STPO, not inferred from lexical similarity;
headers/components resolve, quantities are positive, and the pump-to-component
family constraint makes the graph acyclic. Easy negatives explicitly exclude
all BOM and spare/assembly relations. All six hard kinds exceed the requested
40-pair denominator in **each language**.

Cross-language pairs compare D and E text of the same material and set
`report_only=true` in the sidecar. This cohort is positive-only: it supports
cross-language positive-score/recall reporting, not a standalone AUC or a
cross-language floor. No scores or floors were calculated here. Select the
same-language cohorts explicitly when lane B develops floors.

For full-description matching, reuse the same pair gold and join long texts;
do not duplicate the pair set into a large long-text CSV:

```sql
SELECT p.pair_id, a.long_text AS left_text, b.long_text AS right_text,
       p.is_match, p.difficulty
FROM read_csv('test/data/text/match_dev_v3/material_pairs.csv') p
JOIN read_csv('test/data/text/match_dev_v3/material_long_texts.csv') a
  ON p.left_id = a.record_id
JOIN read_csv('test/data/text/match_dev_v3/material_long_texts.csv') b
  ON p.right_id = b.record_id;
```

MATNR, pair/observation IDs, variant labels, typed attributes and BOM links must
not be concatenated into matcher text. `columns.csv` labels those truth and
provenance fields. MAKTX and MAKTG are alternative representations of one text,
not independent observations to be counted twice.

### Order-line mapping

The three files `materials_catalogue.csv`, `materials_messy.csv` and
`materials_cases.csv` have **exactly the existing material fixture headers**,
so the `text_map_to_catalogue` loaders can use this practice directory. Query
text is a free-form maintenance/assembly order line, with longer component
specifications and an irrelevant order quantity; gold maps to a short MAKT text.
All 800 requests are matched. There is no no-match mapping cohort in this addition.

There are 300 DE→DE, 300 EN→EN, 100 DE→EN and 100 EN→DE requests, with a different
target for every request within each direction. The projected catalogue exposes
684 bilingual, 683 EN-only and 683 DE-only keys, following the earlier loader
convention. This deliberately masks a language even though full MAKT contains
both. **Use the projected catalogue for the mapping cohort**, not full bilingual
MAKT, or the cross-language task will change. Cross-language mapping rows are
also report-only. The target language and exact authored template family are
recorded in `material_mapping_cases.csv`.

### Exclusion ledger, limits and verification

After task 12 the ledger contained **8,512 entries**: all 6,447 task-11 entries unchanged,
plus every one of the 2,050 MATNRs and 15 material text families. Material rows
point to their 1-based data row in `material_attributes.csv`, retain zero-based
generator coordinates, and pin the source-file hash. Family rows point to
`material_text_families.csv`, pin its hash and identify their authored rendering
source. Heldout6 must exclude these keys, series/product-family instances,
request-template families, the three new seeds and all previously reserved
entities. Common engineering vocabulary and generic corruption operators are
shared concepts; the exclusion is of these authored family instances, not of
all future pumps or all future uppercase examples.

Disjointness checks cover earlier material catalogue keys, all original and
heldout2/3/4/5 request IDs/targets/surfaces, legacy padded material numbers, and
new authored series/request prefixes. Canonical, observed, long and order-line
surfaces are checked. Synthetic identity is defined by the authored series,
product kind and complete specification, not merely by assigning a fresh ID.
All prior customer/company CSVs and all prior registry rows remain byte-identical;
all earlier heldout payload/source manifests continue to verify.

The parameter grid and three-component BOMs are procurement matching examples,
not certified engineering configurations or production-complete BOMs. No SAP
system data, ABAP implementation or proprietary material text is distributed.
This extension is MIT synthetic data; existing GLEIF/Faker licence notices and
provenance remain unchanged. Every file remains ≤2 MB, including the expanded
exclusion ledger. The SHA256 manifest now covers the new payloads and tooling.

The existing regeneration wrapper includes all material SQL. Run the existing
full checks and Python test command above, or these source-only material tools:

```sh
duckdb -no-agent < tools/text_fixtures/check_materials_dev_v3.sql
duckdb -no-agent < tools/text_fixtures/summary_materials_dev_v3.sql
```

Red first: the material check failed before the new files existed. Seven new
isolated damage probes reject an overlength short text, changed grade after
updating both canonical input representations, self-referencing BOM, false BOM
negative annotation, missing MATNR ledger entry, reused heldout5 request surface,
and an altered cross-language catalogue projection. Restored data passes.
Together with task 11, five standard-library test methods cover 13 damage probes,
structural contracts and unchanged frozen alias classification. Two final full
regenerations produce byte-identical CSVs. No commit, push or upload is performed
by this workflow.

## Full source-only audit

| records | entities | duplicate_observations |
|--------:|---------:|-----------------------:|
| 1500    | 1100     | 800                    |
|         difficulty          | is_match | pairs |
|-----------------------------|----------|------:|
| duplicate_abbreviation      | true     | 36    |
| duplicate_address_typo      | true     | 45    |
| duplicate_case              | true     | 43    |
| duplicate_changed_email     | true     | 26    |
| duplicate_changed_phone     | true     | 21    |
| duplicate_initial           | true     | 54    |
| duplicate_swapped_name      | true     | 56    |
| duplicate_transliteration   | true     | 47    |
| duplicate_typo              | true     | 36    |
| duplicate_unchanged         | true     | 36    |
| easy                        | false    | 800   |
| family_members              | false    | 25    |
| lookalike_company           | false    | 25    |
| same_address_different_unit | false    | 25    |
| same_name_different_person  | false    | 25    |
| shared_city                 | false    | 300   |
| pair_set | is_match | pairs |
|----------|----------|------:|
| person   | false    | 1200  |
| person   | true     | 400   |
| address  | false    | 1175  |
| address  | true     | 425   |
| language | records | missing_phone | missing_email | missing_unit | b2b | with_iban |
|----------|--------:|--------------:|--------------:|-------------:|----:|----------:|
| DE       | 750     | 210           | 151           | 440          | 255 | 241       |
| EN       | 750     | 240           | 149           | 460          | 276 | 266       |
|   link_class    | is_match | pairs | left_entities |
|-----------------|----------|------:|--------------:|
| no_visible_link | false    | 575   | 516           |
| no_visible_link | true     | 65    | 65            |
| visible_link    | false    | 199   | 127           |
| visible_link    | true     | 193   | 191           |
|     difficulty     | pairs |
|--------------------|------:|
| easy               | 474   |
| sector_holding     | 100   |
| sector_immobilien  | 100   |
| sector_verwaltungs | 100   |
| source_alias       | 258   |
|    entity_domain     | entities |
|----------------------|---------:|
| address              | 1074     |
| customer             | 1100     |
| gleif                | 4273     |
| material             | 2050     |
| material_text_family | 15       |
|  MATKL   | MTART | materials |
|----------|-------|----------:|
| FITTING  | ROH   | 250       |
| HOUSING  | ERSA  | 250       |
| IMPELLER | HALB  | 250       |
| MECHSEAL | ERSA  | 250       |
| MOTOR    | FERT  | 250       |
| ORING    | ERSA  | 250       |
| PUMP     | FERT  | 250       |
| PUMPMOD  | ERSA  | 50        |
| VALVE    | FERT  | 250       |
| language | cross_language | report_only | positive_pairs | unique_materials |
|----------|----------------|-------------|---------------:|-----------------:|
| DE       | false          | false       | 480            | 415              |
| DE_EN    | true           | true        | 192            | 192              |
| EN       | false          | false       | 480            | 469              |
|      difficulty      | language | pairs |
|----------------------|----------|------:|
| bom_parent_component | DE       | 192   |
| bom_parent_component | EN       | 192   |
| different_grade      | DE       | 192   |
| different_grade      | EN       | 192   |
| different_pressure   | DE       | 192   |
| different_pressure   | EN       | 192   |
| different_rubber     | DE       | 192   |
| different_rubber     | EN       | 192   |
| different_size       | DE       | 192   |
| different_size       | EN       | 192   |
| easy                 | DE       | 718   |
| easy                 | EN       | 718   |
| spare_vs_finished    | DE       | 50    |
| spare_vs_finished    | EN       | 50    |
|    variant     | SPRAS | observations | max_short_characters |
|----------------|-------|-------------:|---------------------:|
| abbreviation   | D     | 80           | 39                   |
| abbreviation   | E     | 80           | 40                   |
| canonical      | D     | 2050         | 38                   |
| canonical      | E     | 2050         | 38                   |
| reordered      | D     | 80           | 38                   |
| reordered      | E     | 80           | 37                   |
| rubber_synonym | D     | 80           | 27                   |
| rubber_synonym | E     | 80           | 32                   |
| typo           | D     | 80           | 37                   |
| typo           | E     | 80           | 37                   |
| unit_spellings | D     | 80           | 40                   |
| unit_spellings | E     | 80           | 39                   |
| uppercase      | D     | 80           | 36                   |
| uppercase      | E     | 80           | 37                   |
| language | cross_language | requests | unique_targets |
|----------|----------------|---------:|---------------:|
| DE       | false          | 300      | 300            |
| DE       | true           | 100      | 100            |
| EN       | false          | 300      | 300            |
| EN       | true           | 100      | 100            |
|    entity_domain     | entities |
|----------------------|---------:|
| address              | 1074     |
| customer             | 1100     |
| gleif                | 4273     |
| material             | 2050     |
| material_text_family | 15       |


## Task 13: phone repair and English vendor practice pairs

All 1,050 populated customer phones are **intended valid**; there are no intentional
invalid-phone cases in this set. The previous generator admitted invalid GB
geographic subscriber ranges (102 observations). For the four GB area codes in
`vocab/phone_areas.csv`, generation now fixes the seven-digit subscriber's first
digit to `2`, keeping the remaining six seeded digits. The existing customer seed
202612160301 remains unchanged. DE phone generation is unchanged. This repairs
all 510 GB observations (470 strings change, including 368 previously valid ones); all customer
IDs, missingness, non-phone fields and gold pairs remain byte-identical. Formatting
remains 502 E.164 / 548 national strings, with 450 phones missing. Changed-phone
positive cases remain changed. Numbers are synthetic and format-valid, **not
claimed unassigned, reachable or safe to contact**.

`test_dev_v3_phones.py` independently validates every populated phone for its
country using **phonenumbers==9.0.43**, the exact pin in `python/pyproject.toml` and
`scripts/generate_phone_metadata.py`. It checks national/E.164 round trips and
rejects two audited invalid GB examples. Before the repair it failed on exactly
102 observations; after regeneration all 1,050 pass. This parser is an Apache-2.0
licensed test dependency; no parser implementation or metadata is copied here.
The normal structural test runner invokes this oracle using uv's inline pinned
script dependency. Run separately with:

```sh
uv run --script tools/text_fixtures/test_dev_v3_phones.py
```

The EN vendor addition is separate from the GLEIF alias set and from customer
companies. These are authored synthetic names, using the existing SQL hash/pick
helpers and fresh seed **202612180501**. No public company records were fetched.
The 46 roots each identify two separate businesses (Industrial Services versus
Industrial Systems); there are 92 entities and 138 observations. These business
suffixes carry real distinguishing information in this deliberately difficult
cohort. Similar brand names are not evidence of duplicate identity. Legal forms
cover Ltd, LLC, Inc, PLC and LLP; jurisdiction is not inferred from legal form.
No contact fields are supplied for this name-only vendor task.

| File | Rows | Contract |
|---|---:|---|
| vendors_en.csv | 138 | record_id, name, legal_form, split, language |
| vendors_en_truth.csv | 138 | record_id, entity_id, noise (gold only) |
| vendor_en_entities.csv | 92 | Entity IDs, authored roots, source rows, sectors, legal forms, seed |
| vendor_en_pairs.csv | 184 | Same pair schema as person_pairs.csv; left/right IDs and texts, is_match, difficulty, split |

There are **46 positives and 138 negatives** (1:3). Positive variants comprise
12 abbreviations, 12 case changes, 11 typos and 11 legal-form expansions. Negatives
comprise 46 similar-brand/different-business pairs, 46 shared-sector/different-root
pairs and 46 easy pairs. Every pair is unique even ignoring endpoint order.
This adds to lane B's existing **14 positive / 48 negative EN vendor development
baseline**, giving **60 positives / 186 negatives** when loaded together. The
baseline is not duplicated here, and its score/cache file was not read. Lane B
should append `vendor_en_pairs.csv` to its vendor company-name cohort, using
`vendors_en_truth.csv` for entity grouping. All rows are development_v3 / EN;
there is no held-out partition in these new files.

Disjointness checks cover IDs, record IDs, full surfaces and authored roots against
all earlier root-level vendor fixtures, including heldout2–5. The exclusion ledger
had **8,604 entries after task 13**, including each new vendor ID, its root/sector source key,
source row, generation seed and source SHA256. These 46 roots are reserved in
addition to the 92 IDs. Schema, endpoint/gold agreement, negative strata, counts,
ledger completeness and the 2 MB limit are checked in `check_vendors_en_dev_v3.sql`,
included by the existing development check. Damaged schema, gold, endpoint and
ledger probes must fail. Earlier materials and GLEIF fixtures are unchanged.

This addition is narrow: two sector phrases and 46 authored roots do not model
all English vendor naming styles or real corporate ownership. Case-only variants
are intentionally easy; the other strata are reported separately for rule
selection. No embeddings, rerankers or matching scores are generated here.


## Task 14: frozen product-kind cohorts

These are additional **development** cohorts addressing crew findings F1, F5 and
F10. The earlier material fixtures remain byte-identical. Their 100 spare/finished
pairs reduce to two digits-masked templates, and their 384 BOM pairs never share
series on both sides. Those earlier rows should not be used as evidence of
product-kind generalisation. The new cohorts hold series, DN, PN and grade equal
within every pair. No model or matching scores are generated.

| Cohort | Language | Rows | Distinct templates (digits masked) | Semantic families | Unique left / right MATNRs |
|---|---|---:|---:|---:|---:|
| (a) Assembly versus component | DE | 225 | 45 | 15 | 75 / 5 |
| (a) Assembly versus component | EN | 225 | 45 | 15 | 75 / 5 |
| (b) Role versus finished | DE | 320 | 64 | 10 | 80 / 5 |
| (b) Role versus finished | EN | 320 | 64 | 10 | 80 / 5 |
| (c) Hard positives | DE | 240 | 48 | 14 | 70 / 70 |
| (c) Hard positives | EN | 240 | 48 | 14 | 70 / 70 |
| (d) Identical text / different MTART | DE | 20 | 4 | 4 | 20 / 20 |
| (d) Identical text / different MTART | EN | 20 | 4 | 4 | 20 / 20 |

There are **1,570 scored pairs** (480 positive, 1,090 negative), plus **40
undecidable pairs outside AUC**. `product_kind_audit.csv` publishes these counts.
For each ordered pair, replace every maximal ASCII digit run with `#` in each
text, retain spelling/case/punctuation/spacing, join the two texts with one tab,
and SHA256 the UTF-8 bytes. This is `template_id`; the reported template count is
the number of distinct IDs. Five numeric specification variants per template
are not five independent templates. Likewise, bilingual rows and repeated
assembly keys are not independent materials. Report row count **and** template
count beside each metric; group uncertainty estimates by semantic family.

(a) uses 15 component families: housing, impeller, shaft, shaft sleeve, wear ring,
bearing cover, volute cover, support foot, lantern bracket, diffuser, seal cover,
suction flange, discharge flange, balance disc and stuffing box. Each has three
authored compound/prepositional forms per language and five specifications.
`Pumpengehäuse VARO DN50 PN16 GG25` versus `KR-Pumpe VARO DN50 PN16 GG25` is included,
as are `Gehäuse f. Pumpe`, `Laufrad für Kreiselpumpe`, `pump housing` and
`impeller for centrifugal pump`. Components inherit the assembly/interface DN,
PN and grade description for this controlled contrast; these are not engineering
specifications for manufacturing each component.

(b) has 16 authored role-marker forms per language and four arrangements each.
The DE vocabulary includes Ersatzteil, Verschleißteil, Reparatursatz, Wartungssatz,
Austauschteil, Überholungssatz, Ersatz-, ET, Rep.-Satz, VS-Teil, Inspektionssatz,
Instandsetzungssatz, Dichtungssatz, Umrüstsatz, Nachrüstsatz and Montagesatz. EN
includes spare, wear part, repair kit, service kit, replacement, overhaul kit,
replacement part, spare part, repair set, wear item, inspection kit, maintenance
kit, seal kit, conversion kit, retrofit kit and installation kit. Synonyms and
abbreviations are grouped into ten semantic families, rather than counted as
independent families. These rows stipulate separate procurement identities for
the role item and finished assembly. They do not establish a universal rule that
a missing role marker proves a finished product; a replacement pump can itself
be a complete assembly.

(c) has 16 paired phrase patterns per language, with normal order, reordered
attributes, and uppercase left-side matchcode forms. It explicitly includes
ESR/ERS, Ersatz-Pumpenmodul/ERS-Pumpmod, Sapre/Spare, Rep.-Satz/Reparatursatz,
kpl./komplett, and Pumpengehäuse/Pumpen-Gehäuse/Gehäuse Pumpe. Other families include
seal carrier, coupling guard, bearing seat, filter cartridge, drive assembly,
fastener kit, oil reservoir and mounting bracket. Both endpoints retain the same
MATNR and MTART. The uppercase forms are full-description matchcodes; these
cohort texts are not constrained or truncated to MAKT's 40-character short field.

(d) exports exactly identical text with ERSA on the left and FERT on the right,
different MATNRs, and `label=undecidable_from_text`. It is physically separated in
`product_kind_undecidable.csv`, without an `is_match` column. Its case rows have
`include_in_auc=false` and `report_only=true`. Do not concatenate it into binary
text AUC inputs. Text alone supplies no discriminating evidence; join MTART for
record-level decisions and report this cohort separately.

### Files, folds and provenance

`product_kind_pairs.csv` uses the existing eight-column pair loader schema:
pair_id, left_id, right_id, left_text, right_text, is_match, difficulty, split.
Join `product_kind_cases.csv` by pair_id for cohort, language, **family_id**, fold,
template_id, source_row, variant, specification_row, endpoint MATNRs/MTARTs,
series/specifications, label and AUC/report flags. Only left_text/right_text are
model inputs; all gold metadata is identified in `columns.csv`.

The 38 families are frozen in `product_kind_families.csv`. `fold` is
`hash(202612180601::BIGINT, family_id::VARCHAR) % 5` under pinned DuckDB 2.0.1.
A family keeps the same fold across languages and cohorts. For leave-one-family-
out, exclude **all** rows with the held-out family_id, across both languages and
all cohorts. The five stored folds are a convenience, not five equal-sized
samples. Generic pump/kit words necessarily overlap. Required role examples and
housing forms intentionally overlap between (a)/(b)/(c), so those semantic
families share IDs and folds; the cohorts must not be presented as lexically
disjoint train/test partitions. Other component vocabularies and full templates
are distinct where possible. No exact digits-masked template crosses folds.

`product_kind_entities.csv` records **275** new synthetic MATNRs and generation
keys. The ledger appends those IDs and **38** family IDs, including series in the
family source keys, for **8,917** total entries. All four cohorts deliberately
share VARO, the existing development series, so a series token cannot encode
the positive/negative cohort. Exclude these entity IDs, semantic families,
templates and the VARO series from heldout6. The
seed **202612180601**, source-row indices and source hashes are recorded. The
authored SQL/vocabulary and synthetic records use the existing MIT licence;
no external product descriptions or ABAP were copied.

All six product_kind CSVs are hash-frozen by `SHA256SUMS`, with a test that verifies
the frozen bytes. Offline regeneration uses the existing SQL-only fixture path.
`check_product_kind_dev_v3.sql` is included in `check_match_dev_v3.sql`; it checks
counts, schemas, same attributes/series, labels, family folds, template hashes,
audit values, disjoint IDs, ledger coverage and separation of undecidable cases.
The test runner also damages series, attributes, positive gold, AUC flags, folds,
template hashes, ledger entries and template-count reports to prove rejection.
