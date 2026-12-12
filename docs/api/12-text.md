# Local text models

The shared runtime provisions and inspects local text models. NER and paired-text matching use this runtime.
Model downloads use a pinned mirror revision and verify every file's size and SHA-256
before an atomic rename. Inference uses the ggml CPU backend; input text stays local.

## `text_model_status`

Canonical name: `anofox_tab_text_model_status`. Table function, no arguments.
Returns every registered model, including the three existing NER models.

| Column | Type | Meaning |
|---|---|---|
| `model` | `VARCHAR` | Registered model name |
| `task` | `VARCHAR` | Task: `ner` or `match` |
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

Embedding and extraction functions are supplied by their respective task modules.

## Runtime adapter contract

The NER process cache shares successfully loaded models by model ID and artifact revision.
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

## `text_match_score`

Canonical name: `anofox_tab_text_match_score`.
`text_match_score(a VARCHAR, b VARCHAR [, model VARCHAR]) → DOUBLE`.
The only match model and default is `bge-reranker-large`, pinned to
`BAAI/bge-reranker-large@55611d7bca2a7133960a6d3b71e083071bbfc312` (MIT).
The explicit constant model argument overrides `anofox_tab_text_match_model` at bind time.
Unknown, NULL, nonconstant and wrong-task model arguments raise `BinderException`.
Model loading and inference happen at execution, including for constant text;
`EXPLAIN` does not load or download the model.

The result is the sigmoid of the model's single fp32 logit: a relevance score in
[0, 1], **not a calibrated probability** of entity identity. Scores are ordered:
put the record first and its candidate second. Symmetry is not assumed. Either
NULL input returns NULL without inference; empty strings are encoded normally.
Long inputs retain the first 254 content tokens per side; unused budget on one
side is not transferred to the other. The XLM-R pair template is
`<s> A </s></s> B </s>`, within the 512-token window. Truncation is traced at debug
level. Inputs exceeding 64 KiB of combined UTF-8 bytes are rejected before token
truncation; invalid UTF-8 is also rejected.
The pure C++ layer also supports rejecting truncation; the SQL signature currently
always truncates. It does not expose a `truncate` argument yet.

```sql
SET anofox_tab_text_match_model = 'bge-reranker-large';
SELECT text_match_score(NULL, 'candidate') IS NULL AS null_propagates;
```

BGE artifacts are staged locally in this phase; there is no published default
mirror. Provision the verified export under the registered cache directory or
set `anofox_tab_text_model_base_url` to a mirror containing
`bge-reranker-large/<artifact>`, then call `text_download_model`.
Missing artifacts with automatic downloads disabled raise `InvalidInputException`.
Quantized weights are not selected: q8 failed the same fp32 parity requirement.
Matching loads verified fp32 weights per bound expression; copied bind data share
that model. Matching currently has no result LRU. Model load and hash verification
are first-use costs, separate from steady-state inference.

BGE-large is a separate, optional ~2.24 GB fp32 model download for vendor and
company names and same-language text. Catalogue mapping does not use it.
Do not use it to pick the best match across languages: in our evaluation the right
entry came first for only 52% of English queries against German entries and 55% of
German queries against English entries.

For identity checks, score both orders and take their maximum. This makes the
combined score symmetric; it does not turn it into a calibrated probability.

```sql no-run
-- Requires the optional BGE model.
SELECT greatest(text_match_score('Müller GmbH', 'Mueller GmbH'),
                text_match_score('Mueller GmbH', 'Müller GmbH')) AS identity_score;
```

See [the match report](../dev/text-match.md) for validation and limitations.
