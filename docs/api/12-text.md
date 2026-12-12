# Local text models

The shared runtime provisions and inspects local text models. NER and E5 embeddings use the shared executor pool implementation.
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

NER’s process cache shares successfully loaded models by model ID and artifact revision.
An embedding expression retains its model and executor pool across chunks and parallel
expression copies; separate bound expressions currently own separate pools.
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
`text_embed(text VARCHAR, kind VARCHAR := 'passage', model VARCHAR := NULL)`.
The model argument defaults to `anofox_tab_text_embed_model`, initially
`multilingual-e5-small`. The optional `multilingual-e5-base` returns 768 dimensions;
small returns 384. The result is a fixed `FLOAT[384]` or `FLOAT[768]` array selected at
bind time. Both model and kind must be constant. A prepared statement retains its
bound selection; changing the setting affects subsequently bound statements.

Kinds are exactly `query` and `passage`. The corresponding E5 prefix is always added,
even if the input already starts with a prefix. Both models use the Unigram tokenizer,
right padding, a 512-token limit including prefix and special tokens, attention-mask
mean pooling, and host L2 normalization. NULL propagates without loading a model;
empty strings receive an embedding of the prefix. All registered inference weights
are fp32; q8 is a validation candidate and is not registered for release.

```sql
SELECT typeof(text_embed(NULL)); -- FLOAT[384], no model download
SET anofox_tab_text_embed_model = 'multilingual-e5-base';
SELECT typeof(text_embed(NULL, kind := 'query')); -- FLOAT[768]
RESET anofox_tab_text_embed_model;
```

The pinned artifacts have not been published. Provision them through an explicit
verified `file://` or HTTPS mirror using `text_download_model`; an empty mirror setting
reports that no published mirror exists. Cached verified models work offline.
The shared result-cache setting currently applies to NER; embeddings reuse loaded
resources within the bound expression but do not cache output vectors.

Token lengths are rounded up to buckets **16, 32, 64, 128, 256, 512**. Each submitted
batch contains at most `min(32, floor(1024 / bucket_width))` rows. Outputs are restored
to the original order, including NULLs. Different orders, chunk boundaries, thread
budgets and singleton execution must have cosine similarity at least **0.99999**;
this is numerical equivalence, not a byte-equality guarantee.

The pool has at most four executors. Each uses one thread for budgets below eight,
otherwise two; requesting 16 threads currently uses at most eight inference threads.
It divides the 32-row/1024-token budget among executors, with a minimum of one row
per executor. Thus concurrent executor inputs are bounded by 2048 padded tokens
(the four-executor, 512-token case). The caller's hidden-output buffer is at most
1024 × dimension floats: 1.5 MiB for small, 3 MiB for base. Weights are shared within
a pool; each executor retains one growable activation arena and at most eight cached
graph shapes. These are shape bounds, not a fixed total RSS cap: weights, tokenizer,
intermediate activations and input/output storage also contribute. Separate expressions
multiply pool memory. Token/layout storage is proportional to the input chunk size.

Small remains the planned top-50 candidate generator for catalogue mapping. This
change does not introduce `text_map_to_catalogue`.
