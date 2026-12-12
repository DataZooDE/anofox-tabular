# Local text models

The shared runtime provisions and inspects local text models. NER is its first task.
Model downloads use a pinned mirror revision and verify every file's size and SHA-256
before an atomic rename. Inference uses the ggml CPU backend; input text stays local.

## `text_model_status`

Canonical name: `anofox_tab_text_model_status`. Table function, no arguments.
Returns every registered model, including the three existing NER models.

| Column | Type | Meaning |
|---|---|---|
| `model` | `VARCHAR` | Registered model name |
| `task` | `VARCHAR` | Task, currently `ner` |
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

Embedding, matching and extraction functions are supplied by their respective task modules;
this runtime page does not introduce those functions.

## Runtime adapter contract

The process cache shares successfully loaded models by model ID and artifact revision.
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
