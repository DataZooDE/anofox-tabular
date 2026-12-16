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
| `task` | `VARCHAR` | Task: `ner` or `embed` |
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

## Settings

See [text settings](../reference/configuration.md#text-models). The old NER model, mirror,
auto-download and cache-size names are deprecated aliases with synchronized values.
`anofox_ner_device` and `anofox_ner_required` remain specific to NER.

Matching and extraction functions are supplied by their respective task modules.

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
`threads` capped by physical cores. Later callers reuse that budget; changing `threads`
does not rebuild the pool. Independent model revisions have independent pools.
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
empty text produces its model-specific vector. A NULL model selects the setting; NULL kind or truncate
is an error. Kind is case-insensitive `query` or `passage`.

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
no Granite floors have been set. GTE is removed from the registry after its
[heldout3 failure](../../bench/text/gte-heldout3.md);
floors await owner approval and fresh-data evaluation remains a merge requirement.
Only fp32 is registered for either model; q8 is an unregistered experiment.

Length-bucketed batches preserve exact independence from row order and thread count
for a fixed composition. Across batch compositions, chunk boundaries and singleton
execution, cosine similarity is at least **0.99999**. Vectors may differ in the last
bits between runs: **do not use exact-vector joins or `DISTINCT` on vectors**. Later
dedupe/catalogue functions break ties by id. [Bucket and memory bounds](../dev/text-models-design.md#embedding-implementation-and-current-quality-decision).

Literal calls are constant-foldable. Planning, including `EXPLAIN`, can therefore
load or provision a model; use NULL for metadata-only examples. The shared resource
cache survives statements, and its initial thread budget is fixed by the first load.
`anofox_tab_text_cache_size` currently controls NER results, not embedding outputs.

No public embedding artifact mirror is configured. Set `anofox_tab_text_model_base_url` to
a verified file/HTTPS mirror and call `text_download_model('granite-embedding-278m-multilingual')` (or `multilingual-e5-small`).
Missing-mirror errors take precedence over external-access errors. Already verified
cached resources work offline. Changing the mirror does not replace a loaded model
with the same immutable registry key; restart the process after repairing artifacts.
