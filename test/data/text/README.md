# EN/DE text-model fixtures

Internal test inputs for embedding, matching, extraction, dedupe, catalogue
mapping and semantic column typing. Generated with plain **DuckDB 2.0.1**,
original seed **20261211**, notes heldout2 seed **20261219**, matching heldout2
seed **20261221**, matching heldout3 seed **20261223**; no extension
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
**20261224** for heldout3 matching.

## Files, licenses and gold

Every file below regenerates with `generate.sql`. Synthetic output and ordering
use seed 20261211 (notes heldout2: 20261219; matching heldout2: 20261221; matching heldout3: 20261223,
with existing seed-20261211 vocabulary/identifier helpers). External snapshots replay pinned bytes: original GLEIF was fetched
2026-12-11 (golden copy 08:00 UTC); Febrl comes from recordlinkage 0.16 revision
`b93d97641952f8c85106be5794ca93b1f1298fbc`. Snapshot sampling has no random seed;
ID/split/negative-pair construction uses the same fixed generator seed.
Heldout2 GLEIF was fetched **2026-12-12**, golden copy **00:00 UTC**;
heldout3 was fetched **2026-12-12**, golden copy **08:00 UTC**.
All **37 payload files** are below 2 MB; largest: **813,693 bytes**.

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
| columns.csv | 270 | Generated schema-role registry, MIT | input / label / metadata for every payload column except this manifest itself |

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

|         fixture          |   split    | rows |          language_counts           |
|--------------------------|------------|-----:|------------------------------------|
| customers_heldout        | heldout    | 80   | CS=8, DE=54, EN=12, IT=3, PL=3     |
| customers_heldout_b      | heldout    | 60   | CS=4, DE=37, EN=10, IT=6, PL=3     |
| customers_heldout_c      | heldout    | 60   | CS=4, DE=38, EN=8, IT=4, PL=6      |
| customers_mixed          | heldout    | 75   | CS=7, DE=49, EN=11, IT=5, PL=3     |
| customers_mixed          | validation | 75   | CS=4, DE=56, EN=9, IT=4, PL=2      |
| febrl1                   | heldout    | 512  | EN=512                             |
| febrl1                   | validation | 488  | EN=488                             |
| gleif_de_pairs           | heldout    | 138  | und=138                            |
| gleif_de_pairs           | validation | 176  | und=176                            |
| gleif_de_pairs_heldout2  | heldout2   | 248  | und=248                            |
| gleif_de_pairs_heldout3  | heldout3   | 154  | und=154                            |
| gleif_de_sample          | heldout    | 496  | und=496                            |
| gleif_de_sample          | validation | 504  | und=504                            |
| gleif_de_sample_heldout2 | heldout2   | 1000 | und=1000                           |
| gleif_de_sample_heldout3 | heldout3   | 1000 | und=1000                           |
| materials_messy          | heldout    | 291  | DE=134, EN=157                     |
| materials_messy          | validation | 309  | DE=176, EN=133                     |
| materials_messy_heldout2 | heldout2   | 600  | DE=310, EN=290                     |
| materials_messy_heldout3 | heldout3   | 600  | DE=310, EN=290                     |
| order_notes              | heldout    | 230  | DE=108, EN=122                     |
| order_notes              | validation | 210  | DE=100, EN=110                     |
| order_notes_heldout2     | heldout2   | 220  | DE=98, EN=122                      |
| vendors                  | heldout    | 413  | CS=40, DE=267, EN=59, IT=26, PL=21 |
| vendors                  | validation | 400  | CS=24, DE=290, EN=51, IT=23, PL=12 |
| vendors_heldout2         | heldout2   | 517  | CS=27, DE=360, EN=63, IT=42, PL=25 |
| vendors_heldout3         | heldout3   | 511  | CS=32, DE=355, EN=52, IT=30, PL=42 |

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

Two full regenerations match SHA-256 for all 37 payloads. Reproducibility was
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
