---
name: anofox-tabular-text
description: >
  Local text-model provisioning for the anofox_tabular DuckDB extension:
  text_embed, text_model_status, text_download_model and shared anofox_tab_text settings.
  Use when a user wants to inspect, download or provision local text models,
  configure an offline model mirror, or migrate deprecated NER settings.
version: 2026.12.10
user-invocable: false
---

# Anofox Tabular — Local Text Model Runtime

**Extension:** `anofox_tabular` v2026.12.10 | **DuckDB:** v2.0.1 / v1.5.6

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
- The mirror setting defaults to empty, selecting the pinned model-family URL. An explicit `anofox_tab_text_model_base_url` accepts
  `https://` or `file://`; overrides still require the registered SHA-256 and sizes.
- `anofox_tab_text_auto_download` defaults true; `anofox_tab_text_cache_size` defaults
  10000 (zero disables the per-connection, per-task LRU). NER selection defaults to `bert-multi` through
  `anofox_tab_text_ner_model`. Embedding defaults to `granite-embedding-278m-multilingual`, selected with
  `anofox_tab_text_embed_model`. Match/extract selections remain NULL.
  For these provisional NULL defaults, DuckDB's `RESET GLOBAL` leaves the option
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
Both DuckDB lines support named arguments. NULL kind/truncate is an error.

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

E5-small DE→EN quality is limited: heldout2 R@1 **0.087912 < 0.12**, R@10 **0.263736 < 0.28**.
HF fails both frozen floors too; do not describe the model as passing them. Q8 remains
unapproved; only fp32 is registered for both models. No Granite floors are set; see `bench/text/granite-validation-results.md`.
GTE was removed after its heldout3 failure; its historical gate record is unchanged. No public mirror is configured. Set
`anofox_tab_text_model_base_url` to a verified file/HTTPS mirror and call
`text_download_model('granite-embedding-278m-multilingual')` (or `multilingual-e5-small`).

For fixed batch composition, outputs are exactly independent of row order and thread
count. Across compositions/chunk boundaries/singletons, cosine is ≥0.99999. Vectors
may differ in the last bits between runs: **do not use exact-vector joins or DISTINCT
on vectors**. Later dedupe/catalogue functions break ties by id.

Resources are loaded and verified once per process per (model, revision, format),
with interruptible waiting. The first loader fixes the pool budget. There is no
embedding-output LRU. Literal calls are constant-foldable: planning and EXPLAIN can
load/provision models. NULL metadata examples avoid loading.
