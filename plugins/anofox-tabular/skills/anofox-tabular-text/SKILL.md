---
name: anofox-tabular-text
description: >
  Local text-model provisioning for the anofox_tabular DuckDB extension:
  text_model_status, text_download_model, text_match_score and shared settings.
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
  `anofox_tab_text_ner_model`. Embed/extract selections are initially NULL pending model selection.
  Match selection defaults to `bge-reranker-large` (the only registered match model).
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


`text_match_score(a VARCHAR, b VARCHAR [, model VARCHAR]) → DOUBLE` returns
sigmoid(fp32 BGE-large logit), a relevance score rather than a calibrated probability.
The constant model argument overrides `anofox_tab_text_match_model`; invalid,
NULL, nonconstant or wrong-task model arguments fail at bind time. Either NULL text
returns NULL; empty text is valid. Order matters: record first, candidate second.
Long inputs retain the first 254 tokens per side, without transferring unused
budget, within the 512-token XLM-R pair window. Inputs over 64 KiB combined UTF-8
bytes and invalid UTF-8 raise errors before token truncation.
There is no SQL `truncate` option yet. Matching has no result LRU in this phase.
BGE artifacts have no published default mirror yet: provision the pinned export
locally or configure a verified mirror. Only fp32 is accepted; q8 failed parity.

```sql
SET anofox_tab_text_match_model = 'bge-reranker-large';
SELECT text_match_score(NULL, 'candidate') IS NULL;
```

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
