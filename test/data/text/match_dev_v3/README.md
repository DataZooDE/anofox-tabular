# Match development v3 — practice data card

**DEVELOPMENT / PRACTICE, not a blind exam.** Lane B may inspect these records,
tune rules and select floors for the reworked `text_match_score` /
`text_match_records` (#162). Heldout4 and heldout5 are spent and none of their
entities or rows is reused here. This set must not be presented as heldout6.
Base: `origin/main` **dff8da0**; branch `test/match-dev-v3`. No model was run and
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
| exclusions.csv | 6,447 | All customer, address and GLEIF source entities reserved for heldout6 |
| seeds.csv | 4 | Three new generation/sampling seeds plus the existing vocabulary's upstream seed |
| columns.csv | generated | Roles for every column in the 13 other CSVs |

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

**Do not reuse generation seeds 202612160301, 202612160302 or 202612160303.**
The shared upstream vocabulary seed 42 is documented for provenance and does
not assign new entities. `exclusions.csv` is the authoritative union of all
**1,100 synthetic person IDs, 1,074 address IDs and 4,273 source LEIs** used or inspected here.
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
| entity_domain | entities |
|---------------|---------:|
| address       | 1074     |
| customer      | 1100     |
| gleif         | 4273     |
