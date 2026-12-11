# EN/DE text-model fixtures

Internal test inputs for embedding, matching, extraction, dedupe, catalogue
mapping and semantic column typing. Generated with plain **DuckDB 2.0.1**,
seed **20261211**; no extension binary or model inference is required.
Read CSVs with `all_varchar=true` so leading zeros in postcodes and SAP material
numbers survive. Empty fields mean NULL. All files are UTF-8 with LF endings.

```sh
duckdb -no-agent < tools/text_fixtures/generate.sql
duckdb -no-agent < tools/text_fixtures/check.sql
sha256sum -c test/data/text/SHA256SUMS
duckdb -no-agent < tools/text_fixtures/summary.sql
duckdb -no-agent < tools/text_fixtures/examples.sql
```

[Tooling and source provenance](../../../tools/text_fixtures/README.md) explains
regeneration and the separate online snapshot refresh. [REVIEW.md](REVIEW.md)
prints split/language counts and 20 hash-sampled rows per fixture; smaller truth
files are printed completely. The independent review seed is **20261212**.

## Files, licenses and gold

All rows below regenerate with `generate.sql`. Synthetic sources use seed
20261211. External snapshots have no sampling seed and replay their pinned
source bytes. All **13 files** are below 2 MB; largest: **786,695 bytes**.

| File | Rows | Source and license | Gold / duplicate counts |
|---|---:|---|---|
| vendors.csv | 813 | Authorized DataZoo/Faker vocabulary + SQL, MIT | 620 entities; 93 (15%) with 1–3 extra variants; 193 extra observations |
| vendors_truth.csv | 813 | Synthetic entity registry, MIT | Complete record_id → entity_id mapping |
| materials_catalogue.csv | 300 | DataZoo material phrases + valves/pipes, MIT | 50 per group; 100 bilingual, 100 EN-only, 100 DE-only; no split |
| materials_messy.csv | 600 | SQL invoice/PR templates, MIT | 540 matched, 60 NULL; all 300 materials covered; 162 cross-language mappings |
| order_notes.jsonl | 440 | SQL order/delivery/service templates, MIT | 400 short (40 entity-free), 40 long; 6,600 byte spans |
| order_notes_windows.jsonl | 440 | SQL WordPiece audit, MIT; reference vocabulary Apache-2.0 | Token counts and crossing-span indices for all notes |
| customers_mixed.csv | 150 | Synthetic business/contact extract, MIT | 13 profiling columns + entity_id/split/language metadata |
| customers_mixed_truth.csv | 16 | Semantic schema, MIT | One semantic type per column, including metadata |
| customers_heldout.csv | 80 | Synthetic second extract, MIT | Disjoint held-out entities; changed order and partly different types |
| customers_heldout_truth.csv | 15 | Second semantic schema, MIT | 12 profiling columns + three metadata columns |
| gleif_de_sample.csv | 1,000 | GLEIF public API, CC0-1.0 | Distinct German corporate LEIs; fixed snapshot, no split |
| gleif_de_pairs.csv | 157 | GLEIF other/previous names, CC0-1.0 | Positive pairs for 135 LEIs; each row's two names share its split |
| febrl1.csv | 1,000 | recordlinkage 0.16 synthetic dataset1, BSD-3-Clause + ANU notice | 500 entities, exactly one original and one duplicate each |

## Splits and leakage

`entity_split(domain, key)` assigns validation/heldout with a **50/50 hash
threshold**, not a row quota. All aliases of a material, all Febrl duplicates,
and all GLEIF pairs for a LEI share one split. A NULL material match uses a
language-independent key from the out-of-catalogue product/specification.

Vendors, customers and notes share the **vendor entity** domain and key: a note
inherits the addressed vendor's split. The second customer extract selects 80
held-out entities not present in the first extract. The primary extract itself
contains both splits, as requested; consumers must filter `split='validation'`
when tuning. Catalogue and GLEIF source snapshots are reference data, not
split-assigned observations. Truth files mirror their owning datasets.

| Dataset | Validation | Heldout | Language counts (validation; heldout) |
|---|---:|---:|---|
| Vendors | 400 | 413 | DE 286 / EN 51 / CS 24 / IT 23 / PL 16; DE 262 / EN 64 / CS 40 / IT 26 / PL 21 |
| Materials messy | 299 | 301 | DE 168 / EN 131; DE 142 / EN 159 |
| Order notes | 223 | 217 | DE 104 / EN 119; DE 104 / EN 113 |
| Customers mixed | 75 | 75 | DE 55 / EN 20; DE 47 / EN 28 |
| Customers heldout | 0 | 80 | —; DE 54 / EN 26 |
| GLEIF pairs | 88 | 69 | und 88; und 69 |
| Febrl1 | 488 | 512 | EN 488; EN 512 |

Vendor language is inferred from country (DE/AT/CH→DE, GB/US→EN, CZ→CS);
it is not a language-detector result. GLEIF names have unknown language (`und`)
rather than being assumed German solely because the company is in Germany.
Customer language describes its synthetic text fields, not every proper name.

## Locale, realistic corruption and customer schemas

Every business postcode/city/country triple comes from `vocab/locations.csv`.
Phone prefixes come from `vocab/phone_areas.csv`, keyed by city and country:
Reutlingen uses +49 7121, Stuttgart +49 711, Boston +1 617, etc. Phone formatting
variants retain those digits. All account numbers, contacts, addresses and
phone subscribers are synthetic; check digits do not imply registration.

German notes address DE/AT/CH only; English notes address GB/US only. Their
`locale` and `country` metadata describe the destination. The city may be NFD
in the text; validation normalizes only the comparison to the vocabulary,
never the annotated text itself.

Vendor variants retain legal-form expansion, G.m.b.H., transliteration, typos,
reordered words, case changes, missing forms, local-language old street names
and phone formatting. E0000/E0002/E0003 are separate Müller Pumpen GmbH entities
in Reutlingen/Ulm/Stuttgart; E0001 is Müller Pumpenbau AG. E0004/E0005 are
Schneider Lagertechnik GmbH in different cities. There are also exact repeated
payloads, as with repeated master-data imports. US IBANs are NULL; other IBANs
have correct outer length/MOD 97, not necessarily registered banks/domestic CIN.
DE/PL/CZ/IT/AT VAT check digits use the faker rules; CH/GB are syntax examples.

Primary customers use `col_a`…`col_m`: company, contact_person, street,
postal_code, city, country, email, phone, vat, iban, product_description,
free_text_note, material_number. German postcodes include numeric-looking
`01067`/`04109`; material numbers are **18-digit SAP-style strings**, e.g.
`000000000010004711`. Some phones omit `+` but retain international digits.

The second extract's `col_a`…`col_l` are phone, material_number, city, company,
postal_code, date, email, currency_code, street, quantity, country,
free_text_note. Contact/VAT/IBAN/product text are absent; date/currency/quantity
are new. Exclude the explicitly named `entity_id`, `split`, `language` metadata
columns when measuring semantic inference; both truth files label them too.

## Cross-language mapping

The catalogue exposes only EN text for one third of materials, only DE for
another third, and both for the remainder. `cross_language=true` means the
query's own language is **absent** from the matched catalogue row and the
opposite language is available. The private bilingual generator vocabulary is
not a retrieval candidate. NULL/no-match rows have `cross_language=false`.

Cross-language rows: validation DE→EN **50**, EN→DE **30**; heldout DE→EN **41**,
EN→DE **41**. Similar DN/PN/dimensions remain hard negatives. Missing catalogue
matches include realistic specifications outside the selected 300 materials.

## Byte spans, Unicode and long windows

`spans` contains `{label,start,end,text}` with **zero-based, end-exclusive UTF-8
byte offsets**. All offsets are accumulated with `strlen` while joining tagged
segments. `street` includes its house number; bearing codes and motor power
ratings belong to product spans, with physical dimensions separate.

There are **58 NFD-tagged notes**, **23 notes with 📦**, and spans after ß,
umlauts and combining diaereses. Decomposition happens on segments **before**
byte accumulation. No normalization/search is performed to recover gold spans.
`check.sql` compares `blob_slice(encode(text), start, end)` to `encode(span.text)`.
The macro uses hex slicing because DuckDB 2.0.1 lacks substring(BLOB,...).

Each of the **40 long notes has 16 positions** and 84 gold spans. The final
address starts at byte **5,646 or later**. They have **1,230–1,786 subword
tokens** under the pinned multilingual cased BERT vocabulary. **24** long
notes contain **45** crossing spans; **26** of these cross window end edges.

The reference window is **256 content tokens, overlap 64, stride 192**;
[CLS]/[SEP] are excluded. Both starts (192+192k) and ends (256+192k) are audited.
`order_notes_windows.jsonl` records zero-based/exclusive token spans and
one-based indices into the original gold span list. SQL recomputes them during
checks, rather than trusting recorded counts. The SQL Latin-script WordPiece
reference matched `tokenizers==0.23.3` on **all 440 token counts and crossing
lists**. This pins a reproducible reference, not a claim that every future text
model tokenizer or special-token convention has the same cuts.

## Sources, notices and validation

The owner authorized DataZoo vocabulary reuse. Its frozen vocabulary was built
with **Faker 40.6.0**, seed 42, Python hash seed 0. Python is used only for the
one-off vocabulary extractor; generation and checks are SQL. All newly
assembled people are fictitious. Reserved `.example` email domains are used.

GLEIF was fetched **2026-12-11**, golden copy **2026-12-11 08:00 UTC**, restricted
to DE/GENERAL/GmbH (including UG)/AG forms. No person/contact fields are saved.
Its current legal names may include founders' names; they identify corporations.
The source is [CC0](https://www.gleif.org/en/meta/lei-data-terms-of-use).

Febrl is the synthetic dataset1, not the real-person Krebsregister dataset.
Source `recordlinkage==0.16` is pinned at
`b93d97641952f8c85106be5794ca93b1f1298fbc`. IDs preserve entity membership as
`rec-N-org` / `rec-N-dup-0`; only delimiter-padding whitespace is trimmed.

Retained notices: [Faker MIT](licenses/Faker-MIT.txt),
[GLEIF CC0](licenses/GLEIF-CC0.txt),
[recordlinkage BSD](licenses/recordlinkage-BSD-3-Clause.txt),
[Febrl ANUOS](licenses/Febrl-ANU-1.3.txt),
[BERT vocabulary Apache-2.0](licenses/BERT-Apache-2.0.txt).
Imported resources retain their own licenses rather than being relabeled MIT.

The SQL suite checks sizes, truth coverage, entity leakage, city prefixes,
locale/address matching, monolingual mappings, customer types, byte spans,
NFD/emoji coverage and independently recomputed token windows. Two complete
regenerations match SHA-256 on all 13 fixtures. Validated on Linux amd64 only;
the optional extension VAT check remains separate and requires a built binary.
