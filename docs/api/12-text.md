# Local text models

The shared runtime provisions and inspects local text models. NER, Granite and E5 embeddings use the shared executor pool implementation.
Model downloads use a pinned mirror revision and verify every file's size and SHA-256
before an atomic rename. Inference uses the ggml CPU backend; input text stays local.

## `text_model_status`

Canonical name: `anofox_tab_text_model_status`. Table function, no arguments.
Returns every registered model, including the three existing NER models.

| Column | Type | Meaning |
|---|---|---|
| `model` | `VARCHAR` | Registered model name |
| `task` | `VARCHAR` | Task: `ner`, `embed` or `extract` |
| `status` | `VARCHAR` | `ready`, `not_downloaded` or `not_available` |
| `path` | `VARCHAR` | Primary weights file in the local cache |
| `size_mb` | `DOUBLE` | Sum of registered artifact bytes divided by 1024², including missing files |
| `languages` | `VARCHAR[]` | Model languages |
| `backend` | `VARCHAR` | `ggml` |
| `active` | `BOOLEAN` | Selected model in the caller's context for its task; does not imply weights are loaded |

`ready` means every registered artifact exists with its exact registry size. Status
checks do not hash file contents: same-size corruption can still report `ready`.
Full SHA-256 verification happens when loading or downloading a model. Missing files
or size mismatches report `not_downloaded`; inspecting status never downloads or removes files. A platform
without the backend reports `not_available`. Status inspection does not load model weights.

```sql
SELECT model, task, status, languages, active FROM text_model_status();
```

NER caches remain at `~/.duckdb/extensions/anofox/ner/<model>/2/`. New task models use
`~/.duckdb/extensions/anofox/text/<model>/<format>/`. `anofox_ner_status()` retains its
existing single-row schema, uppercase load states and inference diagnostics; it observes
the same selected NER model and cache path. A downloaded model may be `ready` here while
NER still reports `NOT_LOADED` until the first inference.

## `text_download_model`

Canonical name: `anofox_tab_text_download_model`. Table function:
`text_download_model(model VARCHAR)` returns `model VARCHAR, task VARCHAR, path VARCHAR,
size_mb DOUBLE, status VARCHAR`. The model argument is constant and resolved at bind time.
The mirror and access settings are read from the caller at execution time; the model
ID and artifact revision remain fixed at bind time.

File mirrors must have an empty host or `localhost`; remote hosts and UNC paths
(including encoded leading separators) are rejected at SET and transfer time.
Query interruption also cancels waits for another connection to load or download
the same model. Downloads fail closed if curl cannot enforce the security limits.

The call downloads and verifies one model even when `anofox_tab_text_auto_download` is
false. Existing valid files are verified and reused. A corrupt file is replaced within the same call. The temporary file is flushed and
synced before atomic publication; unsuccessful transfers clean it up. Success returns `ready`.
Both explicit and automatic transfers require `enable_external_access=true`, including
`file://` mirrors. A denial raises `PermissionException` naming that setting; already
cached verified models can load with external access disabled. Transfers allow only
`https://` and `file://`, follow at most five redirects (HTTPS only), and cap each
transfer at 1.2 times its registered size. Query interruption cancels transfers.
The path and size use the same definitions as `text_model_status()`.

```sql
SET anofox_tab_text_auto_download = false;
SELECT model, task, status FROM text_download_model('bert-multi');
RESET anofox_tab_text_auto_download;
```

An unknown name or NULL raises a `BinderException` prefixed with `text_download_model:`;
unknown-name errors list the available models. Missing, corrupt or inaccessible artifacts
raise an `InvalidInputException` with the same prefix. On an unsupported platform the error
names the platform. Downloads happen during execution, so binding or explaining a call
alone does not download anything.

### Offline `file://` mirror layout

A single `anofox_tab_text_model_base_url` override spans all model families (`ner`, `embed`,
`extract`). Mirrors use a **flat** `<base>/<model>/<file>` layout — unlike the local cache,
which includes a `<format>` directory (`~/.duckdb/extensions/anofox/text/<model>/<format>/<file>`
or `~/.duckdb/extensions/anofox/ner/<model>/2/<file>`). For example, to mirror a cached model:

```bash
mkdir -p /srv/anofox-mirror/gliner2-multi-v1
ln -s ~/.duckdb/extensions/anofox/text/gliner2-multi-v1/gliner2-q8-v1/* /srv/anofox-mirror/gliner2-multi-v1/
```

Include every model family you call in the same mirror directory, because setting
`anofox_tab_text_model_base_url` overrides the default pinned mirror for all of them.

## Settings

See [text settings](../reference/configuration.md#text-models). The old NER model, mirror,
auto-download and cache-size names are deprecated aliases with synchronized values.
`anofox_ner_device` and `anofox_ner_required` remain specific to NER.

Matching functions are supplied by the text matching module. Extraction uses `text_extract` (see below).

## Runtime adapter contract

NER shares successfully loaded models process-wide. Embeddings share their tokenizer,
weights and executor pool by (model, revision, format), across expressions, statements
and connections. Successful artifacts are verified once per process; waiting for a
cold load is interruptible. Caller settings and failures are not cached as resources.
Each connection selects its own model and keeps its own NER failure state and typed
result cache. Changing a model selection takes effect on the next statement and can
reuse an already-loaded model. Settings retain DuckDB SESSION/GLOBAL scope, including
synchronized deprecated aliases; concurrent GLOBAL alias writes are serialized through
statement completion.

The executor budget is fixed when the shared model first loads, using that caller's
`threads` capped by physical cores and `anofox_tab_text_max_workers` (`INTEGER`, default `8`,
valid `1..64`). Later callers reuse that budget; changing `threads` does not rebuild the pool.
`text_embed` pipelines multiple batches asynchronously across pool slots and keeps a bounded
cross-chunk LRU cache sized by `anofox_tab_text_cache_size` (`0` disables caching). Independent
model revisions have independent pools.
The batch API accepts optional segment IDs with the same flattened shape as token IDs;
IDs are copied before queueing and retained through coalescing. NER supplies zero
segment IDs; paired-text adapters can supply nonzero second-sequence IDs.

## `text_embed`

Canonical name: `anofox_tab_text_embed`. Signature:
`text_embed(text VARCHAR, kind VARCHAR := 'passage', model VARCHAR := NULL, truncate BOOLEAN := true)`.
The model defaults to `anofox_tab_text_embed_model`, currently `granite-embedding-278m-multilingual`.
It returns an L2-normalized `FLOAT[768]`; explicitly selecting `multilingual-e5-small` returns `FLOAT[384]`. Model, kind and truncate must be constant;
the model is fixed at bind time, including in prepared statements. Named arguments
work in any subset and order on both supported DuckDB versions. Kind and model
require VARCHAR values; truncate requires BOOLEAN (strings and numbers are rejected). NULL text propagates without loading a model;
empty or whitespace-only text produces its model-specific vector (watch out: empty strings
can still have a high non-zero cosine similarity — around `0.63` on Granite — to arbitrary
text, so filter blank strings with `nullif(trim(x), '')` before ranking). A NULL model selects
the setting; NULL kind or truncate is an error. Kind is case-insensitive `query` or `passage`.

Granite uses CLS pooling and no prefix: `kind` is validated but has no effect.
For e5-small, use `query` for a search request and `passage` for catalogue/document candidates.
For symmetric duplicate or similarity comparisons, use `passage` on both sides,
consistently. For e5-small the corresponding prefix is always added, even if already present in
text. Unigram tokenization, attention-mask mean pooling and host L2 normalization
follow E5; Granite instead selects the first (CLS) hidden vector before host L2. Inputs are first byte-bounded at a UTF-8 boundary (64 KiB including prefix),
then limited to 512 tokens including prefix and special tokens. `truncate := false`
raises an error if either limit would truncate; truncation logs once per chunk at Info.

```sql
SELECT typeof(text_embed(NULL, kind := 'query', truncate := false)); -- FLOAT[768]
```

After provisioning the verified local model, rank candidates by cosine, with id as
the tie-breaker:

```sql
WITH catalogue(id, description) AS (
    VALUES (1, 'Stainless steel screw M10'), (2, 'Brass pipe connector')
), candidates AS (
    SELECT id, text_embed(description, kind := 'passage') AS embedding FROM catalogue
), request AS (
    SELECT text_embed('steel screw', kind := 'query') AS embedding
)
SELECT id, array_cosine_similarity(c.embedding, q.embedding) AS similarity
FROM candidates c CROSS JOIN request q
ORDER BY similarity DESC, id
LIMIT 10;
```

Similarity is a ranking score, not a calibrated probability. Multilingual support
is not a guarantee of cross-language matching quality. Historically, e5-small failed
the frozen heldout2 fixture:
DE→EN material recall@1 was **0.087912 < 0.12** and recall@10 **0.263736 < 0.28**.
HF fails the same floors. [Full historical verdict](../../bench/text/embed-phase2-results.md#heldout2--single-final-evaluation).
Those e5-small quality gates remain failed and unchanged. Granite validation is recorded in [the Granite report](../../bench/text/granite-validation-results.md);
the Granite heldout5 floors passed in the
[single heldout5 evaluation](../../bench/text/granite-heldout5.md). GTE remains removed
following its [heldout3 failure](../../bench/text/gte-heldout3.md).
Aliases without shared words remain weak (AUC about 0.69); use labelled examples
and manual review for identity matching.
Only fp32 is registered for either model; q8 is an unregistered experiment.

Length-bucketed batches preserve exact independence from row order and thread count
for a fixed composition. Across batch compositions, chunk boundaries and singleton
execution, cosine similarity is at least **0.99999**. Vectors may differ in the last
bits between runs: **do not use exact-vector joins or `DISTINCT` on vectors**. Later
dedupe/catalogue functions break ties by id. [Bucket and memory bounds](../dev/text-models-design.md#embedding-implementation-and-current-quality-decision).

Literal calls are constant-foldable. Planning, including `EXPLAIN`, can therefore
load or provision a model; use NULL for metadata-only examples. The shared resource
cache survives statements, and its initial thread budget is fixed by the first load.
`anofox_tab_text_cache_size` controls per-connection LRU results for NER and `text_extract`,
plus the dedupe query cache; it does not cache outputs of the `text_embed` scalar.

When `anofox_tab_text_model_base_url` is empty, downloads resolve to the pinned Hugging Face
mirror `https://huggingface.co/datazoo/anofox-text-models/resolve/d542e9144765b043531a603882f4ed58d31379ba/`
for both `granite-embedding-278m-multilingual` (1,068 MiB) and `multilingual-e5-small`
(465 MiB). You can also override `anofox_tab_text_model_base_url` with a verified flat
`file://` or `https://` mirror and call `text_download_model(...)`.
The catalog reports `FLOAT[768]` for `text_embed`; `multilingual-e5-small` dynamically returns `FLOAT[384]`.
Already verified cached resources work offline. Changing the mirror does not replace a loaded
model with the same immutable registry key; restart the process after repairing artifacts.

## `text_extract`

Canonical name: `anofox_tab_text_extract`. Signature:
`text_extract(text VARCHAR, labels VARCHAR[], threshold DOUBLE := 0.5, model VARCHAR := NULL)`.
Runs zero-shot EN/DE span extraction locally with `gliner2-multi-v1` (default `anofox_tab_text_extract_model`,
Apache-2.0, `q8_0` weights, 368 MiB total; `f32` is supported in the exporter/runtime API for parity checks).
Returns `LIST(STRUCT(type VARCHAR, text VARCHAR, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE))` —
the same struct schema as `pii_detect`, with UTF-8 byte offsets and an exclusive `end_pos`.

To slice original text by byte offset in DuckDB 2.0 (where `substr()` is character-based and
`octet_length(VARCHAR)` is not available; use `octet_length(encode(text))` for byte length),
use 1-based inclusive slicing on the encoded bytes:
`decode(array_slice(encode(text), start_pos + 1, end_pos))`.

**German decimal-comma caveat:** upstream GLiNER2's `WhitespaceTokenSplitter` splits both
`2,50` and `2.50` into three tokens (`'2'`, `','`/`'.'`, `'50'`), and the pretrained weights
score decimal-comma quantities less reliably (for example `'Drehstrommotor 2,50 kW 400 V'`
returns `'2'` and `'50'` as separate `quantity` spans, whereas `'2.50 kW'` returns `'2.50'`).
The extension matches upstream GLiNER2's splitter verbatim to preserve `heldout2` parity.

- `text` and `labels` are row-wise inputs; NULL `text` or NULL `labels` returns NULL without loading a model.
- `labels` must be non-empty with no NULL or empty strings, and at most 32 unique labels (duplicates are removed,
  keeping the first occurrence and exact spelling in `type`). Invalid label lists fail before any model download/load.
- `threshold` (default `0.5`, constant numeric in `[0, 1]`) and `model` (default NULL, constant VARCHAR) accept
  positional or named `:=` arguments in any subset and order on both DuckDB v2.0.1 and v1.5.6.
- Long notes use overlapping whole-word windows (512-subword budget, at least 64 subwords and 7 words of overlap)
  merged globally per label by confidence, with original UTF-8 byte offsets preserved.
- Written EN/DE unit-abbreviation trailing periods are attached for `unit` spans (Duden D2 rule:
  `stck, stk, st, pck, pkt, ktn, kart, fl, rl, btl, gb, pcs, pc, pkg, ctn, ea, qty`), matching the gated heldout2
  evaluation in `bench/text/verdict.json` (`q8` exact F1: EN 0.9062, DE 0.8643; 99.58% agreement vs `f32`).
- Spans are sorted by `start_pos` (then `end_pos`, `type`). Different labels may overlap; within one label,
  greedy confidence-first selection prevents overlap.
- `anofox_tab_text_cache_size` caches pre-threshold merged spans per connection for `threshold >= 0.01`, keyed by
  `(model, revision, format, text, labels)`, so changing `threshold` within `[0.01, 1]` reuses cached inference.
  Calls with `threshold < 0.01` run directly without storing low-score candidates in the LRU cache.
- Downloads automatically on first use (or explicitly via `text_download_model('gliner2-multi-v1')`) from the
  pinned Hugging Face revision `https://huggingface.co/datazoo/anofox-text-models/resolve/d542e9144765b043531a603882f4ed58d31379ba/`.
  Override `anofox_tab_text_model_base_url` with a verified `file://` or `https://` mirror for offline provisioning.

```sql
SELECT typeof(text_extract(NULL, ['quantity', 'unit', 'product'], threshold := 0.5)) = typeof(pii_detect(NULL));
```

After provisioning the verified local model:

```sql
SELECT text_extract('Please ship 3 pcs. stainless bolts M10.', ['quantity', 'unit', 'product']);
```

## `text_map_to_catalogue`

Canonical name: `anofox_tab_text_map_to_catalogue`. Signature:
`text_map_to_catalogue(table VARCHAR, text_column VARCHAR, catalogue VARCHAR,
catalogue_id_column VARCHAR, catalogue_text_column VARCHAR,
min_score DOUBLE := NULL, numbers BOOLEAN := true, embed_model VARCHAR := NULL)`.

Maps every input row to a catalogue key. Table and column names are constant strings;
optional arguments are named. Both text columns must be VARCHAR. Keys must be orderable, and keep their original SQL type. NULL catalogue texts and NULL keys
are skipped. Temporary tables, views, quoted/schema-qualified names and uncommitted
rows work: both scans run in the caller's transaction. Input columns named like any
of the seven output columns below must first be renamed in a view.

| Appended column | Type | Meaning |
|---|---|---|
| `match_id` | catalogue key type | Best key; NULL below `min_score` |
| `match_text` | VARCHAR | Best catalogue description, retained on rejection |
| `match_score` | DOUBLE | Cosine, optionally plus 0.75 × number Tversky |
| `match_score_method` | VARCHAR | `embedding+numbers` or `embedding` |
| `match_runner_up_id` | catalogue key type | Second distinct candidate key |
| `match_runner_up_text` | VARCHAR | Runner-up description |
| `match_runner_up_score` | DOUBLE | Runner-up score by the same method |

Every input column precedes these columns. A NULL request or empty eligible catalogue
produces NULL in all seven match columns. An empty string is embedded normally.
A single eligible key has NULL runner-up columns.

The catalogue descriptions are embedded once per execution with
`kind := 'passage'`. Requests use `kind := 'query'`. Model selection
is fixed at bind time: `embed_model`, else `anofox_tab_text_embed_model`. This uses the
same local provisioning, resource cache, truncation and thread budget as `text_embed`.
The default is Granite; `kind` is validated but has no effect for it, so both roles
use the same unprefixed embedding.
NULL-only requests and empty catalogues do not load a model. Prepared executions rebuild the catalogue from their current transaction; embeddings of
catalogue rows are not cached across executions (a 1,000-row catalogue is re-embedded on every
call, so narrow queries or tune thresholds on a representative subset first).

Every eligible catalogue key is ranked by its **final score**, without a cosine shortlist.
With `numbers := true`, every description receives `cosine + 0.75 × Tversky(Q,D)`;
with `numbers := false`, cosine alone is used. Catalogue token sets are computed once
per execution; an empty query token set contributes zero without computing Tversky.
Exact duplicate key/text pairs are embedded once. When a key has multiple distinct
descriptions, its highest final-scoring description supplies that key's score. Only
the best and runner-up distinct keys are retained, using constant scoring scratch
space. Ties between keys choose the smaller key; tied descriptions of the same key
choose the lexically smaller text. VARCHAR keys and descriptions use byte comparison
for deduplication and ordering, even if the source columns have NOCASE or another
collation. There is no `top_k` option, **no reranker**, and
no `rerank` or `match_model` option. The optional names cross-encoder is not used.

### Bilingual catalogues

Use **one row per key** for the evaluated bilingual layout. Its text is the
nonempty `canonical_en` followed by nonempty `canonical_de`, joined with exactly
`' | '`. It embeds this entire joined string **once**, not each language separately,
not an average of language vectors, and not a per-language maximum. Granite's native
path adds no prefix, uses CLS pooling and L2 normalization. Numeric tokens are extracted
from that same joined string into one set; repeated specifications count once. Missing
one language leaves just the other language's text.

This mapper treats each supplied row as one description. Separate EN and DE rows with
the same key are embedded and tokenized separately, then the **maximum final score**
chooses that key's description. Their tokens are not unioned across rows. This supported
layout is **not the evaluated bilingual representation**, and can change rankings.
To reproduce the evaluated behavior, supply one joined row per key, preserving EN-then-DE
order and the separator, for example:

```sql
CREATE TEMP TABLE bilingual_canonical(id INTEGER, canonical_en VARCHAR, canonical_de VARCHAR);
INSERT INTO bilingual_canonical VALUES
    (1, 'Induction motor 2.5 kW 400 V', 'Drehstrommotor 2,5 kW 400 V'),
    (2, 'Steel screw M10', NULL);
CREATE TEMP VIEW bilingual_catalogue AS
SELECT id, concat_ws(' | ', nullif(canonical_en, ''), nullif(canonical_de, '')) AS description
FROM bilingual_canonical;
SELECT * FROM bilingual_catalogue ORDER BY id;
```

Pass `bilingual_catalogue`, `id`, and `description` as the catalogue arguments to the
mapper. The source above must already have one canonical record per key.
[Development provenance and parity checks](../dev/text-catalogue-parity.md) describe
how this representation was evaluated.

`min_score := NULL` means **no rejection**: no calibrated threshold exists. A finite
explicit threshold only nulls `match_id` when the best score is below it; score, text,
method and runner-up remain available for review. Scores range from **[-1, 1.75]**
with numbers and **[-1, 1]** without. Scores from the two settings are **not comparable**
and are not probabilities. Neither an out-of-catalogue guarantee nor an engineering safety judgment
can be inferred from it. Establish thresholds on representative labelled task data.

For review, compute `match_score - match_runner_up_score` as the margin. Sort rows
with both candidates by ascending margin and inspect the closest alternatives first.
Review NULL matches and single-candidate rows separately: a NULL runner-up is not
proof of a confident match. Label a representative sample, choose score and margin
cutoffs that meet your precision/recall needs, then validate them on a separate sample
using the same model, catalogue layout and `numbers` setting. There is no universal
margin cutoff.

**Expected quality.** On the evaluated material fixtures, about 9 in 10 messy EN↔DE
requests get the right key first; same-language first-hit rates are about 95–99%.
Aliases with no shared words are weak (AUC about 0.69), so review low-margin rows.
These are scoped results from development fixtures and
[one heldout5 evaluation](../../bench/text/granite-heldout5.md), not a guarantee for
other catalogues or identity-matching tasks.

Number tokenization reads at most the first **64 KiB** of each request and catalogue
description, backing up to a UTF-8 code-point boundary as `text_embed` does. Text
beyond that cap does not contribute number tokens; embeddings also have their model
token limit. Original input and `match_text` remain unchanged.

Number matching uses a sorted set of typed tokens, so repetition and joined bilingual
descriptions do not inflate agreement. Tversky is `|Q∩C| / (|Q∩C| + |Q\C| + 0.25 × |C\Q|)`, or zero when Q is empty.
A request-only token costs 1; a catalogue-only token costs 0.25.
For `DN32` versus `DN32 PN16 S1`, Tversky is 2/3 and the numeric contribution
is 0.5. More complete catalogue entries still incur a penalty; the reduced penalty
does not guarantee the correct winner when cosine favors another entry. Weight
0.75 and penalty 0.25 are fixed; there is no SQL weight option. Rules run in this priority order; a later overlapping
span is ignored:

1. ASCII lowercase and `×` → `x`; decimal point/comma with exact decimal scaling and
   insignificant fractional zeros removed.
2. Explicit NPS integer/fraction/mixed fraction → DN through the fixed nominal table:
   `1/8:6, 1/4:8, 3/8:10, 1/2:15, 3/4:20, 1:25, 1 1/4:32, 1 1/2:40,
   2:50, 2 1/2:65, 3:80, 3 1/2:90, 4:100, 5:125, 6:150, 8:200, 10:250,
   12:300, 14:350, 16:400, 18:450, 20:500, 22:550, 24:600`.
   These are nominal designations, not physical inch conversions.
3. DN → `dn:`; PN → `pressure:`; optional spaces/hyphens precede the decimal number.
4. Two to four ordered dimensions ending in mm/cm/m → one `tuple:length:` token in mm.
5. DIN/ISO/EN identifiers, including numeric hyphen/colon subparts → `standard:`.
6. At least three digits, hyphen, alphanumeric suffix containing a letter → `code:`.
7. Scalar mm/cm/m → mm, W/kW → W, V/kV → V, bar/kPa/MPa → bar.
8. Integer pole/poles/polig → `poles:`; one to three letters immediately joined to a
   decimal number → a generic `code:` token (e.g. B3 or S1).

Bare numbers, quantities, positions and numeric dates are ignored. PN-as-bar is a
**fixture notation assumption**, not a universal pressure/temperature equivalence.
Unlisted NPS sizes have no nominal conversion. Thousands separators, scientific notation,
non-ASCII digits, bare physical inches, mixed-unit tuples, ranges and tolerances are
unsupported; pieces may still match the simpler rules. Missing product identity and
invalid or adversarial specifications are not resolved. A tuple is ordered and never
compared as independent scalar lengths. For example `2,50 kW` and `2500 W` share
`power:2500`, while `2x3 cm` yields only `tuple:length:20,30`.

After provisioning the selected embedding model:

```sql
CREATE TEMP TABLE map_requests(request_id INTEGER, description VARCHAR);
INSERT INTO map_requests VALUES (1, 'Drehstrommotor 2,50 kW 400 V 4-polig B3');
CREATE TEMP TABLE map_materials(material_id INTEGER, description VARCHAR);
INSERT INTO map_materials VALUES
    (10, 'Induction motor 2.5 kW 400 V 4 poles B3'),
    (20, 'Induction motor 5.5 kW 400 V 4 poles B3');
SELECT request_id, match_id, match_score, match_runner_up_id
FROM text_map_to_catalogue('map_requests', 'description',
                          'map_materials', 'material_id', 'description');
```

Retrieval is exact, with scoring work proportional to requests × catalogue
descriptions × embedding dimension. Every block is visited: there is no partition
skipping, approximate mode or nearest-neighbour index. A fixed-order dot product
and a distinct-key top-two merge keep score bits and tie order identical across
partition sizes and thread counts. Catalogue keys are assigned dense IDs in the
original key order; descriptions are fetched only for the selected results.

`anofox_tab_text_catalogue_memory` defaults to **25% of DuckDB's `memory_limit`**.
Use an absolute size such as `SET anofox_tab_text_catalogue_memory = '2GB'` to set a
fixed budget. The budget includes resident vector blocks, number indexes and
build/scoring scratch, text staging, decoded requests and the shared query cache.
It is one reservation **per execution**, independent of the number of threads or
concurrent local states. Callers take turns using it; workers run in parallel
within its budget-sized batches. A block or request that cannot fit raises an
error naming the setting. Text is capped at 64 KiB on a UTF-8 boundary before
owning staging or deduplication; original input and match output texts are retained.
With `numbers := false`, numeric token nodes are neither built nor charged to text-staging workspace.

Result row order is unspecified; use `ORDER BY` on an input key when order matters.
The catalogue source is collected once into spillable storage. Small catalogues
publish immutable blocks for concurrent scoring. Larger ones retain embedded
blocks on spillable storage and buffer embedded requests. Each bounded request
batch is decoded once; every block is loaded once for that batch and shared
read-only across workers. Each spillable request buffer is drained before advancing its input batch,
so parallel inserts retain valid DuckDB batch indexes. Batch results are emitted immediately. Resident scoring
splits blocks among workers and merges their distinct-key states. Each description is embedded at
most once per execution. Concurrent singleton submissions feed the shared model executor with coalescing
disabled, keeping each forward’s shape fixed; prepared weight layouts are reused. Bounded execution-local caches reuse identical catalogue
and request texts; unique texts still need separate inference.

The budget is **not a process RSS limit**: shared model weights, inference
workspaces and DuckDB-managed collection/sort buffers are separate. DuckDB's
`memory_limit` and temporary directory govern its buffers; model weights and
inference allocations sit outside `memory_limit`. Original SQL input/output
payloads use DuckDB storage separately from the scoring reservation. A best and
runner-up state is **64 bytes per decoded request**; resident scoring additionally
keeps one 64-byte partial state per worker per decoded request. States, the 3,072-byte
Granite request vector and numeric token sets are budgeted within each batch,
not retained as a heap array for all requests. See [configuration](../reference/configuration.md#text-models).
Interrupts are checked while building and scoring blocks.
[Development parity evidence](../dev/text-catalogue-parity.md) covers normalization
and ranking separately from quality evaluation. [Scale measurements](../../bench/text/catalogue-scale.md)
separate inference from scoring and report total process RSS.

Runtime depends on both text length (inference) and requests × descriptions (scoring).
On a Ryzen 9 3950X, eight physical cores, the following runs used **10,000 unique
requests**, unique development-based catalogue texts, a **64 MB catalogue budget**
and DuckDB `memory_limit = '256MB'`. Times include real Granite inference.

| Descriptions | Model load (s) | Embedding (s) | Scoring (s) | Output (s) | Total (minutes) | Peak RSS (MiB) |
|---:|---:|---:|---:|---:|---:|---:|
| 10,000 | 1.51 | 414.03 | 2.20 | 0.33 | 6.97 | 977.3 |
| 100,000 | 1.52 | 2028.35 | 22.50 | 0.78 | 34.24 | 1212.6 |

The 100k scoring phase is slower than the previous implementation (22.50 versus
17.76 seconds), despite lower total time and RSS. These are measurements on a
shared development host, not latency guarantees.
Loading is serial; phase intervals can overlap. Both measured cases use the spill
path, loading each block once per request batch. The
[full report](../../bench/text/catalogue-scale.md) compares the previous implementation,
reports execution counters and inference counts, and keeps earlier one/four/eight-thread
results and estimates separately as historical evidence.

## Typed pair matching

Canonical names: `anofox_tab_text_match_score`, `anofox_tab_text_match_records`,
and `anofox_tab_text_match_types`.

`text_match_score(a VARCHAR, b VARCHAR, kind := 'auto', region := NULL, truncate := true)`
returns a STRUCT with `score DOUBLE, kind VARCHAR, status VARCHAR,
components MAP(VARCHAR, DOUBLE), evidence VARCHAR[], truncated_a BOOLEAN,
truncated_b BOOLEAN`. Named options must be constants. Region defaults to the
configured phone region.

Strict kinds are `email, phone, vat, iban, number, date, money, identifier`;
they validate and normalize before returning exact equality (0 or 1), without a
model. Fuzzy kinds are `person_name, company_name, address, material_text,
free_text`. They reuse the Granite embedding runtime and its provisioning settings.
Scores are similarities, not probabilities. NULL or blank input abstains; inspect
status and evidence before using a score. Auto detection accepts a single valid
email on each side as email; conflicting structured evidence is ambiguous.

Fuzzy formulas use clipped cosine C, host Jaro–Winkler J and symmetric token
Monge–Elkan M: person .70C+.30M, company .10C+.85 core-M+.05 legal-Jaccard minus the distinctive-token penalty, material
.60C+.10J+.30M, address/free text C. Components retain raw cosine.
Material number conflicts and parsed address conflicts veto matches. Address
comparison abstains when postal parsing assets are unavailable; it does not
download postal assets. **Resource warning:** when postal assets are present,
the first `address` comparison loads libpostal (~3 GB RSS and several seconds of
fixed initialization cost, even for a handful of strings).
Strict `date` and `money` kinds require canonical formats (ISO dates and `CUR amount`);
German formats such as `05.01.2024` and `1.200,50` are rejected as `invalid`.
Role-word evidence is diagnostic. With truncate=false,
overlength input reports too_long instead of scoring a truncated embedding.
The scalar has no categorical KIND constraint.

```sql
SELECT text_match_score('alice@example.com', 'alice@EXAMPLE.COM',
                        kind := 'email') AS comparison;
```

## Comparing paired records

`text_match_records(table_name, pair_id_column, left_columns VARCHAR[],
right_columns VARCHAR[], use_decide := false, allow_remote := false,
truncate := true, region := NULL, decide_model := NULL, model := NULL,
sample_size := 200, kinds := MAP {...})` compares aligned column lists in an existing relation.
`model` is accepted as an alias for `decide_model` (supplying both with different values, or
supplying either when `use_decide := false`, raises a `BinderException`).
The pair ID must be unique and non-NULL, and is **renamed to `record_pair_id`** in the
output. All optional parameters are named-only (note that `duckdb_functions()` displays
`**options` arguments flatly). Kinds maps left column names to kinds; omit it to infer
kinds. Each list must contain 1–64 columns. Auto-inference can leave human-name columns
unresolved (`unresolved_column_type`), silently dropping the 0.50-weighted `person_name`
field; inspect `text_match_types(...)` first and pass explicit `kinds := MAP {...}` or
`use_decide := true` when needed. Address columns load libpostal (~3 GB RSS and several
seconds on first use).

`text_match_types(table_name, left_columns, right_columns, ...)` accepts the
same detection options (without pair ID or truncate) and reports
column_name, right_column, kind, type_method, sampled_count, type_share,
type_confidence and type_evidence.
Both wrappers share native-type precedence, explicit overrides, exact header
hints and deterministic distinct-value sampling. Unresolved evidence abstains.
Optional decide requires the separately installed anofox_decide extension;
remote providers require allow_remote=true. sample_size accepts 20–10000.

Records return flat columns: record_pair_id, record_score, record_status,
record_coverage, record_compared_columns, record_total_columns,
record_missing_columns, record_invalid_columns, record_ambiguous_columns,
record_unavailable_columns, record_too_long_columns, record_strict_conflicts,
record_fields. The final column contains ordered per-field details.

At least two ordinary fields must be jointly usable. Coverage is informational.
Eligible scores use a normalized weighted mean: person/material .50, company
.30, every other ordinary kind .10. Invalid or unresolved fields cause
abstention. The record-only kind `kind` is an exact categorical constraint,
excluded from counts and weights; disagreement forces zero only after eligibility
is satisfied. Insufficient data wins over a KIND conflict.

```sql
CREATE TEMP TABLE matching_example AS
SELECT 1 id, 'alice@example.com' email_a, 'alice@EXAMPLE.COM' email_b,
       'A-001' code_a, 'A-001' code_b;
SELECT record_pair_id, record_score, record_status
FROM text_match_records('matching_example', 'id',
     ['email_a','code_a'], ['email_b','code_b'],
     kinds := MAP {'email_a':'email','code_a':'identifier'});
DROP TABLE matching_example;
```

Matching batches eligible fuzzy inputs across each DuckDB chunk through the shared
Granite worker pool and embedding cache. Strict and NULL paths do not enter that
batch. Unknown-kind errors list every accepted kind (including auto); categorical
kind is available only in records.

Development measurement: 8,840 pairs in 131.35 seconds (67.30 pairs/s) after
chunk batching; the reported earlier run was 8,800 in 941 seconds (9.35 pairs/s).
These runs had different cache/concurrency conditions and are not a controlled
speedup benchmark. See bench/text/match-v3/dev-parity.md for the latest run,
per-pair errors and the raw person-CV rounding-boundary explanation.
The [header-less record evaluation](../../bench/text/match-v3/auto-records.md)
also reports coverage: all seven columns now resolve as expected. National phone values without a
suitable region abstain per field.


NULL scalar input returns a NULL STRUCT; blank input returns status missing.
Use `coalesce((r).status,'missing')` when grouping both as missing.
Money text uses `CUR amount`: a supported currency code, a space, and a
dot-decimal amount with at most three fractional digits (for example EUR 12.340).
No locale-dependent decimal parsing or silent rounding is performed.
Record header hints read left column names only. KIND accepts native scalar
values as trimmed NFC text: integer 10 equals VARCHAR '10', but differs from '010'. DECIMAL 10.00 differs from INTEGER 10: KIND preserves
the literal trimmed text rather than comparing numeric values.
The type-report method column is `type_method` on both supported hosts.
Material attribute vetoes count in `record_strict_conflicts`.
Inputs over 64 KiB abstain as too_long per field. Classic similarity work is
bounded to a 262144 code-point product when truncate=false; excess returns
too_long. With truncate=true, Monge–Elkan uses the first 512 Unicode code
points of the normalized text and the work budget does not reject long input. The person/company/address gate is 512 Unicode code points.
Only person_name, company_name, material_text and free_text participate in
text-kind yielding: free_text yields to the other kind, and differing specific
kinds in this set use free_text with unresolved_text evidence. Every other
kind disagreement is ambiguous. Bad input is excluded from column inference.
In columns with identifier evidence and no signed or fractional values, unsigned
number votes merge into identifier; scalar detection is unchanged.
Bad KIND values make eligible records too_long/invalid; insufficient still wins. Same-kind validation
failure returns invalid; conflicting structured evidence remains ambiguous.
VAT comparison requires syntax and checksum validity, as vat_is_valid does.

```sql
SELECT coalesce((text_match_score(NULL, 'x')).status, 'missing') AS status;
```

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

Company components additionally expose `core_monge_elkan`, `legal_jaccard`,
`initialism`, `unmatched_distinctive` and `distinctive_penalty`. Legal forms are
position-independent and excluded from core ME. Missing forms use legal Jaccard
.5; differing stated forms emit `legal_conflict` without a veto. Exact initialisms
set core ME to one and suppress the unmatched penalty. Each non-generic core
token with best opposite-core JW below .90 incurs .10, capped at .60.

Company matching clips cosine to [0,1] and uses .10 cosine + .85 core
Monge–Elkan + .05 legal Jaccard, minus the unchanged distinctive-token penalty.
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

## Typed record deduplication

`text_dedupe_clusters(table_name VARCHAR, id_column VARCHAR, columns VARCHAR[],
 kinds MAP(VARCHAR,VARCHAR) := MAP {}, region VARCHAR := NULL,
 truncate BOOLEAN := true, sample_size BIGINT := 200, use_decide BOOLEAN := false,
 decide_model VARCHAR := NULL, model VARCHAR := NULL, allow_remote BOOLEAN := false,
 block_by VARCHAR[] := [], block_k BIGINT := 20, max_strict_group BIGINT := 1000,
 threshold DOUBLE := 0.93, retrieval VARCHAR := 'auto', output VARCHAR := 'clusters')`

Canonical name: `anofox_tab_text_dedupe_clusters`. The first three arguments are
positional; options are named constants (`model` is an alias for `decide_model`; passing
conflicting values or passing either with `use_decide := false` raises a `BinderException`).
The defaults are `block_k = 20`, `threshold = 0.93` (omitting `threshold` or passing `NULL`
selects `0.93`), and `retrieval = 'auto'`. See `bench/text/gates.json` for resource and
quality targets.

Record scoring includes three practical safeguards:
- `material_text` recognizes comma/colon/hyphen-delimited specs (`DN, 80`, `PN, 63`,
  `150, mm`), voltages (`24VDC` / `400VAC`, preserving decimal commas such as `24,5 vdc`),
  and expanded EN/DE elastomer aliases (`Ethylene-Propylene` ↔ `EPDM`, `FVMQ`, etc.).
- Invalid `phone` and `vat` values (such as legacy checksum typos or non-EU formats like
  Swiss `CHE-... MWST`) are reported in `record_invalid_columns` and `record_fields`, but do
  not force `record_status = 'invalid'` when at least two other fields are usable. Scalar
  `text_match_score`, 2-column insufficient records, and raw malformed UTF-8 remain strict.
- Case- and `ß`↔`ss`-folded identical `person_name` and `address` values receive cosine `1.0`.

The source is read in the caller's transaction, including TEMP tables and views.
IDs must be unique and non-NULL, with an integer, decimal, date/time, UUID or
VARCHAR type. String IDs and block keys compare by bytes even with a declared
collation. `block_by` accepts the same types; NULL block keys match NULL.
Mapped fields follow `text_match_records` serialization, kind overrides and
source-wide type inference. At least two mapped columns must be non-KIND.
Prepared statements rebuild source rows and inferred kinds at execution.

Candidates are the union of within-block Granite nearest neighbours and
same-column valid normalized email, VAT, IBAN or identifier equality.
`block_k` is neighbours **per row**, from 1 to 1000 (default `20`); ties use the smallest ID.
Candidate retrieval is controlled by `retrieval VARCHAR := 'auto'` (`'auto'`, `'exact'`,
`'duckir'`, or `'vss'`):

- **Exact AVX2 (`'exact'`, or `'auto'` for blocks `<= 2,048` rows):**
  scans flat contiguous tiles with SIMD prefiltering + exact `CatalogueDotScore` and is
  bit-exact across worker counts (capped by `anofox_tab_text_max_workers`, default `8`).
- **Tiered ANN (`'auto'` for blocks `> 2,048` rows):** on DuckDB `2.0+`, tries
  locally installed `duckir` (`DUCKIR_VSS` cosine index) first, then locally installed
  `vss` (`HNSW` cosine index); if neither ANN extension is installed locally (or on DuckDB
  `< 2.0`), uses a deterministic pure-C++ built-in IVF-Flat ANN prefilter with exact
  `CatalogueDotScore` rescoring (falling back cleanly to Exact AVX2 on zero-variance or
  low-memory blocks, with a `warn` trace recommending `block_by` / `duckir` / `vss`).
  Extension availability is probed via `duckdb_extensions()` before `LOAD`, so `'auto'`
  never triggers a network `INSTALL` and never mutates global settings. Query cancellation
  propagates immediately and never falls back across backends.
- **Explicit `'duckir'` / `'vss'`:** requires DuckDB `2.0+` (else a binder error)
  and locally installed extensions (else an invalid-input error).
- **Zero-variance fallback:** when every non-empty retrieval vector in a block is
  identical, `duckir`'s index cannot build; `'auto'` skips `duckir` and falls back
  to `vss` -> Exact AVX2, whereas explicit `retrieval := 'duckir'` raises an error
  advising `'auto'`, `'vss'`, or `'exact'`.

Regardless of retrieval backend, every candidate pair is scored deterministically
by the C++ pair kernel and grouped by deterministic union-find (`smallest ID` root).

Strict groups larger than `max_strict_group` (2–1000) are skipped entirely,
with warnings and per-row counters. Strict equality proposes a comparison; it
still needs two usable ordinary fields to form an edge. Strict-only inputs do
not load an embedding model. Fuzzy inputs use pinned Granite singleton inference.
Invalid UTF-8 and cells over 65,536 bytes are excluded from retrieval and keep
their scoring statuses. `truncate := false` omits an overlength retrieval vector.

Both scoring orientations are evaluated. When both are `ok`, the higher record
score wins (ties choose a→b). Otherwise an abstaining orientation wins. An edge
requires both statuses `ok`, score ≥ threshold, and no strict or KIND conflict
in either orientation. Components connect accepted edges transitively: endpoints
of a chain can disagree. There is no cluster-wide conflict check.

Clusters output has exactly these columns:

| Columns | Types and meaning |
|---|---|
| `id`, `cluster_id` | Original ID type; cluster ID is the smallest ID in the component |
| `cluster_size` | BIGINT |
| `best_match_id`, `best_score` | ID type and DOUBLE; best accepted incident edge, ties by peer ID; NULL for singletons |
| `candidate_count`, `abstained_count`, `vetoed_count`, `below_threshold_count` | BIGINT unique incident candidate counts; rejection categories are exclusive in this order |
| `strict_groups_skipped_count` | BIGINT oversized strict groups containing this row |
| `retrieval_invalid_parts`, `retrieval_too_long_parts` | BIGINT excluded retrieval parts |
| `score_method`, `threshold` | VARCHAR `typed_records` and DOUBLE effective threshold (default `0.93`) |

`output := 'pairs'` returns typed `a`, `b`, then all `text_match_records` columns
except `record_pair_id`, followed by `veto_reason`, `veto_orientation`,
`score_orientation`, `candidate_sources VARCHAR[]`, `is_edge BOOLEAN`,
`threshold DOUBLE`, `score_method VARCHAR`. Pairs are canonical (`a < b`),
unique, and include rejected/abstaining candidates. There are no synthetic
singleton or transitive pairs. `record_fields` describes the selected orientation.
`veto_reason` is NULL or `strict_conflict`, `kind_conflict`, or
`strict_conflict;kind_conflict`; it includes conflicts from the losing orientation.
`veto_orientation` is NULL, `a_to_b`, `b_to_a`, or `both`.
`candidate_sources` is the sorted subset of `embedding` and `strict`.
Pairs can be large because every field diagnostic is retained; storage spills
under DuckDB's memory limit. Use an explicit ORDER BY for presentation order.

```sql
CREATE TEMP TABLE dedupe_example(id INTEGER, email VARCHAR, reference VARCHAR);
INSERT INTO dedupe_example VALUES
    (1,'a@example.com','customer-7'), (2,'a@example.com','customer-7'),
    (3,NULL,NULL);
SET anofox_tab_text_auto_download = false;
-- Strict-only columns run offline without downloading or loading an embedding model,
-- using frozen defaults (threshold = 0.93, block_k = 20, retrieval = 'auto').
SELECT s.*, c.cluster_id, c.cluster_size, c.threshold
FROM dedupe_example s
JOIN text_dedupe_clusters('dedupe_example','id',['email','reference'],
    kinds := MAP {'email':'email','reference':'identifier'}) c
ON s.id=c.id ORDER BY s.id;
SELECT a,b,record_score,veto_reason,is_edge,threshold
FROM text_dedupe_clusters('dedupe_example','id',['email','reference'],
    kinds := MAP {'email':'email','reference':'identifier'},
    output := 'pairs') ORDER BY a,b;
RESET anofox_tab_text_auto_download;
DROP TABLE dedupe_example;
```

Dedupe aggregates fields serially and uses fixed singleton embedding shapes.
The ordinary pair matcher uses its existing batched embedding policy; scores
near a threshold can differ. The formula parity tolerance is 1e-5, not a promise
of bit equality with `text_match_records`. No external `cluster_matches`
compatibility is promised. Empty input returns no rows in either mode.

Dedupe orders IDs by their typed value, with VARCHAR IDs ordered by binary bytes,
independently of declared collation. This order defines canonical pairs, component
minima and best-peer ties. For example, NOCASE IDs 'B' and 'a' produce the pair
('B','a') and cluster ID 'B', even though a collated SQL comparison may disagree.
VARCHAR IDs may contain at most 1,048,576 bytes; larger IDs raise
`VARCHAR id exceeds maximum 1048576 bytes`.

## Related extensions and parsing boundaries

- **`text_extract` vs [`postal_parse_address`](02-postal.md):** `text_extract` locates spans inside
  free-form text (order notes, tickets, emails); pass an isolated address string to `postal_parse_address`
  (libpostal) when you need structured components (`road`, `house_number`, `postcode`, `city`, `country`).
- **`anofox-similarity`:** pair `text_extract` quantities and units with `parse_quantity` (verified on
  DuckDB v2.0.1 for scalar quantities such as `'5 pcs.'` and `'12 Stk.'`; compound dimensions such as
  `'120x135x7 mm'` return NULL fields). Use `cluster_matches`, MinHash/LSH and WL kernels for graph
  clustering and approximate blocking. Its hash-based `embed_text` placeholder is unrelated to
  `text_embed` vectors here; never compare them.
- **`anofox-decide`:** provides local zero-shot classification for `profile_semantic_types` and
  `semantic_check`.
- See [Text cleansing workflows](../guides/text-cleansing.md) for runnable end-to-end SQL recipes.

## See also

- [Guide: Text cleansing workflows](../guides/text-cleansing.md)
- [Guide: TABULAR SQL dialect](../guides/tabular-sql-dialect.md)
- [Architecture: Local Text Models & Deduplication](../architecture/06-local-text-models-and-dedupe.md)
- [Configuration: Text models](../reference/configuration.md#text-models)
