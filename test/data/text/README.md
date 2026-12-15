# EN/DE text-model fixtures

Heldout2 through heldout4 matching are consumed; [heldout5](#reserved-heldout5-matching-gate)
is the next reserved gate.

Internal test inputs for embedding, matching, extraction, dedupe, catalogue
mapping and semantic column typing. Generated with plain **DuckDB 2.0.1**,
original seed **20261211**, notes heldout2 seed **20261219**, matching heldout2
seed **20261221**, matching heldout3 seed **20261223**, matching heldout4 seed **20261227**, matching heldout5 seed **20261231**; no extension
binary or model inference is required.
Read CSVs with `all_varchar=true` to preserve leading zeros in postcodes and SAP
material numbers. Empty fields mean NULL. Files are UTF-8 with LF endings.

```sh
duckdb -no-agent < tools/text_fixtures/generate.sql
duckdb -no-agent < tools/text_fixtures/check.sql
uv run tools/text_fixtures/check_tokenizer_parity.py
sha256sum -c test/data/text/SHA256SUMS
duckdb -no-agent < tools/text_fixtures/summary.sql
duckdb -no-agent < tools/text_fixtures/examples.sql
```

[Tooling and source provenance](../../../tools/text_fixtures/README.md) explains
regeneration and online refresh. [REVIEW.md](REVIEW.md) contains complete
20-row hash samples per payload, all rows for smaller sidecars, and 20 extra
long-note samples. Review seeds are **20261212** for original fixtures,
**20261220** for heldout2 notes, **20261222** for heldout2 matching and
**20261224** for heldout3 matching and **20261228** for heldout4 matching.

## Files, licenses and gold

Every file below regenerates with `generate.sql`. Synthetic output and ordering
use seed 20261211 (notes heldout2: 20261219; matching heldout2: 20261221; matching heldout3: 20261223; matching heldout4: 20261227,
with existing seed-20261211 vocabulary/identifier helpers). External snapshots replay pinned bytes: original GLEIF was fetched
2026-12-11 (golden copy 08:00 UTC); Febrl comes from recordlinkage 0.16 revision
`b93d97641952f8c85106be5794ca93b1f1298fbc`. Snapshot sampling has no random seed;
ID/split/negative-pair construction uses the same fixed generator seed.
Heldout2 GLEIF was fetched **2026-12-12**, golden copy **00:00 UTC**;
heldout3 was fetched **2026-12-12**, golden copy **08:00 UTC**.
All **53 payload files** are below 2 MB; largest: **813,693 bytes**.

| File | Rows | Source and license | Gold / duplicate counts |
|---|---:|---|---|
| vendors.csv | 813 | Authorized DataZoo/Faker vocabulary + SQL, MIT | 620 entities; 93 (15%) with 1–3 extra variants; 193 extra observations |
| vendors_truth.csv | 813 | Synthetic entity registry, MIT | Complete record_id → entity_id |
| vendors_hard_negatives.csv | 12 | Authored challenge groups, MIT | Two groups per split, six entities each split |
| materials_catalogue.csv | 300 | DataZoo material phrases + authored valves/pipes, MIT | 50 per group; 100 bilingual, 100 EN-only, 100 DE-only |
| materials_messy.csv | 600 | SQL invoice/PR templates, MIT | 540 matched, 60 NULL; 300 targets covered; 162 cross-language mappings |
| materials_cases.csv | 600 | Synthetic specification truth, MIT | Component tuples and corruption families; label-only audit |
| materials_messy_heldout2.csv | 600 | Fresh SQL request templates, MIT | 540 matched, 60 NULL; 253 shared catalogue targets; 162 cross-language mappings |
| materials_cases_heldout2.csv | 600 | Synthetic specification truth, MIT | Fresh missing tuples and matched component truth; label-only audit |
| vendors_heldout2.csv | 517 | Fresh DataZoo/Faker vocabulary combinations + SQL, MIT | 400 new entities; 60 (15%) with 1–3 extra variants; 117 extra observations |
| vendors_heldout2_truth.csv | 517 | Synthetic entity registry, MIT | Complete record_id → entity_id |
| vendors_heldout2_hard_negatives.csv | 6 | Authored challenge groups, MIT | Four near-name entities and two same-name/different-city entities |
| order_notes.jsonl | 440 | SQL order/delivery/service templates, MIT | 400 short (40 entity-free), 40 long; 6,600 byte spans |
| order_notes_windows.jsonl | 440 | SQL WordPiece audit, MIT; vocabulary Apache-2.0 | Token counts and crossing-span indices |
| order_notes_heldout2.jsonl | 220 | Fresh authored templates and vocabulary, MIT; seed 20261219 | 122 EN / 98 DE; 20 long, 20 empty-gold; 3,300 byte spans |
| order_notes_heldout2_windows.jsonl | 220 | Same SQL WordPiece audit, MIT; vocabulary Apache-2.0 | 256/64 content-token windows |
| customers_mixed.csv | 150 | Synthetic business/contact extract, MIT | 13 profiling inputs + three metadata/label columns |
| customers_mixed_truth.csv | 16 | Authored semantic schema, MIT | One semantic type per column |
| customers_heldout.csv | 80 | Synthetic schema-transfer extract, MIT | 12 inputs + three metadata/label columns |
| customers_heldout_truth.csv | 15 | Authored semantic schema, MIT | Complete column truth |
| customers_heldout_b.csv | 60 | Synthetic schema-transfer extract, MIT | 12 inputs, renamed/permuted headers |
| customers_heldout_b_truth.csv | 15 | Authored semantic schema, MIT | Complete column truth |
| customers_heldout_c.csv | 60 | Synthetic schema-transfer extract, MIT | 12 inputs, renamed/permuted headers |
| customers_heldout_c_truth.csv | 15 | Authored semantic schema, MIT | Complete column truth |
| gleif_de_sample.csv | 1,000 | GLEIF API, CC0-1.0 | Split-assigned corporate LEIs; no other_names |
| gleif_de_pairs.csv | 314 | GLEIF aliases + sampled negatives, CC0-1.0 | 157 positives, 157 negatives; 134 previous-name positives flagged |
| gleif_de_sample_heldout2.csv | 1,000 | Fresh pinned GLEIF API snapshot, CC0-1.0 | New corporate LEIs and name surfaces; aliases excluded from reference |
| gleif_de_pairs_heldout2.csv | 248 | Fresh GLEIF aliases + sampled negatives, CC0-1.0 | 95 renames, 29 aliases, 124 negatives; pair_kind and token_overlap audit labels |
| febrl1.csv | 1,000 | Synthetic dataset1, BSD-3-Clause + ANU notice | 500 entities, exactly two observations each; opaque IDs |
| febrl1_truth.csv | 1,000 | Febrl source membership, same notices | Complete record_id → entity_id |
| materials_messy_heldout3.csv | 600 | Fresh SQL request templates, MIT | 540 matched, 60 NULL; 259 shared targets; 91 DE→EN / 71 EN→DE queries |
| materials_cases_heldout3.csv | 600 | Synthetic specification truth, MIT | 60 missing tuples disjoint from all earlier splits; label-only audit |
| vendors_heldout3.csv | 511 | Authored company roots + DataZoo/Faker conventions + SQL, MIT | 400 new entities; 60 (15%) with 1–3 extra variants; 111 extra observations |
| vendors_heldout3_truth.csv | 511 | Synthetic entity registry, MIT | Complete record_id → entity_id |
| vendors_heldout3_hard_negatives.csv | 6 | Authored challenge groups, MIT | Four near-name and two same-name/different-city entities |
| gleif_de_sample_heldout3.csv | 1,000 | Fresh pinned GLEIF snapshot, CC0-1.0 | New LEIs and legal/other-name surfaces; aliases excluded from reference |
| gleif_de_pairs_heldout3.csv | 154 | GLEIF source names + sampled negatives, CC0-1.0 | 32 aliases, 45 renames, 77 negatives; same schema as heldout2 |
| materials_messy_heldout4.csv | 1,740 | SQL request templates, MIT | Original 1,260 unchanged + 480 messy-specification rows; report groups separately |
| materials_cases_heldout4.csv | 1,740 | Synthetic specification truth, MIT | Label-only component tuples; 60 fresh missing tuples |
| vendors_heldout4.csv | 521 | Authored roots + existing SQL conventions, MIT | 400 entities; 60 duplicate groups; 121 extra observations |
| vendors_heldout4_truth.csv | 521 | Synthetic entity registry, MIT | Complete record_id → entity_id |
| vendors_heldout4_hard_negatives.csv | 6 | Authored challenge groups, MIT | Four near-name and two same-name/different-city entities |
| gleif_de_sample_heldout4.csv | 1,000 | Fresh public GLEIF snapshot, CC0-1.0 | LEIs/names disjoint from all earlier sources |
| gleif_de_pairs_heldout4.csv | 148 | GLEIF source names + sampled negatives, CC0-1.0 | 30 aliases, 44 renames, 74 negatives |
| materials_spec_heldout4_truth.csv | 480 | Specification-change audit, MIT | Kind, notation, rendered fields and omission; labels only |
| materials_messy_heldout5.csv | 1,740 | SQL request templates, MIT | 1,260 original-style + 480 messy-specification; separate reporting |
| materials_cases_heldout5.csv | 1,740 | Synthetic specification truth, MIT | Label-only component tuples; 60 fresh no-match tuples |
| materials_spec_heldout5_truth.csv | 480 | Specification-change audit, MIT | Four kinds; seven label-only columns |
| vendors_heldout5.csv | 521 | Authored roots + SQL conventions, MIT | 400 entities; 60 duplicate groups; 201 positive record pairs |
| vendors_heldout5_truth.csv | 521 | Synthetic entity registry, MIT | Complete record_id → entity_id |
| vendors_heldout5_hard_negatives.csv | 6 | Authored challenge groups, MIT | Seven curated entity pairs |
| gleif_de_sample_heldout5.csv | 1,000 | Fresh public GLEIF snapshot, CC0-1.0 | LEIs/names disjoint from all earlier sources |
| gleif_de_pairs_heldout5.csv | 428 | GLEIF source names + sampled negatives, CC0-1.0 | 60 aliases, 154 previous names, 214 negatives; overlap NULL |
| columns.csv | 382 | Generated schema-role registry, MIT | input / label / metadata for every payload column except this manifest itself |

## Inputs, splits and leakage

**Only columns marked `input` in [columns.csv](columns.csv) may be model
features.** IDs, splits, languages, cross-language flags, type truth, spans,
entity IDs, GLEIF pair labels/rename flags and other audit fields are excluded.
Use IDs only to join predictions back to truth. Do not train on generator
vocabularies, source snapshots, sidecars or fixture-generation code.

In the original fixtures, `entity_split(domain,key)` uses a 50/50 hash threshold, not an exact row quota.
Every duplicate group remains intact. Vendors, customers and addressed notes
share business keys. Matched materials share canonical keys; missing tuples
have language-independent keys. Both LEIs of every GLEIF pair have the same
split. Febrl source entity keys appear only in its truth file.

Filter `split='validation'` before tuning, including the GLEIF reference.
GLEIF reference aliases have been removed entirely, and held-out positive
aliases do not appear in validation reference legal names. The unsplit material
catalogue is the intentional retrieval target; its internal bilingual vocabulary
is not an input. Keep tasks isolated: note surface novelty is measured against
validation **notes**, not a union of unrelated fixture tasks.

### Reserved heldout2 matching gate

The seven new matching payloads are **blind-generated**, without reading or
running embedding/match models or accessing `bench/text`. The owner reports
that this matching gate has since been used by e5 models and BGE-large; use
heldout3 for the next one-time gate. They are
separate files with `split='heldout2'`; the earlier data and the material
catalogue remain byte-identical. `columns.csv` is extended to classify every
new column. Sidecars, `pair_kind`, and `token_overlap` are labels, never inputs.

**Material target reuse is intentional and unavoidable:** all 300 catalogue
keys were already queried in the original 600 rows. With that same catalogue,
there are no unused matched target keys. The new `entity_id` identifies a
**request**, not a previously unseen catalogue entity. Heldout2 tests new messy
wording against shared targets; it is not an unseen-product evaluation. Targets
are resampled independently (253 distinct keys), and normalized descriptions
are disjoint from both previous splits. The 60 no-match specification tuples
are also disjoint from every old matched/missing tuple. They recombine familiar
within-group components, so unknown words do not mark negatives. The exact
original joint language/match/cross-language proportions are preserved:

| Language | Same-language matched | Cross-language matched | No match |
|---|---:|---:|---:|
| DE | 189 | 91 | 30 |
| EN | 189 | 71 | 30 |

Vendors use fresh business IDs and company-name combinations. Checks compare
all normalized observed names against both earlier splits, including German
transliteration, case and punctuation. Shared generic trade/legal-form words,
streets and cities are allowed; company-name surfaces are new. Duplicates retain
the existing noise conventions. Eichenquell Pumpen/Pumpenbau and Flussbogen
Lagertechnik groups deliberately include distinct companies with similar or
identical names, plus shared city switchboards and missing/changed duplicate
phones. Evaluate text/address and identifier-assisted matching separately.

GLEIF uses a separate 1,000-entity snapshot from pinned DE pages **11–25**
(200 records/page, sorted by LEI), filtered to GENERAL entities with legal-form
codes 2HBR/6QQB. Every earlier source LEI and normalized legal/other-name surface
is excluded before choosing the first 1,000 eligible LEIs. Both endpoints of
every positive/negative pair come from the fresh reference. Negatives share a
city or legal form and cannot share any normalized legal/other-name surface.
This guards obvious alias collisions; different-LEI labels do not assert that
the companies lack a corporate relationship.

For positives, `pair_kind='rename'` means the source name type is
`PREVIOUS_LEGAL_NAME`; other source names are `pair_kind='alias'`. Negatives have
`pair_kind='negative'`. `is_rename` is retained for compatibility. Report both
positive strata using the same 124-negative pool. `token_overlap` is set
Jaccard: intersection size / union size of unique NFC-normalized, lowercased
Unicode letter/digit tokens. Legal-form tokens remain; punctuation separates
tokens; no accent folding or stopword removal is applied. It is descriptive
audit data for all pairs, not a model score. LEIs, name types and pair labels
must not enter model features.

The source is CC0 under the existing [GLEIF notice](licenses/GLEIF-CC0.txt).
[Provenance](../../../tools/text_fixtures/sources/gleif_heldout2_provenance.json)
records the retrieval date, golden-copy timestamp, full query URLs, selection
rule and projected-snapshot SHA-256
`8ddf88b584fab0f680f75b6ed8cac665034c01fa212fca2f065540839fec65a8`.
`check.sql` invokes `check_match_heldout2.sql` for disjointness, source/label
integrity, exact proportions, frozen catalogue bytes, and shortcut guards.
At heldout2 creation, two complete offline regenerations matched all 30 then-current payloads.

<!-- Split table is refreshed from summary.sql. -->

|                   fixture                    |   split    | rows |          language_counts           |
|----------------------------------------------|------------|-----:|------------------------------------|
| customers_heldout                            | heldout    | 80   | CS=8, DE=54, EN=12, IT=3, PL=3     |
| customers_heldout_b                          | heldout    | 60   | CS=4, DE=37, EN=10, IT=6, PL=3     |
| customers_heldout_c                          | heldout    | 60   | CS=4, DE=38, EN=8, IT=4, PL=6      |
| customers_mixed                              | heldout    | 75   | CS=7, DE=49, EN=11, IT=5, PL=3     |
| customers_mixed                              | validation | 75   | CS=4, DE=56, EN=9, IT=4, PL=2      |
| febrl1                                       | heldout    | 512  | EN=512                             |
| febrl1                                       | validation | 488  | EN=488                             |
| gleif_de_pairs                               | heldout    | 138  | und=138                            |
| gleif_de_pairs                               | validation | 176  | und=176                            |
| gleif_de_pairs_heldout2                      | heldout2   | 248  | und=248                            |
| gleif_de_pairs_heldout3                      | heldout3   | 154  | und=154                            |
| gleif_de_pairs_heldout4                      | heldout4   | 148  | und=148                            |
| gleif_de_sample                              | heldout    | 496  | und=496                            |
| gleif_de_sample                              | validation | 504  | und=504                            |
| gleif_de_sample_heldout2                     | heldout2   | 1000 | und=1000                           |
| gleif_de_sample_heldout3                     | heldout3   | 1000 | und=1000                           |
| gleif_de_sample_heldout4                     | heldout4   | 1000 | und=1000                           |
| materials_messy                              | heldout    | 291  | DE=134, EN=157                     |
| materials_messy                              | validation | 309  | DE=176, EN=133                     |
| materials_messy_heldout2                     | heldout2   | 600  | DE=310, EN=290                     |
| materials_messy_heldout3                     | heldout3   | 600  | DE=310, EN=290                     |
| materials_messy_heldout4/messy_specification | heldout4   | 480  | DE=240, EN=240                     |
| materials_messy_heldout4/original            | heldout4   | 1260 | DE=630, EN=630                     |
| order_notes                                  | heldout    | 230  | DE=108, EN=122                     |
| order_notes                                  | validation | 210  | DE=100, EN=110                     |
| order_notes_heldout2                         | heldout2   | 220  | DE=98, EN=122                      |
| vendors                                      | heldout    | 413  | CS=40, DE=267, EN=59, IT=26, PL=21 |
| vendors                                      | validation | 400  | CS=24, DE=290, EN=51, IT=23, PL=12 |
| vendors_heldout2                             | heldout2   | 517  | CS=27, DE=360, EN=63, IT=42, PL=25 |
| vendors_heldout3                             | heldout3   | 511  | CS=32, DE=355, EN=52, IT=30, PL=42 |
| vendors_heldout4                             | heldout4   | 521  | CS=37, DE=379, EN=49, IT=31, PL=25 |

Vendor/customer language follows country: DE/AT/CH→DE, GB/US→EN, CZ→CS,
PL→PL, IT→IT. For customers it describes note lead-ins; industrial product
terminology and some ancillary note wording can remain English. GLEIF names
are `und`, not assumed German merely from the registered country.

## Matching and profiling challenges

Vendor addresses use curated city/postcode pairs and geographic phone prefixes.
Duplicate phones can be missing or changed, and some companies share a city
switchboard. Generated base names are re-picked on collision; purchasing email
slugs are unique and localized, always under `.example`. Variants include legal
form expansion, G.m.b.H., umlaut transliteration, case, typos, word reordering,
missing forms and old streets. All people and subscribers are fictitious.

The hard-negative sidecar identifies separate companies, not branches. Both
splits have Pumpen/Pumpenbau near-names and identical names in different cities:
Müller/Schneider in validation and Schröder/Fischer in heldout. Unplanned shared
name+city or email labels are rejected. US IBANs are NULL; other IBANs satisfy
outer length/MOD 97. DE/PL/CZ/IT/AT VATs use the faker check-digit rules; CH/GB
are syntax examples. Valid syntax/checksums do not imply actual registration.

No-match materials are absent **combinations of familiar components**, not
unique out-of-vocabulary markers. Validation changes dimensions; heldout changes
substances. Each has 30 NULL rows. Component truth is in `materials_cases.csv`.
The catalogue omits one language in 200 rows; `cross_language=true` means only
the opposite language is available. Cross-language counts are validation
DE→EN 50 / EN→DE 30; heldout 41 / 41. No-match flags are false.

Customer notes have at least 30 distinct values, with quantities, dates and
varied wording. Product descriptions differ from canonical catalogue strings.
Postal codes such as `01067`, 18-digit MATNR strings such as
`000000000010004711`, and phone-like values without `+` challenge inference.
The three held-out extracts contain disjoint entities absent from the primary
extract. Their headers, order and some types differ; consult their truth files.
**Score per input column: 36 held-out column decisions across three schemas.**
Rows do not constitute separate type decisions. Exclude entity/split/language
columns when scoring, even though the truth files document their types too.

GLEIF pairs include equal numbers of positives and negatives in each split:
88/88 validation, 69/69 heldout. Negatives share a city or legal form. Report
previous-legal-name renames separately: 78 validation, 56 heldout. The diagnostic
name baseline includes the negative pool in both rename and other-alias strata.

## Span generalisation and token windows

Held-out notes have separate lead-ins, filler families, templates, negative
phrases, units and material synonyms. Cities/postcodes are disjoint by split.
Label order and address position vary: long addresses can appear near the
beginning, middle or end. Checks compare actual surfaces after NFC, so a change
of Unicode normalization alone cannot manufacture novelty.

All 211 held-out cities, 211 postcodes, 541 units and 541 material spans have
surfaces unseen in validation notes. Overall, **1,879 of 3,549** held-out gold
spans have unseen label-specific surfaces. The remaining familiar quantities
and dimensions keep this a mix of generalisation and routine extraction.

Gold spans are `{label,start,end,text}`, **zero-based, end-exclusive UTF-8 byte
offsets**. SQL records offsets while concatenating segments using `strlen`.
`street` includes its house number; bearing codes and motor power belong to
product spans, with physical dimensions separate. Motor frames vary by kW.
There are 58 NFD-tagged notes and 23 with 📦; spans follow ß, umlauts and combining
marks. Normalize neither text nor gold before checking byte slices.

Each of the 40 long notes has 16 positions and 84 gold spans. They contain
**1,248–1,781** reference content tokens; **32** long notes contain **68**
crossing spans, of which **29** cross actual window ends. More than ten long
notes retain gold addresses beyond half the bytes and the first token window.

The reference is cased multilingual BERT WordPiece with **256 content tokens,
64 overlap, stride 192**, excluding [CLS]/[SEP]. The sidecar uses zero-based,
exclusive token offsets and one-based gold-span indices. SQL recomputes windows;
[check_tokenizer_parity.py](../../../tools/text_fixtures/check_tokenizer_parity.py)
independently compares all 440 counts/crossing lists with `tokenizers==0.23.3`,
converting character offsets to original bytes. Other models can have different
cuts. Span extraction remains a required gate regardless of model choice.

[score_spans.sql](../../../tools/text_fixtures/score_spans.sql) accepts predicted
`record_id,label,start,end` rows and reports exact span precision/recall/F1 for
all, seen and unseen held-out surfaces. Report all cohorts for every model.

## Baselines and validation

[REVIEW.md](REVIEW.md) records full precision/recall/F1 and samples. Diagnostic
held-out F1: phone equality **0.1422**; text-only name/city **0.8726**; text OR
identifiers **0.8289**. The identifier baseline can add false matches from shared
switchboards. Evaluate vendor models in both text-only and identifier-enabled
settings. The old no-match marker regex scores **0**; the best single-token
regex scores **0.2647** (validation **0.3607**). A validation-surface gazetteer
scores **0.2592** overall and **0** on unseen surfaces; these are baseline scores,
not model results. Best ID threshold/modulo F1 stays below .22 for the reviewed
binary labels, and numeric material IDs no longer map directly to gold.

Checks rule out the reviewed shortcuts and related simple rules. They cannot
prove that an arbitrary regex or classifier cannot memorize a finite dataset.
They also assert counts, complete truth/roles, duplicate rates, both hard-negative
types per split, source leakage, original-byte spans, locale consistency,
customer schemas and late/cross-window gold. Assertion failures print observed
values; `summary.sql` derives the assertion-call count from current SQL source.

Two full regenerations match SHA-256 for all 45 payloads. Reproducibility was
executed on Linux amd64; other platforms should compare against the manifest.
Optional extension VAT validation requires a built extension and is separate
from the plain-SQL suite. No extension API or public SQL function changed.

## Sources and notices

The owner authorized DataZoo vocabulary reuse. Its frozen vocabulary was built
with Faker **40.6.0**, seed 42, Python hash seed 0. Record generation and checks
are SQL. Python is limited to one-off extraction and independent validation.
GLEIF retains legal entities only: DE/GENERAL/GmbH (including UG)/AG, no person
or contact fields. Founder names within corporate legal names identify entities.
Febrl is synthetic dataset1, not the real-person Krebsregister dataset; opaque
IDs replace source `rec-N-org`/`rec-N-dup-0`, whose membership is separate truth.

Retained notices: [Faker MIT](licenses/Faker-MIT.txt),
[GLEIF CC0](licenses/GLEIF-CC0.txt),
[recordlinkage BSD](licenses/recordlinkage-BSD-3-Clause.txt),
[Febrl ANUOS](licenses/Febrl-ANU-1.3.txt),
[BERT vocabulary Apache-2.0](licenses/BERT-Apache-2.0.txt).
Imported resources retain their own licenses rather than being relabeled MIT.


## Fresh, single-use order-note split: heldout2

`order_notes_heldout2.jsonl` and `order_notes_heldout2_windows.jsonl` use fixed
seed **20261219** in `tools/text_fixtures/heldout2.sql`. The original files and
seeds remain frozen. This split is reserved for **one final gate**, not tuning
or repeated post-processing experiments. It contains **220** notes, **122 EN /
98 DE**, **20 long** (16 positions each), **20 empty-gold** notes and **3,300**
UTF-8 byte spans. All rows carry `split='heldout2'`; fresh synthetic entity keys
are disjoint from both prior splits. This is a separate reserved population,
not another 50/50 assignment of existing business entities.

The destinations Bonn, Aachen, Freiburg, Heidelberg, Oxford, Bristol, Seattle
and Portland have new city/postcode/street vocabularies. Products include
flange adaptors, cable glands, sealing cord and shim strip, with new material
surface forms. Exact city, postcode, street, product and material surfaces
have no overlap with either older note split after NFC. Street names remain
new even after removing house numbers. Assertions compare actual lead-in,
negative and substantial sentence phrasing as well as template IDs; entity
IDs cannot overlap. Label order and early/middle/late address placement vary.
DN nominal diameters appear as both `DN 50` and `DN50`; other dimensions retain
realistic sizes and units.

Long notes contain **1,621–1,884** reference tokens. **17** of the 20 long notes
have **34** crossing spans in total. The exact same SQL tokenizer and window
rules are reused, and the independent tokenizer-only parity script verifies
all **660** notes across old and new files. No extraction model, embedding
model, gazetteer prediction or GLiNER2 inference was run on heldout2. No files
under `bench/text` or GLiNER2 tooling were read to design it. Wording is authored
from general commercial order language. Review samples are for the requested
fixture audit, not model development feedback.

### Unit annotation convention and frozen inconsistencies

A written abbreviation's **period belongs to the unit span**, including when
that same period terminates the sentence (the requested Duden D2 convention).
For example, `12 Stck. Kugellager` labels `Stck.`, `24 pcs. of ...` labels
`pcs.`, and sentence-final `Menge: 3 Ktn.` / `... je 5 Pkt.` label `Ktn.` /
`Pkt.` including the period. There is no extra sentence period after a dotted
abbreviation. SI symbols `kg`, `mm` and `m` contain **no abbreviation period**.
A sentence-ending punctuation mark following an SI symbol is outside its gold
span: in `Menge: 3 kg.` the unit is `kg`, not `kg.`. Ordinary unit words such as
`packs` likewise exclude sentence punctuation. Dimensions are separate spans;
this unit convention does not reclassify dimension substrings.

`unit_convention_audit.sql` checks the original bytes, reports discrepancies,
and never edits them. The existing fixtures have **104 annotation
inconsistencies**: **16 validation** and **88 heldout** unit spans omit an
immediately following written abbreviation period. They remain unchanged, and
`check.sql` pins these known counts explicitly rather than silently accepting a
new regression or repairing frozen evaluation gold. It also reports **52
validation / 102 heldout** undotted abbreviation spellings in the text itself;
these are distinct from a written period omitted from gold. There are no dotted
SI-symbol gold spans. Heldout2 has **zero** omitted written periods, dotted SI
spans or undotted abbreviation spellings among its **500 unit spans**.

When notes heldout2 was added in PR #158, the original 20 data payloads
remained byte-identical. The two note payload sizes are **444,785** and
**51,439** bytes. Both retain MIT licensing for authored
synthetic content, with the existing Apache-2.0 tokenizer vocabulary notice.

## Reserved heldout3 matching gate

**Historical:** the owner has now used this gate. Use heldout5 below for the next gate.

Heldout3 is reserved for **one gate of GTE-multilingual-base**, selected by the
owner before this data was created. No candidate-model output was read or run;
no files under `bench/text` or `spike/` were accessed. Review samples and
structural/shortcut assertions are the only diagnostics used in construction.
The original validation, heldout and heldout2 payloads remain frozen (the shared
`columns.csv` gains the new schemas). Do not use heldout3 for tuning.

The seven new files mirror heldout2 schemas and seed conventions, using choice
seed **20261223** and independent review seed **20261224**. Materials retain the
exact language × match × cross-language table above: 310 DE / 290 EN, 10% no-match,
**91 DE→EN** and **71 EN→DE**. There are 594 distinct descriptions and 259 matched
catalogue targets. As in heldout2, **request entities are new; catalogue entities
are shared**. All normalized query surfaces and 60 missing specification tuples
are disjoint from validation, heldout and heldout2. Missing tuples recombine
familiar components; the frozen catalogue SHA-256 is asserted.

Vendors retain 400 entities and exactly 15% duplicate groups, with 1–3 extra
observations each. Fresh authored company roots avoid exhausting the finite
original surname combinations. Birkenhafen Pumpen/Pumpenbau and Steinwiese
Lagertechnik supply the two hard-negative groups. All observed company-name
surfaces and entity IDs are checked against every earlier matching split,
including NFC, German transliteration, case and punctuation normalization.
Trade/legal-form, address and identifier conventions remain shared.

GLEIF retains 1,000 corporate references and balanced positives/negatives:
**32 aliases, 45 renames and 77 negatives**. At least 30 different entities have
alias positives. Alias/rename labels and set-Jaccard `token_overlap` have exactly
the heldout2 semantics; evaluate each positive stratum with the same 77-negative
pool. Audit fields and LEIs are not model inputs. Both endpoints resolve in the
new reference, and all LEIs and normalized legal/other-name surfaces are disjoint
from both older sources. Negatives share a city or legal form, with no shared
normalized name surface; distinct LEIs do not imply unrelated corporate groups.

The primary pinned query uses DE pages **26–40**, 200 records/page, `sort=lei`.
That range alone had too few aliases. A second pinned query adds
`filter[entity.otherNames]=GmbH`, pages **1–30**, also 200/page and `sort=lei`.
After the same corporate allowlist and prior-entity/name exclusions, select the
first **30 alias-bearing entities by LEI** from the combined pool, then fill
**970** from the primary pool in LEI order. Include all distinct source names
and one negative per positive. This explicit source-only quota changes the
alias/rename mixture; the result is not representative of German corporations.
The 45 pages have one golden copy (**2026-12-12 08:00 UTC**); retrieval date is
**2026-12-12**. The projected source is CC0 under the existing notice. Its SHA-256
is `6b657be8d27b0faecb11e83734af80f0b7bd5ec9aa056e46507cbebd6a8c2cbb`;
[provenance](../../../tools/text_fixtures/sources/gleif_heldout3_provenance.json)
records all URLs, selection, date and hash. Offline generation never refetches.

`check.sql` includes `check_match_heldout3.sql`: all earlier-split exclusions,
quotas, provenance, truth/schema checks and numeric-ID, unigram, marker-regex and
phone-only shortcut guards. It asserts **DE→EN ≥90** and **aliases ≥30** explicitly.
Two complete regenerations match across all 37 payloads; the 29 earlier payloads
other than the extended role manifest remain byte-identical. Both SHA256SUMS
manifests verify. No extension build or model evaluation is needed for these
internal fixture changes.

## Reserved heldout4 matching gate

**Historical: consumed. Use heldout5 below for the next gate.**

The table and construction audit in this section describe the **unchanged original 1,260-row group**. The [amendment](#heldout4-amendment-messy-specifications) adds a separately reported 480-row group.

Heldout2 and heldout3 matching have both been used. **Heldout4 is the next blind
gate for the owner-selected cross-language approach, covering embeddings and
reranking together.** It is not a tuning split. Generation used no model outputs,
embeddings or rerankers; no model reports or files under `bench/text`, `spike/`
or `../anofox-tabular-text-spike/` were opened. Existing deterministic fixture
shortcut assertions remain integrity guards, not candidate-model evaluation.

Choice seed **20261227**, independent review seed **20261228**. Neither reserved
development seed is used. SQL-only generation retains the heldout3 schemas and
noise helpers. `generate.sql` runs with one thread; checks and audit/review commands
use at most four. The material catalogue is unchanged and its SHA-256 is pinned.

| Material cohort | Requests | Unique catalogue keys | Requests per key |
|---|---:|---:|---:|
| EN→DE | 300 | 100 | Exactly 3 |
| DE→EN | 300 | 100 | Exactly 3 |
| Same-language EN | 300 | 200 | 100 keys once, 100 keys twice |
| Same-language DE | 300 | 200 | 100 keys once, 100 keys twice |
| No match | 60 | — | 30 EN, 30 DE; 60 fresh missing tuples |

A seeded ordering of each eligible key set is cycled evenly. All eligible keys
are covered, and per-key multiplicity differs by at most one within a cohort.
The 1,200 matched requests share all 300 catalogue keys overall. **A direction's
300 queries are not 300 independent target entities**: cross-language directions
have only 100 unique keys each; same-language groups have 200 each. Report query
and unique-key denominators together. Material entity IDs identify new requests,
not new catalogue entities. All normalized query surfaces and no-match component
tuples are disjoint from validation, heldout, heldout2 and heldout3.

### Construction strength audit

The four heldout3 noise choices are unchanged: typo, German transliteration,
selected product abbreviations, and unchanged product, each selected with
probability 1/4 by the fixed hash helper. The same typo operation/position helper
and four field layouts are used. Only request templates and three nonempty
suffixes per language were authored afresh; absence of a suffix remains the fourth
choice. New wording is checked against every earlier material request after
NFC/case/punctuation normalization. One reused phrase was caught by the red check
and replaced by a new phrase of the same token length before freezing.

`materials_noise_audit.sql` reconstructs each original ID permutation and selector.
Tokens are Unicode letter/digit runs counted with multiplicity, not model tokens.
Typos count selected operations that visibly changed the product. Reordered fields
means a departure from product/dimension/substance/specification order; all four
heldout2/3/4 layouts do so. The non-product-first share additionally distinguishes
layout mix. These are construction statistics, not difficulty or model scores.

| Split | Requests | Mean / median tokens | p10–p90 tokens | Typos | Reordered fields | Non-product-first |
|---|---:|---:|---:|---:|---:|---:|
| validation | 309 | 9.091 / 9 | 6–13 | 22.01% | 77.67% | 53.07% |
| heldout | 291 | 9.326 / 9 | 6–13 | 28.52% | 72.51% | 48.11% |
| heldout2 | 600 | 13.398 / 13 | 10–18 | 23.83% | 100.00% | 54.33% |
| heldout3 | 600 | 14.438 / 14 | 10–20 | 23.33% | 100.00% | 49.17% |
| heldout4 | 1260 | 14.979 / 15 | 10–20 | 25.40% | 100.00% | 50.48% |

Heldout4 versus heldout3: mean length **+0.541 tokens**, median **+1**, identical
p10–p90 **10–20**, typo share **+2.07 percentage points**, and non-product-first
share **+1.31 points**. Predeclared integrity bounds allow at most three tokens of
mean shift and five percentage points of typo/layout-rate shift; both pass.
No corruption was added or removed to make the gate easier or harder, and no
model result informed generation. These checks cannot establish equal model
performance or difficulty; the cohort proportions and target coverage intentionally
changed, and the original splits have shorter phrasing.

### Vendors and GLEIF

Vendors have **400 new entities / 521 observations**, with 60 duplicate groups
(15%) and 121 extra observations (1–3 per duplicated entity). Authored roots in
`vocab/heldout4_vendor_roots.csv` are MIT. Buchenstrom Pumpen/Pumpenbau and
Felsenrain Lagertechnik supply six hard-negative entities in two groups. Existing
country, address, legal-form, phone, identifier and duplicate-noise conventions
are retained. Entity IDs and normalized observed company names are disjoint from
all earlier matching splits, including German transliteration.

GLEIF has **1,000 new corporate LEIs / 148 pairs: 30 aliases, 44 renames,
74 negatives**. The alias cohort spans at least 30 different entities: 26 trading
or operating names and four alternative-language legal names. All distinct source
positive names are included with one sampled negative each. `pair_kind`,
`is_rename` and set-Jaccard `token_overlap` have the unchanged heldout3 meanings
and remain labels. Use the same 74-negative pool for each positive stratum.
Both endpoints resolve to the fresh reference. LEIs and normalized legal/other
name surfaces are excluded against all three previous source snapshots.
Negative pairs have distinct LEIs, no shared normalized source name, and a shared
city or legal form; they do not imply unrelated corporate groups.

The pinned primary query is DE legal address, **pages 41–50**, 200/page, `sort=lei`.
The alias-enrichment query adds `filter[entity.otherNames]=GmbH`, **pages 1–30**,
200/page, **`sort=-lei`**. Forty full pages, one golden-copy timestamp and unique
LEIs within each query are required. The queries may overlap each other or older
raw fetch ranges; the **selected snapshot** excludes all earlier entities/names.
After the DE/GENERAL/2HBR-or-6QQB allowlist and exclusions, choose the first 30
alias-bearing LEIs from the combined pool, then 970 primary-pool LEIs in sorted
order. This source-only quota is not population-representative.

Retrieval date **2026-12-12**, golden copy **2026-12-12 08:00 UTC**, license **CC0-1.0**.
[Provenance](../../../tools/text_fixtures/sources/gleif_heldout4_provenance.json)
records all URLs, selection, timestamp and projected-source SHA-256:
`a4a5dd271ccc4b5d613b9a4a2391e453515235880bfd5a8cffc4847571f51905`.
Only the existing corporate field allowlist is saved; no raw API pages or
contact/officer fields are committed. Offline regeneration never refetches.

### Verification

`check.sql` includes `check_match_heldout4.sql` and the reusable material cohort
contract `check_materials_heldout4.sql`. Checks cover exact quotas, all eligible
keys and balanced multiplicity, every earlier-split exclusion, fresh wording,
noise consistency, exact schemas/roles, GLEIF provenance and labels, shortcut
guards and the 2 MB per-payload cap. Red probes rejected the old 600-row split,
a missing request, a flipped directional label, uneven target reuse and reused
wording; the corrected fixtures pass with `check.sql` exit 0.

Two final complete offline regenerations are byte-identical across all **44
payloads before the amendment**. All **36 earlier payloads** retain their hashes; only the required
shared `columns.csv` manifest changes, extending 270 to 319 rows without changing
any earlier column role. All earlier source hashes remain unchanged. Both
SHA256SUMS manifests verify. Review samples use seed 20261228 and contain 20
complete rows per new payload (all six hard-negative rows). No extension API or
runtime code changed; no build, inference or model evaluation was performed.

## Heldout4 amendment: messy specifications

Materials now contain **1,740 requests in two separate groups**. Never pool their
reported results or denominators:

| Group | EN→DE | DE→EN | Same-language EN | Same-language DE | No match |
|---|---:|---:|---:|---:|---:|
| Original | 300 (100 keys) | 300 (100 keys) | 300 (200 keys) | 300 (200 keys) | 60 |
| Messy specification | 120 (78 keys) | 120 (77 keys) | 120 (88 keys) | 120 (85 keys) | 0 |

The original **1,260 requests and case rows remain byte-identical** as the first
rows of their existing CSVs, including unchanged headers. The original request
prefix is 269,200 bytes, SHA-256
`39c577a63180c7fc99244e9e357f54f9b5e99c0825aa7240e4fc34038a8cdfaf`;
the case prefix is 73,159 bytes, SHA-256
`9a123a4909334152d9bf5df477ec9caa6703eb37cb10af331c6bbbe8616aaeb6`.
Both are asserted directly in SQL. Appended IDs are `H4M1261`–`H4M1740`, shuffled
with new choice seed **20261229**; review seed **20261230**. The first 1,260 IDs
and seed 20261227 are unchanged. Shared catalogue targets remain intentional;
repeated keys are not independent observations. Vendor/GLEIF payloads and all
external sources are unchanged.

Every appended request receives **exactly one kind**, with **30 per kind per
directional group**, hence 120 of each kind. Kind/notation/omission and rendered
specification fields live only in `materials_spec_heldout4_truth.csv` (480 rows,
seven label-only columns); they never enter the request input schema. The existing
cases file appends ordinary canonical matched tuples without changing its schema.

| Kind | Construction | Fixed subtypes per direction |
|---|---|---|
| `reformatted` | Same numerical values with different spelling/spacing | 5 each: `DN 50`, `DN-50`, opposite decimal style, `PN 16`, spaced `x`/`×` dimensions, removed space before units |
| `equivalent` | Equivalent nominal notation or exact unit conversion | 10 each: PN→nominal bar shorthand, DN→NPS inches, millimetre length→metres |
| `omitted` | Entire specification field omitted, including its connector | 30; product + material + dimension uniquely identify the gold entry |
| `extra_number` | One labelled, irrelevant quantity, position, or date | 10 of each; dimensions/specification are unchanged |

Formatting/equivalence changes exactly one of the displayed dimension or
specification fields. Product-name typo/transliteration/abbreviation choices,
field layouts and suffixes retain the original noise conventions, with the new
seed. Omitted specifications have no placeholder. Extra numbers are explicitly
labelled as quantity/position/date, outside the specification fields.

The finite DN↔NPS table follows the [Service Metal nominal-size reference](https://servicemetal.net/wp-content/uploads/pdfs/NPS-DN-and-Pressure-Class-PN.pdf):
DN15/20/25/32/40/50/65/80/100/125/150 map respectively to NPS
1/2, 3/4, 1, 1 1/4, 1 1/2, 2, 2 1/2, 3, 4, 5, 6 inches. This is a nominal-size
lookup for valve/pipe entries, not multiplication by 25.4 or a measured diameter.
PN→bar is this fixture's purchasing shorthand for the nominal-pressure field,
not a design/operating-pressure guarantee. Actual length examples use the existing
catalogue's `L=6000 mm` as `L=6.0 m` / `L=6,0 m`; no 600 mm catalogue entry is
invented. Independent normalization probes also verify `0,6 m = 600 mm` and reject
`0,6 m = 6000 mm` and fractional-millimetre rounding loss.

### Semantic checks and separate noise audit

`check_match_heldout4.sql` invokes `check_materials_spec_heldout4.sql`. It first
binds the truth fields to the actual input by reconstructing the complete
rendered request. It then independently normalizes the dimension and specification
values and compares them with canonical catalogue truth. Formatting/notation
changes therefore cannot hide altered numbers in an unverified sidecar. Omission
checks count **all 300 catalogue entries**, not just the language-eligible keys:
all 120 rows retain exactly one candidate, and that candidate is the gold key.
The checks also enforce one edit kind, exact subtype quotas, label-only audit
roles, original byte prefixes and exact-surface separation from the original
group. Punctuation normalization can intentionally collapse a reformatted request
onto an original surface; these remain distinct input bytes with consistent gold.

`materials_noise_audit.sql`, `summary.sql` and `examples.sql` always distinguish
`original` and `messy_specification`. The historical five-split comparison above
continues to describe the original group only.

| Heldout4 group | Rows | Mean / median tokens | p10–p90 | Visible typos | Reordered fields | Non-product-first |
|---|---:|---:|---:|---:|---:|---:|
| Original | 1,260 | 14.979 / 15 | 10–20 | 25.40% | 100% | 50.48% |
| Messy specification | 480 | 15.606 / 15 | 10–22 | 26.67% | 100% | 52.71% |

These are source-text construction statistics, not embedding/reranking scores.
The amendment intentionally adds specification noise; its kind cohorts have
91 / 94 / 101 / 97 unique targets for equivalent / extra-number / omitted /
reformatted respectively. See the summary for per-kind directional denominators.

### Amendment validation

Red first: the new cardinality assertion rejected the unamended 1,260-row data.
Further in-memory mutation probes reject a wrong DN, a tenfold length error,
fractional-millimetre loss, and an ambiguous omitted-spec motor. The value-error
probes update both the audit fields and the actual rendered input coherently,
so normalization—not a mismatched sidecar—must detect them. Valid data passes.

Two final regenerations match across **45 payloads**. All earlier non-material
payloads and all sources retain their hashes; only the two material files are
appended and `columns.csv` grows from 319 to **326** rows. All prior roles remain
unchanged. Both manifests verify and every payload remains below 2 MB. Original
row bytes are independently checked against the pre-amendment copies. No models,
model results, commits, pushes or uploads were used; at most four threads.

The pre-existing intermittent window-crossing assertion in
`check_revised.sql:107` is **unchanged**, with no bypass, retry-until-pass loop,
or altered execution setting added for it. It remains part of the full check.

## Reserved heldout5 matching gate

Heldout4, including its messy-specification amendment, is consumed. Heldout5 is
fresh for the next joint embedding/reranking gate. No model, exam, benchmark or
spike output was opened, and no matching scores were computed. Construction
uses DuckDB 2.0.1 SQL only, seed **20261231**, messy-specification seed
**20270102**, and review seed **20270103**. Unlike earlier splits, even the
vocabulary/identifier/typo helpers use the fresh choice seed, via
`heldout5_macros.sql`; all older helper definitions and payloads stay frozen.
Neither reserved development seed (719384620571 or 817263940521) is used.

### Materials and construction noise

There are **1,740 requests** against the unchanged 300-key catalogue. Always
report the **1,260 original-style requests** and **480 messy-specification
requests** separately. The former contains four 300-query matched directions
and 30 no-matches in each language. Every cross-language direction covers its
100 eligible keys exactly three times; each same-language direction covers its
200 keys once or twice. Repeated keys are not independent observations. Matched
catalogue targets were used before by design; novelty applies to request
entities and normalized surfaces, not to the shared reference entities.

The messy group has 120 requests per direction: 30 reformatted, 30 equivalent
notation, 30 unique-field omissions, and 30 extra irrelevant numbers. Only
`materials_spec_heldout5_truth.csv` records kind/notation/rendered fields and
omission; those seven columns are labels. Each request changes exactly one
specification kind, on top of the original product/layout/suffix noise.
Eligible targets cycle evenly within each direction and notation subtype;
subtypes have different eligibility sets, so their combined key counts are
reported rather than treated as independent samples.

Reformatting covers DN spacing/hyphens, decimal comma/point, PN spacing,
spaced x or × dimensions, and unit spacing. Equivalent notation covers PN/bar,
the same finite standard DN/NPS nominal-size lookup as heldout4 (not a measured
inch-to-mm diameter conversion), and 6000 mm → 6.0/6,0 m. Omission drops the
specification field and its connector only when product, substance and dimension
identify exactly one of **all 300 catalogue entries**. Extra numbers are explicitly
an order quantity, document position or requisition date. Their English/German
phrasings, as well as all request templates and suffixes, are checked absent
from every earlier request split. Shared numeric conventions themselves are
intentionally preserved from heldout4.

Only 34 unused no-match tuples remained under heldout4's coupled
substance/dimension-donor rule. To obtain 60 disjoint no-matches, heldout5 draws
those two familiar components independently within the same material group,
keeping product and specification coupled. All components still occur in the
catalogue, and the complete tuples are absent from the catalogue and every
prior split. This is a necessary expansion of the recombination pool, not
model-driven difficulty tuning.

The same audit counts Unicode letter/digit tokens with multiplicity, visible
product typos, and reordered fields. Four-way hash selectors and corruption
operators are unchanged. Before generation, the comparison bounds were fixed
at ≤3 mean tokens and ≤5 percentage points for typo/non-product-first rates
versus heldout4, separately for the two groups; reordered-field shares must
match. All pass. The fresh seed has 48 abbreviation selections in the same-EN
original cohort; the presence check requires all four choices, rather than
copying heldout4's incidental ≥50 count. The probability remains one quarter.
No seed was changed to tune the resulting audit. These source-only statistics
support comparable construction noise; they cannot prove equal model difficulty.

|    request_group    |  direction  | requests | unique_keys |
|---------------------|-------------|---------:|------------:|
| messy_specification | DE -> EN    | 120      | 75          |
| messy_specification | EN -> DE    | 120      | 77          |
| messy_specification | same DE     | 120      | 94          |
| messy_specification | same EN     | 120      | 92          |
| original            | DE -> EN    | 300      | 100         |
| original            | EN -> DE    | 300      | 100         |
| original            | no-match DE | 30       | 0           |
| original            | no-match EN | 30       | 0           |
| original            | same DE     | 300      | 200         |
| original            | same EN     | 300      | 200         |
|     kind     | requests |
|--------------|---------:|
| equivalent   | 120      |
| extra_number | 120      |
| omitted      | 120      |
| reformatted  | 120      |
|   split    |     audit_group     | requests | mean_tokens | median_tokens | p10_tokens | p90_tokens | typo_selected_share | actual_typo_share | reordered_fields_share | non_product_first_share |
|------------|---------------------|---------:|------------:|--------------:|-----------:|-----------:|--------------------:|------------------:|-----------------------:|------------------------:|
| heldout    | original            | 291      | 9.326       | 9.0           | 6          | 13         | 0.2852              | 0.2852            | 0.7251                 | 0.4811                  |
| heldout2   | original            | 600      | 13.398      | 13.0          | 10         | 18         | 0.2383              | 0.2383            | 1.0                    | 0.5433                  |
| heldout3   | original            | 600      | 14.438      | 14.0          | 10         | 20         | 0.2333              | 0.2333            | 1.0                    | 0.4917                  |
| heldout4   | messy_specification | 480      | 15.606      | 15.0          | 10         | 22         | 0.2667              | 0.2667            | 1.0                    | 0.5271                  |
| heldout4   | original            | 1260     | 14.979      | 15.0          | 10         | 20         | 0.254               | 0.254             | 1.0                    | 0.5048                  |
| heldout5   | messy_specification | 480      | 15.667      | 15.0          | 10         | 22         | 0.2583              | 0.2583            | 1.0                    | 0.5167                  |
| heldout5   | original            | 1260     | 15.029      | 15.0          | 10         | 20         | 0.2698              | 0.2698            | 1.0                    | 0.4913                  |
| validation | original            | 309      | 9.091       | 9.0           | 6          | 13         | 0.2201              | 0.2201            | 0.7767                 | 0.5307                  |
| entities | observations | duplicate_entities | positive_observation_pairs | negative_observation_pairs |
|---------:|-------------:|-------------------:|---------------------------:|---------------------------:|
| 400      | 521          | 60                 | 201                        | 135259                     |
| pair_kind |            name_type            | pairs | entities |
|-----------|---------------------------------|------:|---------:|
| alias     | ALTERNATIVE_LANGUAGE_LEGAL_NAME | 6     | 6        |
| alias     | TRADING_OR_OPERATING_NAME       | 54    | 50       |
| negative  | SAMPLED_NEGATIVE                | 214   | 168      |
| rename    | PREVIOUS_LEGAL_NAME             | 154   | 125      |
| rows |
|-----:|
| 382  |

The noise table includes every earlier material split for comparison. Vendor
negative observation pairs above are the complete unordered record-pair
universe minus positive pairs; they are not a sampled evaluation result.

### Vendors

**400 new entities, 521 observations**, with 60 duplicate entities (15%) and
121 additional observations, yielding **201 positive unordered record pairs**
and **135,259 negative pairs** in the full pair universe. Six curated entities
make seven hard-negative entity pairs (six near-name pairs plus one same-name,
different-city pair). New authored roots are in
`tools/text_fixtures/vocab/heldout5_vendor_roots.csv` (MIT); curated roots are
Kastanienbogen and Quellkristall. Country mix, identifier/checksum rules, missing
fields, moves, switchboards and duplicate-noise operators follow heldout4.
Normalized company names, record IDs and entity IDs are disjoint from all
previous vendor splits. Existing vocabulary for countries, streets and trades
is shared; authored company roots are fresh.

### GLEIF source and labels

**1,000 DE corporations**, **214 positive / 214 negative pairs**. Alias power is
**60 positives across 56 entities**: 54 `TRADING_OR_OPERATING_NAME` pairs across
50 entities and 6 `ALTERNATIVE_LANGUAGE_LEGAL_NAME` pairs across 6 entities.
There are 154 `PREVIOUS_LEGAL_NAME` positives across 125 entities. Every positive
retains its exact GLEIF name and `name_type`; `is_rename` means only that GLEIF
records a previous legal name. `pair_kind` is alias/rename/negative solely from
that source relationship. The schema-compatible `token_overlap` column is
**NULL throughout**. No resemblance, overlap or opaque-alias classification was
computed: that belongs to the separately frozen rule. Negatives have source
`SAMPLED_NEGATIVE`, different LEIs, a shared city or legal form, and no shared
normalized legal/other-name surface.

The fetch projects public CC0-1.0 GLEIF data retrieved **2026-12-15**, golden copy
**2026-12-15 00:00 UTC**. The pinned 144 URLs are in
[`gleif_heldout5_queries.sql`](../../../tools/text_fixtures/gleif_heldout5_queries.sql)
and the [provenance JSON](../../../tools/text_fixtures/sources/gleif_heldout5_provenance.json):
DE primary pages 16–50, `sort=-lei`; DE alphabetical pages 1–50,
`sort=entity.legalName,lei`; and DE `otherNames` query pages for GmbH (1–39),
AG (1–3), Gesellschaft (1–3), Holding (1–3), Deutschland (1–2), and single pages
for Limited, Company, G.m.b.H., Germany, Services, International, Technik,
Industrie and Verwaltung. Page size is 200; terminal pages may be shorter.
The 10,000-record API pagination limit prevented extending the primary query
past page 50. Selection retains DE GENERAL corporations with legal form 2HBR
or 6QQB and excludes all four earlier source snapshots by LEI **and** normalized
legal/other-name surfaces. The final pool offered 62 aliases across 58 fresh
entities. In LEI order, entities are retained until at least 60 distinct alias
pairs are reached (56 entities here), with all their recorded names; 944 primary
entities fill the snapshot to 1,000. No name-resemblance rule is involved.

Projected snapshot SHA-256: `060dfb63f99037fbda253d2b22f4c4b352c837f4f6ff9f3c33d428e15596fae1`.
Raw API pages are transient; the checked-in JSONL and provenance replay offline.
The source allowlist excludes natural-person entities, as in heldout4.

### Verification and use

```sh
duckdb -no-agent < tools/text_fixtures/generate.sql
duckdb -no-agent < tools/text_fixtures/check_match_heldout5.sql
sha256sum -c test/data/text/SHA256SUMS
sha256sum -c tools/text_fixtures/sources/SHA256SUMS
duckdb -no-agent < tools/text_fixtures/summary_heldout5.sql
duckdb -no-agent < tools/text_fixtures/examples_heldout5.sql
```

The standalone check is score-free and included by `check.sql`. It proves exact
quotas, balanced key exposure, all earlier-split disjointness, source fidelity,
fresh wording, role/schema separation and the construction audit. Specification
truth must reconstruct the actual input before normalization equality is used;
omissions must have exactly one remaining catalogue candidate. Known-value
probes reject wrong DN/NPS values, a tenfold length error, and small non-equivalent
length changes. GLEIF checks pin the URL list, retrieval date, golden copy and
snapshot hash, exact source-positive coverage, and the ≥60 alias quota.

Red first: before generation, the new check exited 1 on missing heldout5 files.
Isolated damaged copies then failed for a missing request, wrong DN, tenfold
metre error (both actual input and truth changed together), ambiguous omission,
59 remaining aliases, a prior vendor name and a prior request surface. Restored
files pass with exit 0. No checked-in payload was damaged for these probes.
Two final offline regenerations are byte-identical across all **53 payloads**.
All **44 earlier payloads** other than the shared `columns.csv` remain identical,
as do all **10 earlier source files**. Removing new manifest rows reconstructs
its old hash exactly; it now has **382 rows** (56 new). All payloads and both new
source files are ≤2 MB. Both SHA256SUMS manifests verify.

`check_revised.sql` is untouched. The full legacy `check.sql` and `summary.sql`
were not executed in this blind task because they compute historical matching
baselines; only the standalone structural checks and source audit were run.
No extension/API behavior changed, so extension builds and API snippet tests
are outside this fixture-only change. Nothing was committed, pushed or uploaded.
