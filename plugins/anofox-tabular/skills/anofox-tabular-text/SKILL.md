---
name: anofox-tabular-text
description: >
  Local text-model workflows and provisioning for the anofox_tabular DuckDB extension:
  text_embed, text_extract, text_map_to_catalogue, text_match_score, text_match_records,
  text_match_types, text_dedupe_clusters, text_model_status, text_download_model and shared anofox_tab_text settings.
  Use when a user wants to inspect, download or provision local text models,
  map messy material descriptions to catalogue keys, deduplicate supplier or material records,
  configure an offline model mirror, or migrate deprecated NER settings.
version: 2026.12.21
user-invocable: false
---

# Anofox Tabular — Local Text Model Runtime

**Extension:** `anofox_tabular` v2026.12.21 | **DuckDB:** v2.0.1 / v1.5.6

Load `anofox_tabular` before calling these functions. Every short name has an
identical canonical name with the `anofox_tab_` prefix.

- `text_model_status()` returns `model, task, status, path, size_mb, languages, backend, active`.
  One row per registered model, including NER. Status is `ready` (files present at exact registry sizes),
  `not_downloaded` (missing or wrong-sized) or `not_available` (unsupported platform).
  `active` means selected in the caller's context, not loaded. Inspection never downloads anything.
- `text_download_model(model VARCHAR)` returns `model, task, path, size_mb, status`.
  It verifies SHA-256, repairs corrupt files in one call and downloads missing files
  even with auto-download off. Status does not hash; same-size corruption can report ready.
  The model is constant and resolved at bind time; unknown names raise a BinderException
  listing available models. Successful provisioning returns `ready`.
- `path` is the primary weights file; `size_mb` is the total registered payload in MiB.
- NER caches stay at `~/.duckdb/extensions/anofox/ner/<model>/2/`. New task models use
  `~/.duckdb/extensions/anofox/text/<model>/<format>/`.
- Both `datazoo/anofox-ner-models` and `datazoo/anofox-text-models` (embed and extract,
  pinned at `d542e9144765b043531a603882f4ed58d31379ba`) resolve automatically when
  `anofox_tab_text_model_base_url` is empty. One override spans all families (`ner`, `embed`,
  `extract`) and expects a **flat** `<base>/<model>/<file>` mirror layout (unlike the local
  cache's `<model>/<format>/<file>` directory). Overrides still require registered SHA-256 and sizes.
- `anofox_tab_text_auto_download` defaults true; `anofox_tab_text_cache_size` defaults
  10000 (zero disables NER, `text_extract`, cross-chunk `text_embed` LRU caching, and the dedupe query cache);
  `anofox_tab_text_max_workers` defaults to `8` (`INTEGER`, valid `1..64`) and caps native worker
  concurrency across the shared text pool, catalogue scoring, and deduplication. NER selection defaults to `bert-multi` through
  `anofox_tab_text_ner_model`. Embedding defaults to `granite-embedding-278m-multilingual`, selected with
  `anofox_tab_text_embed_model`. Extraction defaults to `gliner2-multi-v1`, selected with
  `anofox_tab_text_extract_model`. Match selection remains NULL.
  For the provisional NULL `anofox_tab_text_match_model` default, DuckDB's `RESET GLOBAL` leaves the option
  unset; use an explicit `SET ... = NULL` to restore a readable NULL until the task
  module supplies its model default.
- `anofox_ner_model`, `anofox_ner_model_base_url`, `anofox_ner_auto_download` and
  `anofox_ner_cache_size` are synchronized, deprecated aliases. Setting an old name warns.
  `warnings_as_errors=true` rejects the deprecated SET before any configuration changes.
  `anofox_ner_device`, `anofox_ner_required` and the schema of `anofox_ner_status()` stay.
- NER's optional dictionary fallback is unchanged when automatic downloads are off.
  Set `anofox_ner_required=true` if missing NER must fail instead.

```sql
SELECT model, task, status, active FROM text_model_status();
```

File mirrors must have an empty host or `localhost`; remote hosts and UNC paths
(including encoded leading separators) are rejected at SET and transfer time.
Query interruption also cancels waits for another connection to load or download
the same model. Downloads fail closed if curl cannot enforce the security limits.

Explicit provisioning (also works from a `file://` mirror):

```sql
SET anofox_tab_text_auto_download = false;
SELECT model, task, status FROM text_download_model('bert-multi');
RESET anofox_tab_text_auto_download;
```

Both explicit and automatic transfers require `enable_external_access=true`, even for
file mirrors; cached verified models still load when false. Transfers allow HTTPS/file,
five HTTPS-only redirects, a 1.2× registry-size cap and query interruption. Model
selection, failures and result caches belong to the caller. Loaded resources are shared
by model ID/revision. The first loader fixes the executor budget from `threads` and
physical cores; later callers and thread changes do not resize the loaded pool.

## Embeddings

`text_embed(text VARCHAR, kind VARCHAR := 'passage', model VARCHAR := NULL,
truncate BOOLEAN := true)` returns `FLOAT[768]` by default; `multilingual-e5-small` returns `FLOAT[384]`. NULL model selects the setting;
model, kind and truncate are constant and bound at planning time. Optional named
arguments accept any subset/order on both DuckDB lines. Kind/model require VARCHAR;
truncate requires BOOLEAN, without string or numeric coercion. NULL text propagates
without loading, while empty text produces its model-specific vector. Kind is case-insensitive.
NULL kind/truncate is an error.

Granite uses CLS pooling without prefixes. Kind is validated but has no effect.
For e5-small, use query for search requests and passage for catalogue/document candidates;
use passage on both sides for symmetric comparisons. E5 prefixes are always added.
Input is byte-truncated at a UTF-8 boundary before tokenizing (64 KiB including prefix),
then truncated to 512 tokens including specials. `truncate := false` raises an error;
otherwise one Info message per chunk counts truncated rows. Granite CLS (E5 mask mean) and host L2
produce normalized vectors; cosine is a ranking score, not a probability.

```sql
SELECT typeof(text_embed(NULL, model := 'multilingual-e5-small', truncate := false));
```

After local provisioning:

```sql
WITH candidates(id, text) AS (VALUES (1, 'steel screw'), (2, 'brass connector'))
SELECT id, array_cosine_similarity(text_embed(text, kind := 'passage'),
    text_embed('stainless screw', kind := 'query')) AS similarity
FROM candidates
ORDER BY similarity DESC, id
LIMIT 10;
```

For category imputation by kNN vote over `text_embed`:

```sql
WITH known(id, category, emb) AS (
    VALUES (1, 'motor', text_embed('Induction motor 2.5 kW', kind := 'passage')),
           (2, 'fastener', text_embed('Stainless screw M10', kind := 'passage'))
), ranked AS (
    SELECT category, row_number() OVER (
        ORDER BY array_cosine_similarity(text_embed('Drehstrommotor 3 kW', kind := 'query'), emb) DESC, id
    ) AS rk
    FROM known
)
SELECT category, count(*) AS votes FROM ranked WHERE rk <= 3 GROUP BY category ORDER BY votes DESC, category;
```

E5-small DE→EN quality is limited: heldout2 R@1 **0.087912 < 0.12**, R@10 **0.263736 < 0.28**.
HF fails both frozen floors too; do not describe the model as passing them. Q8 remains
unapproved; only fp32 is registered for both models. The Granite heldout5 floors passed; see `bench/text/granite-heldout5.md`.
GTE was removed after its heldout3 failure; its historical gate record is unchanged.
Both embedding models download from the pinned Hugging Face mirror
`https://huggingface.co/datazoo/anofox-text-models/resolve/d542e9144765b043531a603882f4ed58d31379ba/`
when `anofox_tab_text_model_base_url` is empty (or from a flat verified `file://`/`https://` mirror).
Blank strings still embed to non-zero vectors (cosine ≈0.63 on Granite); filter with `nullif(trim(x), '')` before ranking.

For fixed batch composition, outputs are exactly independent of row order and thread
count. Across compositions/chunk boundaries/singletons, cosine is ≥0.99999. Vectors
may differ in the last bits between runs: **do not use exact-vector joins or DISTINCT
on vectors**. Later dedupe/catalogue functions break ties by id.

Resources are loaded and verified once per process per (model, revision, format),
with interruptible waiting. The first loader fixes the pool budget. There is no
embedding-output LRU. Literal calls are constant-foldable: planning and EXPLAIN can
load/provision models. NULL metadata examples avoid loading.

## Span extraction

`text_extract(text VARCHAR, labels VARCHAR[], threshold DOUBLE := 0.5, model VARCHAR := NULL)`
(canonical `anofox_tab_text_extract`) extracts zero-shot EN/DE entity spans using
local `gliner2-multi-v1` (Apache-2.0, `q8_0` default, 368 MiB total) and returns
`LIST(STRUCT(type VARCHAR, text VARCHAR, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE))`
with UTF-8 byte offsets (same struct as `pii_detect`). On DuckDB 2.0 slice bytes with
`decode(array_slice(encode(text), start_pos + 1, end_pos))` (`substr()` is char-based and
`octet_length(VARCHAR)` is absent). Upstream GLiNER2 splits decimal commas (`2,50 kW` may emit
separate `2` and `50` quantity spans; `2.50 kW` extracts `2.50`).

- NULL `text` or NULL `labels` returns NULL without loading a model.
- `labels` must be non-empty, contain no NULL or empty strings, and have at most 32 unique labels (deduped keeping first spelling). Invalid labels fail before loading/downloading.
- `threshold` (constant numeric in `[0, 1]`, default `0.5`) and `model` (constant VARCHAR, default NULL -> setting) work positionally or by name on both DuckDB lines.
- Long notes use overlapping 512-token whole-word windows (≥64 subwords, ≥7 words overlap) merged globally per label.
- Written EN/DE unit-abbreviation periods are attached for `unit` spans (Duden D2 rule), matching `bench/text/verdict.json` (`q8` EN F1 0.9062, DE F1 0.8643, 99.58% agreement vs `f32`).
- `anofox_tab_text_cache_size` caches pre-threshold merged spans per connection for `threshold >= 0.01` keyed by `(model, revision, format, text, labels)`; lower thresholds bypass the LRU cache.
- Downloads from the pinned Hugging Face revision `https://huggingface.co/datazoo/anofox-text-models/resolve/d542e9144765b043531a603882f4ed58d31379ba/` (or override `anofox_tab_text_model_base_url` with a verified `file://` or `https://` mirror).

```sql
SELECT typeof(text_extract(NULL, ['quantity', 'unit', 'product'], threshold := 0.5)) = typeof(pii_detect(NULL));
```

After local provisioning:

```sql
SELECT text_extract('Please ship 3 pcs. stainless bolts M10.', ['quantity', 'unit', 'product']);
```

## Catalogue mapping

`text_map_to_catalogue(table VARCHAR, text_column VARCHAR, catalogue VARCHAR,
catalogue_id_column VARCHAR, catalogue_text_column VARCHAR,
min_score DOUBLE := NULL, numbers BOOLEAN := true, embed_model VARCHAR := NULL)`
returns every input column followed by `match_id` (original key type), `match_text`,
`match_score`, `match_score_method`, `match_runner_up_id` (original key type),
`match_runner_up_text`, `match_runner_up_score`. Both text columns must be VARCHAR;
keys must be orderable. Rename conflicting match output names in a view.

- Uses the selected default embedding model, query/passage kinds and batched inference.
  Granite is the default; `kind` is validated but has no effect for it.
  Catalogue embeddings are built once per execution. TEMP tables and uncommitted rows work.
- Rank every eligible key by final score: no cosine shortlist and no `top_k` option.
  Duplicate keys are one candidate; the best description under the final scoring method wins.
  Exact duplicate key/text pairs are embedded once. Ties choose the smaller key, then text.
  VARCHAR keys/text compare bytes, ignoring source collations (including NOCASE).
  Catalogue token sets are precomputed; empty query sets skip Tversky.
- To reproduce the evaluated bilingual layout, supply **one row per key** with nonempty
  English then German canonical text joined by ` | `. The entire joined string gets one
  embedding and one token set (not averaged vectors or per-language maxima). Granite native
  uses no prefix, CLS pooling and L2 normalization. A missing language leaves the other text.
  Separate language rows sharing a key instead receive separate embeddings/token sets and
  the highest final score wins; tokens are not unioned across rows. That layout is supported
  but can rank differently from the evaluated joined layout.
- Score is cosine + 0.75 × normalized-number Tversky, or just cosine with `numbers := false`.
  Weight 0.75 and catalogue-only penalty 0.25 are fixed, with no SQL weight option.
  Method is `embedding+numbers` or `embedding`. No reranker or `rerank`/`match_model` option;
  the optional names cross-encoder is not used.
- `min_score := NULL` does not reject: **no calibrated threshold exists**. Score ranges are
  [-1, 1.75] with numbers and [-1, 1] without; scores from the two settings are not comparable and are not probabilities. Below an explicit finite threshold only `match_id` becomes
  NULL; score/text/method/runner-up stay. Every request row is kept. NULL request or empty
  catalogue gives all NULL match columns; NULL catalogue texts/keys are skipped. A single
  candidate gives NULL runner-up columns. Empty strings are embedded.
- Review small `match_score - match_runner_up_score` margins; validate task-specific cutoffs on labelled data with fixed settings. Review NULL/single-candidate rows separately.
- Expected quality (`bench/text/granite-heldout5.md`): about 9 in 10 messy EN↔DE first hits, 95–99% same-language; aliases without shared words are weak (AUC ≈0.69), so review low-margin rows.
- Number tokenization uses the first 64 KiB, ending at a UTF-8 boundary; later numbers do not contribute.
- Number tokens use decimal comma/point and exact unit scaling; ordered 2–4 dimension tuples;
  explicit NPS→DN nominal correspondence; DN/PN; DIN/ISO/EN; bearing-style codes; mm/cm/m,
  W/kW, V/kV, bar/kPa/MPa; poles; compact codes B3/S1. Earlier recognized spans win.
  Repetition does not increase weight. Empty Q contributes zero. Tversky is `|Q∩C| / (|Q∩C| + |Q\C| + 0.25 × |C\Q|)`.
- PN-as-bar is a fixture assumption, not pressure/temperature safety equivalence. Bare numbers
  are ignored. Thousands separators, scientific notation, non-ASCII digits, bare inches,
  mixed-unit tuples, ranges/tolerances and unlisted NPS conversions are unsupported; partial
  matches can remain. Consult `docs/api/12-text.md` for the frozen table and full rule order.
- Result row order is unspecified; use `ORDER BY` on an input key when needed.
- Exact block scoring visits every partition; fixed summation and distinct-key merging preserve score bits and tie order across budgets/threads.
- `anofox_tab_text_catalogue_memory` defaults to 25% of DuckDB's `memory_limit`; an absolute size such as `'2GB'` is accepted. One reservation covers the entire execution, regardless of threads or concurrent locals, including blocks, request batches, text staging and the shared cache. Spilled requests are decoded once per batch; workers share each block loaded once per batch. Too small for one block or request is an error. Model/runtime and DuckDB input/output buffers have separate accounting, so this is not a process RSS cap. Text staging is capped at 64 KiB before copies; original output text is preserved.
- On the measured Ryzen 9 host at eight threads, 10k unique requests against 10k/100k development descriptions took 7.0/34.2 minutes including inference (64 MB catalogue budget). See `bench/text/catalogue-scale.md` for phase costs, execution counters, total RSS and historical thread scaling.
- With `numbers := false`, numeric token nodes are not built or charged to the text-staging allowance.
- A best/runner-up state costs 64 bytes per decoded request, plus one 64-byte partial state per worker for resident scoring. These states, request vectors and numeric sets are budgeted by batch; no result array grows with the whole request table.
- Model/provisioning settings are shared with `text_embed`; `anofox_tab_text_match_model` has no effect.

```sql
CREATE TEMP TABLE mapping_requests(description VARCHAR);
INSERT INTO mapping_requests VALUES (NULL);
CREATE TEMP TABLE mapping_catalogue(id INTEGER, description VARCHAR);
SELECT * FROM text_map_to_catalogue('mapping_requests', 'description',
                                  'mapping_catalogue', 'id', 'description');
```

Model weights and inference allocations sit outside DuckDB’s `memory_limit`; DuckDB-managed buffers count against it.

## Typed pair and record matching

- `text_match_score(a, b, kind := 'auto', region := NULL, truncate := true)`
  returns score, kind, status, components, evidence, truncated_a and truncated_b
  in a STRUCT. Inspect status before using score; abstentions have NULL scores.
- Strict kinds email/phone/vat/iban/number/date/money/identifier validate and
  normalize without models (German `05.01.2024` / `1.200,50` are rejected by strict `date`/`money`).
  Fuzzy person_name/company_name/address/material_text/free_text reuse Granite; `address`
  requires existing postal assets and loads libpostal (~3 GB RSS, seconds on first use).
  Similarity is not a probability. Conflicting structured auto evidence abstains.
- `text_match_records(table, pair_id_column, left_columns, right_columns,
  use_decide := false, allow_remote := false, truncate := true, region := NULL,
  decide_model := NULL, sample_size := 200, kinds := MAP {...})` requires unique non-NULL
  pair IDs and renames the key column to `record_pair_id` in the output. Kinds maps left names.
  Auto-inference may drop human-name columns (`unresolved_column_type`); check `text_match_types`
  and pass explicit `kinds` or `use_decide := true`. All optional args are named-only.
  It emits flat record_* output and ordered record_fields details. At least two
  ordinary fields must be jointly usable; weights are person/material .50,
  company .30 and other ordinary kinds .10. Categorical kind is a constraint
  excluded from counts; insufficient data wins over its conflict.
- `text_match_types(table, left_columns, right_columns)` previews detection
  without scoring. Both wrappers accept region, kinds, sample_size=200 (20–10000),
  use_decide=false, decide_model=NULL, allow_remote=false. Records additionally
  accept truncate=true. Optional decide needs anofox_decide; remote use is opt-in.
- Canonical names have the anofox_tab_ prefix. Full schemas, formulas and runnable
  examples are in docs/api/12-text.md under Typed pair matching.

Fuzzy matching batches inputs per DuckDB chunk through the shared Granite pool.
Unknown-kind errors list the accepted scalar kinds. Performance depends on cache
state, input lengths and available workers; consult the development parity report
for measurements, not a throughput guarantee.


Matching details: NULL input returns a NULL STRUCT; blank returns status missing.
Group with coalesce((r).status,'missing'). Money accepts CUR amount, dot decimal,
at most three fractional digits. Header hints use left column names only.
The types report exposes type_method (no reserved-word quoting required).
KIND compares any native scalar as trimmed NFC text; 10='10', '010'!='10'; DECIMAL 10.00 differs from INTEGER 10.
VAT uses checksum validation. Material attribute vetoes count as strict conflicts.
Oversize fields (>64 KiB) return too_long. With truncate=false, classic work
above a 262144 code-point product also returns too_long. With truncate=true,
Monge–Elkan uses a 512-code-point normalized-text window without that work gate. The 512 gate counts Unicode code points on both DuckDB versions.
Auto yielding applies only within person_name/company_name/material_text/free_text;
other disagreements remain ambiguous. Differing specific kinds in that set use
free_text with unresolved_text. Column samples exclude bad input and merge unsigned
number votes into identifier when identifier evidence exists and no signed or
fractional values occur. Bad KIND values abstain (insufficient still wins). Same-kind invalid input returns invalid.

Mixed E.164/national phone columns can resolve to phone when all sampled values
are phone-shaped and there is no conflicting structured evidence. National
values still require a suitable region to validate. Ambiguous scalar results
have NULL kind. Unresolved record fields retain unresolved_column_type evidence
and are excluded from eligibility and scoring; at least two other fields must remain.

Practice-v2 matching rules recognize explicit material lengths, dimensions,
diameters and inch fractions, plus expanded sealing materials and German names.
An attribute stated on only one side never establishes a veto. Address unit
conflicts require corroborating street, house number and postcode; bare units
and labelled apartment/floor forms are supported. Record eligibility requires
at least two usable ordinary fields; invalid-column counts remain reported.
These rule changes do not change scoring weights or approve new benchmark floors.

Company matching clips cosine to [0,1] and uses .10 cosine + .85 core
Monge–Elkan + .05 legal Jaccard, minus .10 per unmatched distinctive token (cap .60).
Exact initialisms also use all non-legal words (IBM and AIG). Connective tokens
stay in the core unless part of a recognized multi-token legal form; empty cores
fall back to the full expanded name. Missing company results expose the same
13 component keys. Auto detection recognizes trailing legal forms only.

Apartment/unit and floor evidence are separate and only contradict attributes
present on both sides, with matching street, house and postcode required.
Inch evidence preserves mixed fractions and normalized double-prime markers;
decimal spellings 1.0, 1,0 and 1 compare equally without floating-point rounding.

Jaro–Winkler components and the inner measure of Monge–Elkan come from the
host DuckDB. Scores for non-ASCII text can differ slightly between supported
DuckDB lines. The weights and normalization rules are the same on both lines;
parity compares against classical reference components recomputed on that host.

Phase X (v2.1, before material v3) measurement on 16,023 v3 and spent6 scalar pairs (including 423 supplementary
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


Material v3 uses the same .60 cosine / .10 whole-string host Jaro–Winkler /
.30 symmetric token Monge–Elkan weights. Seal aliases and single metric-length
notation are normalized for both Granite and the classical measures; classical
casefolding is retained. A fixed .10 penalty applies when both descriptions
contain nonempty, disjoint model-code sets. At least one shared code, or a code stated on only
one side, prevents a code penalty. Components expose `code_conflict` and `code_penalty`;
`material_code_conflict` is evidence, not a strict veto. Existing attribute vetoes
still inspect the original text. Other kinds and record weights are unchanged.


### Material v3 limitations

- At least one shared code suppresses the penalty. Shared grades or slash-code prefixes can hide another conflict.
- Some real codes are masked as dimensions/grades (C100/H200). Alphabetic codes need lowercase ASCII somewhere in the description; lowercase units can enable uppercase product words as codes.
- Hyphen/spacing variants, attached units, seal-plus-hardness and uncovered trade names can create false conflicts.
- Seal aliases are finite (11/26 audited spellings). Spelled-out names do not generally activate the strict seal veto, which still reads the original text.

## Record deduplication

Use `text_dedupe_clusters(table_name, id_column, columns VARCHAR[],
 kinds := MAP {}, region := NULL, truncate := true, sample_size := 200,
 use_decide := false, decide_model := NULL, model := NULL, allow_remote := false,
 block_by := [], block_k := 20, max_strict_group := 1000,
 threshold := 0.93, retrieval := 'auto', output := 'clusters')` (canonical prefix `anofox_tab_`).
`model` is accepted as an alias for `decide_model` across `text_match_records`, `text_match_types`,
and `text_dedupe_clusters`; conflicting values or unused decide options when `use_decide := false`
raise a `BinderException`. Frozen defaults are `block_k = 20`, `threshold = 0.93` (omitting or `NULL` selects `0.93`),
and `retrieval = 'auto'`. IDs must be unique and non-NULL integer/decimal/date-time/UUID/VARCHAR.
At least two mapped fields must be non-KIND. Types are inferred across the source,
not its candidate pairs. TEMP tables and current transaction changes are visible.

Blocks compare typed values, with binary strings and NULL matching NULL.
Candidates combine per-row Granite nearest neighbours and valid same-column
email/VAT/IBAN/identifier equality. `block_k` is 1–1000 (default `20`);
`max_strict_group` is 2–1000. Oversized strict groups are skipped entirely and counted.
Map structured SKU, part-code or equipment series columns as `'identifier'` (not
`'material_text'`) when descriptions share boilerplate specs so differing codes enforce
a `strict_conflict` veto. `material_text` recognizes comma/colon/hyphen-delimited specs
(`DN, 80`, `PN, 63`, `150, mm`), voltages (`24VDC`/`400VAC`, preserving decimal commas),
and EN/DE elastomer aliases (`Ethylene-Propylene` ↔ `EPDM`). Invalid `phone` and `vat`
values (e.g., bad checksums or Swiss `CHE-... MWST`) are reported in `record_invalid_columns`
and `record_fields` without aborting scoring when at least two other fields are usable;
case- and `ß`↔`ss`-folded identical `person_name`/`address` values score cosine `1.0`.
Strict-only queries do not need a model download. Fuzzy queries
use pinned Granite. The query-local singleton cache reserves lazily: 4 KiB per configured
`anofox_tab_text_cache_size` entry, capped at 128 MiB and memory_limit/16.
Deterministic key-order eviction recomputes vectors without changing results.

Tiered retrieval (`retrieval := 'auto'`, `'exact'`, `'duckir'`, `'vss'`):
- `'exact'`, or `'auto'` on blocks `<= 2,048` rows: uses Exact AVX2
  (SIMD prefilter + exact `CatalogueDotScore`, bit-exact across worker counts).
- `'auto'` on blocks `> 2,048` rows: on DuckDB `2.0+`, probes `duckdb_extensions()` and
  tries locally installed `duckir` -> locally installed `vss` -> built-in deterministic
  IVF-Flat ANN prefilter with exact `CatalogueDotScore` rescoring (falling back to Exact
  AVX2 on zero-variance or low-memory blocks; zero network `INSTALL`, no global setting
  mutation; cancellation propagates without fallback).
- Explicit `'duckir'` or `'vss'` requires DuckDB `2.0+` and locally installed extensions.
- Zero-variance fallback: if all non-empty retrieval vectors in a block are identical,
  `'auto'` skips `duckir` and falls back to `vss` -> Exact AVX2, while explicit
  `retrieval := 'duckir'` raises an error.

Clusters output: `id, cluster_id, cluster_size, best_match_id, best_score,
candidate_count, abstained_count, vetoed_count, below_threshold_count,
strict_groups_skipped_count, retrieval_invalid_parts, retrieval_too_long_parts,
score_method, threshold`. Cluster IDs are component minima; best matches are
accepted incident neighbours. Connected components permit chains whose endpoints
disagree. Singletons retain their IDs and have NULL best matches.

Pairs output: `a, b`, record outputs except `record_pair_id`, then
`veto_reason, veto_orientation, score_orientation, candidate_sources, is_edge,
threshold, score_method`. Both orientations must be ok and conflict-free for an
edge. Inspect vetoes even if the selected score exceeds the threshold: the losing
orientation can veto. Pairs include rejected candidates and can be large.
Use ORDER BY for presentation. See `docs/api/12-text.md` for the full schemas and
runnable examples with frozen defaults.

Dedupe orders IDs by their typed value, with VARCHAR IDs ordered by binary bytes,
independently of declared collation. This order defines canonical pairs, component
minima and best-peer ties. For example, NOCASE IDs 'B' and 'a' produce the pair
('B','a') and cluster ID 'B', even though a collated SQL comparison may disagree.
VARCHAR IDs may contain at most 1,048,576 bytes; larger IDs raise
`VARCHAR id exceeds maximum 1048576 bytes`.

## DuckDB 2.0+ dialect

With `SET current_dialect = 'tabular';` you can write `TABULAR EXTRACT [SQL] (<labels>) FROM <table>.<col> [AS COLUMNS | AS SPANS] [WITH (...)]` (defaults to `AS COLUMNS`), `TABULAR MAP [SQL] <col> FROM <src> TO CATALOGUE <cat> (<id>, <desc>) [WITH (...)]`, `TABULAR MATCH [SQL] ON <tbl> BY <pair_id> (<l> = <r> [AS <kind>], ...) [WITH (...)]` (`BY <pair_id>` is mandatory), `TABULAR MATCH TYPES [SQL] ON <tbl> (<l> = <r> [AS <kind>], ...) [WITH (...)]` (`BY` is forbidden), `TABULAR DEDUPE [SQL] ON <tbl> BY <id> (<col> [AS <kind>], ...) [BLOCK BY (<cols>)] [WITH (...)]` (rejects duplicate `AS` + `WITH (kinds = ...)` or `BLOCK BY` + `WITH (block_by = ...)`), inline `TABULAR EXTRACT ...` and `TABULAR MATCH SCORE <a> AGAINST <b> [AS <kind>]`, and `SHOW TABULAR MODELS | STATUS`. `text_embed` remains a standard SQL function. See `docs/guides/tabular-sql-dialect.md`.

For shared `ggml` runtime, SHA-256 model store, Granite/GLiNER2 pipeline, hybrid Tversky scoring, and tiered ANN deduplication internals, see `docs/architecture/06-local-text-models-and-dedupe.md` (and `docs/architecture/07-duckdb-compat-and-peg-dialect.md` for PEG lowering).
