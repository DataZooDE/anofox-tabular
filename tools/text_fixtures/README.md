# Deterministic EN/DE text fixtures

Internal development tooling, **not an extension API**. The record generator is
DuckDB SQL: scalar macros in `macros.sql`, vocabulary tables in `vocabulary.sql`,
and the ordered exports in `generate.sql`. There is no Python record generator,
Faker runtime, network call, or `random()` in the generation path.

## Regenerate and validate

Run from the repository root with **DuckDB v2.0.1** (validated build
`8d78114e90`, Linux amd64). A local `build/release/duckdb` works, as does a
standalone `duckdb` of that version. Only the bundled JSON extension is loaded.
The checked-in output directory must exist; it exists in a normal checkout.

```sh
duckdb -no-agent < tools/text_fixtures/generate.sql
duckdb -no-agent < tools/text_fixtures/check.sql
duckdb -no-agent < tools/text_fixtures/examples.sql
```

If only the Python package is available, this adapter executes exactly the same
SQL, expanding the CLI's `.read` directives and ignoring `.bail on`. It contains
no generation logic. Use **uv**, not pip:

```sh
uv run --with duckdb==2.0.1 python -c '
from pathlib import Path
import duckdb
def sql(path):
    return "\n".join(sql(line[6:]) if line.startswith(".read ") else line
                     for line in Path(path).read_text().splitlines()
                     if not line.startswith(".bail "))
# Separate connections: check.sql recreates tables that generate.sql leaves behind.
duckdb.connect().execute(sql("tools/text_fixtures/generate.sql"))
duckdb.connect().execute(sql("tools/text_fixtures/check.sql"))
'
```

The fixed record seed is **20261211**; the independent review-sample seed is
**20261212**. Every pseudorandom choice uses `hash(hash(seed::BIGINT,
entity_id::BIGINT, field::VARCHAR, k::BIGINT)) % n`. The second hash scrambles
combined-hash low bits so language, typo, order and digit choices are not
correlated when vocabulary sizes are powers of two. Enumerated material
specifications and country vocabularies have explicit ordering. Every exported
CSV and JSONL query has `ORDER BY`; note segments use `WITH ORDINALITY` and
ordered aggregations. There is no clock-dependent generation. Dates are based
on **2027-01-01**, not today. Threads and timezone are fixed.

DuckDB's hash algorithm is not a cross-version contract: the generator rejects
other versions. Fixed types, ordered output and fixed UTF-8 vocabularies avoid
platform-dependent choices; reproducibility has been verified twice on Linux
amd64, not yet executed on other platforms. Check another platform against the
committed manifest rather than assuming a different DuckDB build is equivalent.

```sh
sha256sum test/data/text/*.csv test/data/text/*.jsonl > /tmp/text-before.sha256
duckdb -no-agent < tools/text_fixtures/generate.sql
sha256sum test/data/text/*.csv test/data/text/*.jsonl > /tmp/text-after.sha256
diff -u /tmp/text-before.sha256 /tmp/text-after.sha256
sha256sum -c test/data/text/SHA256SUMS
```

`check.sql` fails with `error()` and a nonzero CLI exit status. It checks sizes,
counts, duplicate groups, hard negatives, catalogue coverage, NULL mappings,
non-overlapping UTF-8 spans, semantic column truth, GLEIF pair completeness, and
opaque Febrl IDs and separate duplicate truth. Assertion errors include observed values. It also checks IBAN lengths/MOD 97 and German VAT checksums.

An optional extension integration check is separate from the plain-SQL tests:

```sh
DATAZOO_DISABLE_TELEMETRY=1 duckdb -unsigned \
  -cmd "LOAD 'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension';" \
  < tools/text_fixtures/check_extension.sql
```

It uses `vat_is_valid_syntax` on DE/AT/PL/CZ/IT vendor VATs. The extension has no
public SQL IBAN validator, so `check.sql` implements the checksum check. The optional integration requires a built extension.
No C++ or extension API code changes, build or model download are required.

## Vocabulary provenance

`vocab/words.csv` ports the company/legal-form, surname, given-name and street
vocabularies used by DataZoo's `erpl-sap-demo/abap/zcl_ffd_faker.clas.abap`.
The frozen ABAP vocabulary comes from `tools/faker_vocab.py`, **Faker 40.6.0,
seed 42**, with Python hash seed 0. No Faker dependency is needed to reproduce
these fixtures. Owner permission to reuse the vocabularies was supplied with
this task; the port and synthetic output are MIT, retaining Faker's MIT notice.

The one-off extractor can be rerun against the same source checkout:

```sh
uv run tools/text_fixtures/extract_vocab.py /path/to/erpl-sap-demo
```

It only writes small vocabulary CSVs and source checksums. It reads the ABAP
faker, material generator, generated vocabulary, Python vocabulary builder,
and all 21 `seed/*.json` files. Exact source SHA-256 values are recorded in
`vocab/source_sha256.json`. It does not import/run the source Python builder.

- Company names follow surname + supplier trade + local legal form.
- House-number suffixes, reserved `.example` email slugs, VAT checksum logic and
  IBAN letter expansion/MOD 97 follow the ABAP faker; AT/CH/GB are extensions.
- The material vocabulary ports EN/DE pump families, bearings, shaft seals,
  O-rings, electric motors and material characteristics. Bearing 6204 uses the
  source's **20x47x14 mm**, not a shaft-seal dimension.
- Valves/pipes and their DN/PN/wall/length combinations are new synthetic
  extensions. The source's FR phrases are not needed for this EN/DE lane.
- AT/CH reuse German words; GB reuses English names/trades with a small British
  street list. `locations.csv` uses curated city/postcode pairs instead of the
  original builder's independently sampled postcode values.
- All contact people are fictitious combinations from Faker vocabularies.
  Addresses and account identifiers are synthetic; checksum validity does not
  imply a real/registered account, VAT, company, phone number or address.

## Refresh external snapshots (intentional, online)

Normal regeneration **never refreshes** the external sources. A GLEIF refresh
is expected to change bytes. `fetch_gleif.sql` uses `read_json` + `httpfs`, rejects
mixed golden-copy timestamps, sorts by LEI, filters to DE/GENERAL/GmbH (including UG) or AG
(legal-form codes 2HBR/6QQB), and retains the first 1,000 corporations. It writes
only allowed entity fields, never officer/contact/person fields. The sample is
alphabetically selected by LEI, not representative of the German economy.

```sh
duckdb -no-agent < tools/text_fixtures/fetch_gleif.sql
duckdb -no-agent < tools/text_fixtures/fetch_febrl.sql
duckdb -no-agent < tools/text_fixtures/generate.sql
duckdb -no-agent < tools/text_fixtures/check.sql
```

`httpfs` must be installed for online refresh (run `INSTALL httpfs` once if
needed). The initial GLEIF download used curl because sandboxed DuckDB could
not resolve API DNS. The same SQL accepts local downloaded pages:

```sh
for page in $(seq 1 10); do
  curl -fLsS --retry 3 "https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=${page}&sort=lei" \
    -o "/tmp/text-gleif-page-${page}.json"
done
duckdb -no-agent -cmd "SET VARIABLE gleif_input=['/tmp/text-gleif-page-*.json'];" \
  < tools/text_fixtures/fetch_gleif.sql
```

The saved source `sources/gleif_de.jsonl` is already projected to corporate
fields and accompanied by fetch date and golden-copy metadata. Its original
fetch date is **2026-12-11**, golden copy **2026-12-11 08:00 UTC**.
GLEIF LEI reference data are [CC0 1.0](https://www.gleif.org/en/meta/lei-data-terms-of-use).

The Febrl source is `recordlinkage==0.16`'s synthetic `dataset1.csv`, verified
against immutable revision `b93d97641952f8c85106be5794ca93b1f1298fbc`.
`fetch_febrl.sql` downloads the original bytes with `read_blob`/`COPY FORMAT BLOB`;
`generate.sql` removes delimiter-padding whitespace, maps blanks to NULL,
assigns opaque hash-ordered `record_id` values, and exports entity membership
only in `febrl1_truth.csv`. Original field values and corruption patterns are preserved. It is the synthetic Febrl dataset, **not** the real-person
Krebsregister dataset also supplied by recordlinkage.

Keep the original [ANUOS 1.3 notice](../../test/data/text/licenses/Febrl-ANU-1.3.txt)
and [recordlinkage BSD-3-Clause notice](../../test/data/text/licenses/recordlinkage-BSD-3-Clause.txt).
Imported snapshots retain their own terms; they are not relabeled MIT. The ANU
notice was retrieved from the [preserved original license](https://github.com/Rehket/FEBRL/blob/master/LICENSE.old).

After an intentional source refresh, review changes and update the counts,
`test/data/text/SHA256SUMS`, `tools/text_fixtures/sources/SHA256SUMS`, and review
examples. Do not silently replace golden snapshots while running tests.

## Revised fixture design: locale, split, Unicode and long inputs

The current outputs and exact counts are documented in
[`test/data/text/README.md`](../../test/data/text/README.md). There are 30 payload files, including three held-out customer schemas,
truth/role sidecars and `order_notes_windows.jsonl`. `summary.sql` reports row counts by split and
language; `examples.sql` includes both customer schemas and window audits.

Generation is modular: `generate.sql` loads `notes.sql`, `token_windows.sql`
`customers.sql`, `snapshots.sql` and `roles.sql`. `check.sql` loads
`check_revised.sql` and `check_shortcuts.sql`. The shared
`entity_split` macro hashes a domain and stable entity key with seed 20261211;
its 50/50 threshold keeps duplicate groups intact and does not force exact row
quotas. Vendors/customers/notes share business keys, materials share canonical
or language-independent missing-specification keys, GLEIF uses LEI, Febrl uses
its source entity number, exposed only as truth. The three held-out customer
extracts contain 80/60/60 disjoint entities absent from the primary extract.

`vocab/phone_areas.csv` is a curated city-to-dialing-prefix vocabulary, not
extracted from the original faker's generic country phone rule. It is kept
when rerunning the extractor. `vocab/unicode_decomposition.csv` is extracted
from the vocabulary characters with Python's Unicode NFD operation; SQL uses
that frozen table to decompose segments before computing byte offsets. No
Python record generation or runtime normalization dependency is introduced.

The private material table retains bilingual phrases, while the exported
catalogue omits one language for 200 entries. `cross_language` explicitly marks
matched queries for which only opposite-language catalogue text is exposed.
The catalogue remains unsplit reference data.

### Tokenizer reference

`tokenize_notes.sql` implements greedy, cased WordPiece for the fixture's
Latin-script corpus, retaining accents and combining marks. It keeps
whitespace during pre-tokenization to accumulate original byte positions,
segments each distinct word once, and reuses the result for all occurrences.
It is not a general replacement for arbitrary Hugging Face tokenizers/CJK.

The frozen source `sources/bert_multilingual_cased_vocab.txt` (995,526 bytes)
has SHA-256 `fe0fda7c425b48c516fc8f160d594c8022a0808447475c1a7c6d6479763f310c`.
It comes from the existing local `bert-multi/2/vocab.txt` NER cache, matching
the vocabulary recorded in `tools/export_ner/manifest.json`. Upstream is
[google-bert/bert-base-multilingual-cased](https://huggingface.co/google-bert/bert-base-multilingual-cased),
Apache-2.0; the notice is retained under `test/data/text/licenses/`.
No model weights are added, downloaded or used.

Windows use 256 **content** tokens and 64 overlap (stride 192), without special
tokens. The sidecar records token counts and gold spans crossing window start
or end boundaries. SQL checks recompute the reference tokens from the saved
note bytes. All 440 counts and crossing-span lists were independently compared
with `tokenizers==0.23.3`, using `BertWordPieceTokenizer(..., lowercase=False,
strip_accents=False)` and `add_special_tokens=False`. The independent, pinned
validation script is committed and converts character offsets back to original
UTF-8 byte offsets:

```sh
uv run tools/text_fixtures/check_tokenizer_parity.py
```

It reads fixtures without modifying them. This is validation tooling, not a
Python generator or pytest test.

The long notes have 16 positions each and are substantially longer than one
window. NFD, ß, umlauts and emoji are preserved on disk; normalization is never
applied to final text before comparing byte gold. Another model may have
different token boundaries; this reference is explicit and reproducible.

## Shortcut regressions and evaluation

Read `test/data/text/columns.csv` before constructing model inputs: only `input`
columns are features. Source snapshots, vocabulary tables, generator internals,
truth/role sidecars and labels must not enter training or retrieval indexes.
Filter observation/reference splits before tuning. In particular, the GLEIF
reference has a split and omits aliases entirely. The material catalogue is the
intentional unsplit retrieval target.

Material/note/Febrl IDs are hash-ordered opaque row numbers. IDs are metadata,
never features. Regression tests measure the old numeric mapping plus every ID
threshold and modulo-10 rule (including complement) for the reviewed binary
labels. No-match materials recombine familiar components, with dimension
corruption in validation and substance corruption in heldout. Checks report
the old marker regex and the best literal unigram regex. A finite fixture
cannot prove that *every possible* regex or ID classifier fails: an arbitrary
alternation can memorize rows. These assertions guard the documented shortcuts
and closely related simple rules, not arbitrary memorization.

Vendor names are re-picked deterministically on collision. Curated hard negatives
are identified by `vendors_hard_negatives.csv`; same-name entities in different
cities are deliberately different companies, not branches. Each split has both
same-name and Pumpen/Pumpenbau groups. City switchboards are shared across some
entities; duplicate phones can be missing or changed. Unique local-language
purchasing mailboxes use `.example`. `baselines.sql` reports all within-split
record pairs for phone-only, text-only (name Jaro-Winkler >= .90 plus exact city),
identifier-only (any equal non-NULL phone/VAT/IBAN/email), and their OR combination.
Run future vendor gates both with text/address inputs only and with identifiers;
report precision, recall and F1 rather than assuming equal identifiers are gold.

Notes partition city/postcode, unit and substance surface vocabularies by split,
with separate lead-ins, filler families and negative phrases. Address placement
and label order vary; held-out notes require unseen wording. `score_spans.sql`
provides model-independent exact byte scoring for all, validation-seen and unseen
held-out surfaces. For example, in the DuckDB CLI:

```sql
.read tools/text_fixtures/score_spans.sql
CREATE TABLE predictions AS SELECT * FROM read_csv('predictions.csv');
SELECT * FROM score_span_predictions('predictions');
```

Prediction columns are `record_id,label,start,end` (zero-based/exclusive UTF-8
bytes). The diagnostic gazetteer uses only validation surfaces and reports its
held-out scores, including unseen-surface F1. These are baseline results, not
results for an embedding or span model. Future model gates must report all three
cohorts. Customer profiling is scored **per input column**, with 36 held-out
column decisions across three schemas; row counts are not decision counts.
GLEIF metrics separate previous-name renames from other aliases, with the same
sampled negative pool included in each stratum.

`note_substances.csv` adds authored surface synonyms and `motor_frames.csv` adds
illustrative synthetic size ranges by kW; neither is a certified engineering
specification. German decimal commas, variable typo positions/operations and
Czech corporate VAT first digits 1–8 are covered by generation/checks. These
additional vocabulary files are retained by the one-off extractor.

`summary.sql` derives assertion-call counts from SQL source rather than a stale
hard-coded count. It also reports baseline scores, split/language counts,
surface novelty and byte sizes. `examples.sql` prints 20 complete rows per
payload (all rows for smaller files), plus 20 long notes.


## Reserved heldout2 notes

Normal `generate.sql` now also reads `heldout2.sql`, with independent fixed seed
**20261219** and authored `vocab/heldout2_places.csv` / `heldout2_items.csv`
(MIT). It emits `order_notes_heldout2.jsonl` and its `_windows.jsonl` sidecar.
The original `notes` table is saved and restored around the same
`tokenize_notes.sql` implementation; the older note and window files do not
change. These 220 notes are reserved for a single final gate. Do not tune on
this split or run exploratory models against it.

`check_heldout2.sql`, invoked by `check.sql`, asserts entity, template, actual
phrasing and NFC-normalized surface novelty against both earlier note splits,
byte gold, language proportions, units, nominal diameters, variable field order,
late windows and opaque-ID shortcuts. `unit_convention_audit.sql` reports 16
validation / 88 heldout written abbreviation periods omitted from old unit gold;
these inconsistencies are pinned and preserved. Heldout2 has none. Unit gold
includes an abbreviation's written period even sentence-final (Duden D2), while
SI symbols kg/mm/m exclude sentence punctuation. See the fixture README for
examples and separate counts of undotted legacy spellings.

The independent `check_tokenizer_parity.py` now checks both note/window pairs,
660 notes in total. This loads only a tokenizer vocabulary; it runs no model.
No `bench/text` or GLiNER2 tooling was consulted for the new vocabulary or
phrasing. Heldout2 review sampling uses seed **20261220**. The summary script
reports the new split and unit audit without scoring any model on heldout2.

## Reserved heldout2 materials, vendors and GLEIF

`generate.sql` also loads `match_heldout2_macros.sql`, `materials_heldout2.sql`,
`vendors_heldout2.sql` and `gleif_heldout2.sql`. The new choice seed is
**20261221**, review seed **20261222**. Shared vocabulary, typo, VAT and phone
helpers retain their original fixed seed 20261211; fresh vendor IDs start at
30000. There are no new runtime packages, learned models, or network calls in
offline generation. These files were authored without accessing `bench/text`
or reading/running model outputs. The owner has since used this matching gate
with e5 models and BGE-large; the next reserved gate is heldout3 below.

Seven payloads are added: two material request/case files, three vendor
observation/truth/hard-negative files, and two GLEIF reference/pair files.
See the [fixture README](../../test/data/text/README.md#reserved-heldout2-matching-gate)
for exact counts, schemas, strata and the catalogue-sharing exception. Every
old catalogue key had already been queried: **material matched target entities
cannot be disjoint** while retaining the same catalogue. New IDs identify
requests; checks enforce fresh normalized query surfaces and missing tuples,
and pin the catalogue bytes. Vendor entities/company-name surfaces and GLEIF
LEIs/legal/other-name surfaces are disjoint from both earlier splits.

`check_match_heldout2.sql`, included in `check.sql`, validates source provenance,
both pair endpoints, alias/rename truth and set-Jaccard token overlap. It extends
the numeric-ID, literal-token, marker-regex and phone shortcut guards. These
are deterministic integrity checks, not candidate-model evaluation. The normal
role-manifest checks cover all new schemas and keep audit fields out of inputs.
`examples.sql` includes 20 seeded complete rows for each new payload (all six
rows for the hard-negative sidecar); `summary.sql` adds counts and descriptive
token-overlap ranges without evaluating a model on heldout2.

### Intentional GLEIF heldout2 refresh

`fetch_gleif_heldout2.sql` follows `fetch_gleif.sql` with a separate output path.
The pinned query is DE legal address, 200 records/page, pages 11–25, `sort=lei`.
It requires all 3,000 unique page records and a single golden-copy timestamp,
projects only corporate fields, excludes every prior source LEI and normalized
legal/other name, and selects the first 1,000 eligible LEIs. The frozen source
was retrieved **2026-12-12**, golden copy **2026-12-12 00:00 UTC** (the API
spells this `2026-12-12 01:00:00+01`). Its CC0 provenance file contains the
exact URLs and projected-snapshot SHA-256; `sources/SHA256SUMS` covers both.
Refreshing the online API may change bytes and requires an intentional review;
normal regeneration replays the checked-in snapshot only.

```sh
duckdb -no-agent < tools/text_fixtures/fetch_gleif_heldout2.sql
```

The initial fetch used curl with the same pinned URLs, then this local-page
adapter. No raw API pages or officer/contact fields are committed:

```sh
for page in $(seq 11 25); do
  curl -fLsS --retry 3 "https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=DE&page%5Bsize%5D=200&page%5Bnumber%5D=${page}&sort=lei" \
    -o "/tmp/match-heldout2-gleif-page-${page}.json"
done
duckdb -no-agent -cmd "SET VARIABLE gleif_heldout2_input=['/tmp/match-heldout2-gleif-page-*.json'];" \
  < tools/text_fixtures/fetch_gleif_heldout2.sql
```

After a refresh, review the source, regenerate offline, update provenance and
both manifests, and revise the pinned integrity counts/hash/date as needed.
The initial two complete offline regenerations matched across all 30 payloads;
all 22 pre-existing data payloads remained byte-identical, with only the shared
`columns.csv` manifest extended.

## Reserved heldout3 materials, vendors and GLEIF

**Historical:** heldout3 matching has now been used; heldout5 is the next gate.

`generate.sql` loads `materials_heldout3.sql`, `vendors_heldout3.sql` and
`gleif_heldout3.sql` after heldout2, reusing `match_heldout2_macros.sql` unchanged.
Choice seed **20261223**, review seed **20261224**, vendor ID range 40000–40399.
`vocab/heldout3_vendor_roots.csv` contains authored synthetic company roots (MIT);
existing trade/legal-form/noise/VAT/phone helpers retain their seeds. Neither
model outputs nor files under `bench/text` or `spike/` were read. The new split
is reserved for one GTE-multilingual-base gate, not tuning.

See the [heldout3 fixture contract](../../test/data/text/README.md#reserved-heldout3-matching-gate)
for counts, exact material proportions, the shared-catalogue exception and the
GLEIF alias quota. There are 600 requests (91 DE→EN), 511 vendor observations /
400 entities (15% duplicate groups), and 1,000 GLEIF references / 154 pairs
(32 aliases, 45 renames, 77 negatives). All new request/vendor entities and
normalized surfaces, missing tuples, GLEIF LEIs and source names are checked
against validation, heldout **and heldout2**, not just the immediately prior split.

`check_match_heldout3.sql`, included in `check.sql`, mirrors the heldout2 structural
and shortcut guards, adds explicit denominator floors and pins source counts,
URLs, timestamp and SHA-256. `roles.sql`, `examples.sql` and `summary.sql` include
the new schemas; review samples are 20 complete rows per payload (all six hard
negative rows), selected independently of the generation seed. All 37 payloads
match over two complete offline regenerations, with the 29 older payloads other
than `columns.csv` unchanged. The two manifests include all new payload/source
files. No C++ or extension API changes, build or candidate-model run is required.

### Intentional GLEIF heldout3 refresh

`fetch_gleif_heldout3.sql` pins DE pages 26–40 plus alias-enrichment pages 1–30
with `filter[entity.otherNames]=GmbH`; both use 200 records/page and `sort=lei`.
It requires all 45 full pages, unique LEIs within each query, and one golden-copy
timestamp. Overlap between the queries is deduplicated. After excluding all
older LEIs and normalized source names, the first 30 alias-bearing LEIs enter
the sample; 970 more come from the unfiltered primary pool in LEI order.
This documented source-type quota supplies a usable alias denominator.
Only the existing corporate allowlist and fields are exported. No raw pages or
contact/officer fields are committed. The initial fetch was **2026-12-12**,
golden copy **08:00 UTC**; the CC0 provenance JSON records the projected hash.

```sh
duckdb -no-agent < tools/text_fixtures/fetch_gleif_heldout3.sql
```

As for heldout2, curl may fetch the exact URLs first. For the initial download,
the 15 primary pages were saved as `/tmp/match-heldout3-gleif-page-N.json` and
the 30 supplemental pages as `/tmp/match-heldout3-names-N.json`. Replay them with:

```sh
duckdb -no-agent -cmd "SET VARIABLE gleif_heldout3_input=list_transform(range(26,41),lambda i:'/tmp/match-heldout3-gleif-page-'||i||'.json'); SET VARIABLE gleif_heldout3_alias_input=list_transform(range(1,31),lambda i:'/tmp/match-heldout3-names-'||i||'.json');" < tools/text_fixtures/fetch_gleif_heldout3.sql
```

An intentional refresh may change source bytes; revise the pinned integrity
counts/hash/date, both SHA256SUMS manifests and the review together. Normal
regeneration is fully offline and only replays the committed projected snapshot.

## Reserved heldout4 matching split

**Historical: consumed. Use heldout5 below for the next gate.**

The original 1,260 requests are frozen. A separately reported 480-row messy-specification amendment is described below.

`generate.sql` now loads `materials_heldout4.sql`, `vendors_heldout4.sql` and
`gleif_heldout4.sql`. Choice seed **20261227**, review seed **20261228**, vendor
IDs 50000–50399. Neither development-set seed is used. Generation is SQL-only,
one thread; integrity and audit commands use at most four threads. No model
output/report or spike worktree was accessed, and no embeddings/rerankers ran.
Heldout2 and heldout3 matching are consumed; heldout4 is reserved for the next
combined embedding/reranking cross-language gate, not tuning.

The [heldout4 fixture contract](../../test/data/text/README.md#reserved-heldout4-matching-gate)
records schemas, exact counts, construction-noise statistics and all provenance.
There are 1,260 requests: four matched groups of 300 plus 30 no-matches per
language. Each cross-language direction covers its 100 eligible keys three times;
each same-language group covers 200 keys once or twice. Report unique keys beside
query counts: repeated targets are not independent. Catalogue bytes stay frozen.

New templates/suffixes retain heldout3's four noise choices and field orders.
`materials_noise_audit.sql` reconstructs selector choices from each frozen ID
permutation and reports Unicode token lengths, visible typo rates, field
reordering and non-product-first shares for every split. Bounds were fixed before
measuring heldout4 (≤3 mean tokens and ≤5 percentage points of rate shift versus
heldout3). It is a construction audit, not model scoring or an equal-difficulty
claim. Authored vendor roots are in `vocab/heldout4_vendor_roots.csv` (MIT):
400 entities, 521 observations, exactly 60 duplicate groups and two hard-negative
groups. GLEIF has 1,000 fresh entities and 148 balanced pairs (30 aliases,
44 renames, 74 negatives).

`check.sql` includes `check_match_heldout4.sql` and
`check_materials_heldout4.sql`, covering all earlier splits, exact cohorts,
eligible-key balance, fresh wording, construction consistency, ≥30 alias entities,
provenance, exact schemas/roles and existing shortcut guards. The small material
contract accepts `mh4` and `catalogue` views, enabling in-memory red/green probes:
old 600-row inputs, a missing request, wrong direction and target concentration
must fail, while the actual heldout4 files pass. Reused wording also failed before
correction. Two final regenerations match all 44 payloads. All 36 earlier data payloads and all earlier sources retain their hashes;
only the shared column-role manifest is extended. `columns.csv` has 319 rows; prior column roles remain unchanged.

### Intentional GLEIF heldout4 refresh

`fetch_gleif_heldout4.sql` pins DE pages **41–50**, 200/page, `sort=lei`, and
alias-enrichment pages **1–30**, 200/page, `filter[entity.otherNames]=GmbH`,
**`sort=-lei`**. It requires forty full pages, unique LEIs per query and one golden
copy. Raw query pools can overlap; projected selection excludes all earlier LEIs
and normalized legal/other names. The same corporate allowlist/field projection
is used as heldout3. Select the first 30 eligible alias-bearing LEIs, then fill
970 from the primary pool. No model feedback enters this quota.

Retrieval **2026-12-12**, golden copy **08:00 UTC**, CC0-1.0. Full URLs, selection
and projected SHA-256 are in `sources/gleif_heldout4_provenance.json` and the
source manifest. Normal generation is offline. Intentional refresh command:

```sh
duckdb -no-agent < tools/text_fixtures/fetch_gleif_heldout4.sql
```

The initial fetch used curl with at most four concurrent requests and those exact
URLs, saving primary pages as `/tmp/heldout4-primary-N.json` and supplemental pages
as `/tmp/heldout4-alias-N.json`. The SQL local-page adapter is:

```sh
duckdb -no-agent -cmd "SET VARIABLE gleif_heldout4_input=list_transform(range(41,51),lambda i:'/tmp/heldout4-primary-'||i||'.json'); SET VARIABLE gleif_heldout4_alias_input=list_transform(range(1,31),lambda i:'/tmp/heldout4-alias-'||i||'.json');" < tools/text_fixtures/fetch_gleif_heldout4.sql
```

Refreshes may change bytes; update pinned checks, provenance, both manifests and
review samples together. No raw API pages are committed. No extension behavior,
API or runtime code changed, so no extension build or model evaluation is needed.

## Heldout4 messy-specification amendment

`materials_heldout4.sql` retains its original generator and appends the output of
`materials_spec_heldout4.sql`. Original request/case headers and all 1,260 rows
remain exact byte prefixes, pinned by SHA-256 in `check_materials_spec_heldout4.sql`.
New seed **20261229**, review seed **20261230**, IDs H4M1261–H4M1740. There are
120 new rows per matched directional cohort, 30 per kind in each cohort:
reformatted values, equivalent notation, unique-key specification omission,
and a labelled irrelevant quantity/position/date. Every row receives one kind.

`materials_spec_heldout4_truth.csv` holds kind/notation/rendered fields/omission
as seven label-only columns; request and canonical case schemas are unchanged.
`materials_spec_macros.sql` contains the finite DN/NPS lookup, independent
normalizers and amendment renderer. Checks bind the audit fields to actual
input text, then prove normalized values equal canonical truth. Omission is
restricted to the `spec` field where product/material/dimension match exactly
one entry across the complete catalogue. Full details, the nominal-size source,
subtype quotas, group/key denominators and separate construction statistics are
in the [fixture amendment contract](../../test/data/text/README.md#heldout4-amendment-messy-specifications).

The original group remains 1,260 rows (300 per matched cohort + 60 no-match).
The new group is 480 matched rows, with 78 EN→DE, 77 DE→EN, 88 same-language EN
and 85 same-language DE unique keys. Never pool either group in reports.
`materials_noise_audit.sql` now groups by split and `audit_group`; summary and
review queries distinguish the groups too. Original means/rates are unchanged.
New-group mean length is 15.606 Unicode tokens, visible typo rate 26.67%.

Red/green probes cover the missing amendment, wrong DN, incorrect metric
conversion (including fractional-millimetre rounding loss) and an ambiguous
omission. The mutation probes alter both input text and its audit fields to
exercise semantic equality independently. Two final offline regenerations
match all 45 payloads; all 41 pre-amendment payloads other than the two appended
material files and extended role manifest retain their hashes. Sources are
unchanged; `columns.csv` has 326 rows. No embedding/reranking inference or model
reports were used. No commits/pushes/uploads. The known intermittent crossing
check in `check_revised.sql:107` is untouched and remains enabled as before.

## Reserved heldout5 matching split

See the [complete fixture contract](../../test/data/text/README.md#reserved-heldout5-matching-gate)
for counts, unique keys, the per-split noise audit, source relationships and red/green evidence.
The SQL generator includes `heldout5_macros.sql`, `materials_heldout5.sql`
(including `materials_spec_heldout5.sql`), `vendors_heldout5.sql` and
`gleif_heldout5.sql`. Choice/helper seed **20261231**, messy seed **20270102**,
review seed **20270103**; all fresh, excluding the two reserved development seeds.
Original and messy groups retain heldout4 schemas and are always reported separately.
The depleted no-match pool required independent within-group substance/dimension
donors; all tuple components remain familiar and all resulting missing tuples novel.

Use the blind verification commands in the linked contract: the standalone
`check_match_heldout5.sql`, `summary_heldout5.sql` and `examples_heldout5.sql`
do not compute matching scores. The legacy all-fixture check includes the new
checks, but was not run here because its earlier sections compute baselines.
`check_revised.sql` is unchanged. Red checks were written before fixtures existed;
seven isolated damage probes failed and restored data passed. Two final
regenerations match all 53 payloads, with all earlier fixture/source bytes and
roles preserved except the necessary new rows in `columns.csv` (382 total).
No extension function, signature, default or API documentation changed.

### Intentional GLEIF heldout5 refresh

`gleif_heldout5_queries.sql` pins all 144 public CC0 URLs. Run the fetch explicitly:

```sh
duckdb -no-agent < tools/text_fixtures/fetch_gleif_heldout5.sql
```

Normal regeneration never accesses the network. The fetch checks page counts,
lengths, one golden-copy version, and unique LEIs within the large query pools.
Overlapping term-query results are deduplicated by LEI. It excludes all four
previous snapshots by LEI and normalized legal/other-name surfaces. A source-only
quota takes LEIs in order until ≥60 alias pairs, then fills 1,000 corporate
entities from the primary pool. Every name on selected records is retained;
`PREVIOUS_LEGAL_NAME` distinguishes rename from alias, with no resemblance
classification. `token_overlap` is NULL for schema compatibility. Snapshot SHA,
retrieval date, golden copy, full query list and selection rule are recorded in
`sources/gleif_heldout5_provenance.json` and pinned in the standalone check.

For HTTP clients that need a separate download step, supply ordered local page
lists through `gleif_heldout5_input` (primary), `gleif_heldout5_alias_input`
(GmbH), `gleif_heldout5_ag_input`, `gleif_heldout5_terms_input` (the 17 pages
in query-list order), and `gleif_heldout5_alpha_input` (alphabetical). Each defaults
to the corresponding pinned URL list. Download with at most four concurrent
requests; generate uses one DuckDB thread and the standalone check uses four.
An intentional later refresh must update provenance, pinned checks, checksums
and review together; it is not part of offline regeneration.


## Match development v3 (Lane E task 11)

[The practice data card](../../test/data/text/match_dev_v3/README.md) documents
1,500 customer observations (400 duplicate clusters), 1:3 candidate pairs,
separate person/address gold, and 193 visible-link plus 65 no-visible-link GLEIF
trading aliases. This is inspectable development data for #162, not a blind exam.
The directory has its own role/seed/exclusion/SHA256 manifests; earlier heldout
fixtures are unchanged. Lane B can join `customer_pairs.csv` to `customers.csv`
using left/right record IDs. GLEIF pairs/reference retain the heldout5 schemas;
visible-link and difficulty labels are separate sidecars.

Run `bash tools/text_fixtures/regenerate_match_dev_v3.sh`: SQL creates records
and pairs, the unchanged vendored round6-v1 classifier labels alias links, and
SQL writes registries. The source rule is copied byte-for-byte from lane F's
portable implementation and hash-pinned; no inference is used. Use the data
card's standalone checks and manifest verification commands. Fetching public
GLEIF data requires explicitly running `fetch_gleif_dev_v3.sql`; local-page
adapters are `dev3_gleif_input` (20 GB pages) and `dev3_gleif_de_input` (the three
DE term queries, in listed order). Normal regeneration is offline.

Heldout6 must exclude every entity in `match_dev_v3/exclusions.csv`, every
canonical person/address in `customer_entities.csv`, and every generation seed
listed in the practice `seeds.csv`.
The ledger includes unused GLEIF candidates, with source rows, API coordinates
and source hashes. Do not select only pair endpoints for exclusion.


### Match dev v3 SAP-style materials (Lane E task 12)

The same practice wrapper now also reads `materials_dev_v3.sql`,
`material_pairs_dev_v3.sql` and `material_mapping_dev_v3.sql`. It adds 2,050
MARA-like materials, 4,100 bilingual MAKT rows, 5,060 plant/legacy observations
with corresponding long texts, 250 MAST/750 STPO-like BOM rows, 4,608 labelled
matching pairs, and 800 catalogue mapping requests. MAKTX/MAKTG never exceed
40 characters; no numeric specification is truncated. Six hard-negative kinds
include actual BOM and spare/finished relationships. Same-language positives
number 480 per language; the 192 cross-language positives are report-only.

`check_materials_dev_v3.sql` is standalone and included by the full dev check;
`summary_materials_dev_v3.sql` reports counts without scoring. The data card
explains the SAP-shaped subsets, full-text join, catalogue language masking,
unique-material denominators and engineering limitations. The existing mapping
CSV headers are retained. The combined ledger has 8,512 entries, reserving all
MATNRs and nine product plus six order-template families for heldout6. Seeds
202612170401/202612170402/202612170403 are new. Task-11 customer/company payloads
and earlier registry rows are preserved. No extension API or runtime changes.
