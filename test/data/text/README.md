# EN/DE text-model fixtures

Internal test inputs for embedding, matching, extraction, dedupe, catalogue
mapping and semantic column typing. Generated with plain **DuckDB 2.0.1**,
original seed **20261211**, fresh heldout2 seed **20261219**; no extension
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
long-note samples. The review seed is **20261212** for existing fixtures and **20261220** for heldout2.

## Files, licenses and gold

Every file below regenerates with `generate.sql`. Synthetic output and ordering
use seed 20261211 (heldout2: 20261219). External snapshots replay pinned bytes: GLEIF was fetched
2026-12-11 (golden copy 08:00 UTC); Febrl comes from recordlinkage 0.16 revision
`b93d97641952f8c85106be5794ca93b1f1298fbc`. Snapshot sampling has no random seed;
ID/split/negative-pair construction uses the same fixed generator seed.
All **23 payload files** are below 2 MB; largest: **813,693 bytes**.

| File | Rows | Source and license | Gold / duplicate counts |
|---|---:|---|---|
| vendors.csv | 813 | Authorized DataZoo/Faker vocabulary + SQL, MIT | 620 entities; 93 (15%) with 1–3 extra variants; 193 extra observations |
| vendors_truth.csv | 813 | Synthetic entity registry, MIT | Complete record_id → entity_id |
| vendors_hard_negatives.csv | 12 | Authored challenge groups, MIT | Two groups per split, six entities each split |
| materials_catalogue.csv | 300 | DataZoo material phrases + authored valves/pipes, MIT | 50 per group; 100 bilingual, 100 EN-only, 100 DE-only |
| materials_messy.csv | 600 | SQL invoice/PR templates, MIT | 540 matched, 60 NULL; 300 targets covered; 162 cross-language mappings |
| materials_cases.csv | 600 | Synthetic specification truth, MIT | Component tuples and corruption families; label-only audit |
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
| febrl1.csv | 1,000 | Synthetic dataset1, BSD-3-Clause + ANU notice | 500 entities, exactly two observations each; opaque IDs |
| febrl1_truth.csv | 1,000 | Febrl source membership, same notices | Complete record_id → entity_id |
| columns.csv | 172 | Generated schema-role registry, MIT | input / label / metadata for every payload column except this manifest itself |

## Inputs, splits and leakage

**Only columns marked `input` in [columns.csv](columns.csv) may be model
features.** IDs, splits, languages, cross-language flags, type truth, spans,
entity IDs, GLEIF pair labels/rename flags and other audit fields are excluded.
Use IDs only to join predictions back to truth. Do not train on generator
vocabularies, source snapshots, sidecars or fixture-generation code.

`entity_split(domain,key)` uses a 50/50 hash threshold, not an exact row quota.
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

<!-- Split table is refreshed from summary.sql. -->

|       fixture       |   split    | rows |          language_counts           |
|---------------------|------------|-----:|------------------------------------|
| customers_heldout   | heldout    | 80   | CS=8, DE=54, EN=12, IT=3, PL=3     |
| customers_heldout_b | heldout    | 60   | CS=4, DE=37, EN=10, IT=6, PL=3     |
| customers_heldout_c | heldout    | 60   | CS=4, DE=38, EN=8, IT=4, PL=6      |
| customers_mixed     | heldout    | 75   | CS=7, DE=49, EN=11, IT=5, PL=3     |
| customers_mixed     | validation | 75   | CS=4, DE=56, EN=9, IT=4, PL=2      |
| febrl1              | heldout    | 512  | EN=512                             |
| febrl1              | validation | 488  | EN=488                             |
| gleif_de_pairs      | heldout    | 138  | und=138                            |
| gleif_de_pairs      | validation | 176  | und=176                            |
| gleif_de_sample     | heldout    | 496  | und=496                            |
| gleif_de_sample     | validation | 504  | und=504                            |
| materials_messy     | heldout    | 291  | DE=134, EN=157                     |
| materials_messy     | validation | 309  | DE=176, EN=133                     |
| order_notes         | heldout    | 230  | DE=108, EN=122                     |
| order_notes         | validation | 210  | DE=100, EN=110                     |
| order_notes_heldout2 | heldout2 | 220 | DE=98, EN=122 |
| vendors             | heldout    | 413  | CS=40, DE=267, EN=59, IT=26, PL=21 |
| vendors             | validation | 400  | CS=24, DE=290, EN=51, IT=23, PL=12 |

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

Two full regenerations match SHA-256 for all 23 payloads. Reproducibility was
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

The original 20 data payloads are byte-identical to their pre-change snapshots;
only the role manifest and overall checksum manifest grow. New payload sizes
are **444,785** and **51,439** bytes. Both retain MIT licensing for authored
synthetic content, with the existing Apache-2.0 tokenizer vocabulary notice.
