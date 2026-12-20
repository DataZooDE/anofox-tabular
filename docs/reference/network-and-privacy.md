# Network and Privacy

> What anofox-tabular sends or fetches over the network, and how to turn each part off.

**Use this page to:**
- Run the extension without network access
- Know which functions download data, and how much
- Opt out of telemetry and the feedback banner

Core validation (email `regex`, phone, VAT), money, anomaly detection, diffing, statistical
profiling, and pattern-based PII detection process data locally inside DuckDB and send no table
values (email modes `dns` and `smtp` contact external DNS/MX servers). Semantic type inference
(`profile_semantic_types`, and `text_match_records`, `text_match_types`, and
`text_dedupe_clusters` when `use_decide := true`) stays local by default and can call hosted
`anofox-decide` models only with explicit `allow_remote := true`. Non-semantic quality checks
also run locally; `semantic_check` (including via `run_checks`, `run_checks_spec`, and
`TABULAR CHECK ... SEMANTIC(...)`) follows `anofox-decide`'s configured model without an
`allow_remote` guard.

## What uses the network

| Feature | What it fetches or sends | When | Opt out |
|---------|--------------------------|------|---------|
| PII name, organization and location detection (NER) | The NER model chosen with `anofox_tab_text_ner_model` (161 MiB for the default `bert-multi`, 118 MiB for `distilbert-multi`, 62 MiB for `distilbert-en`), from Hugging Face (`datazoo/anofox-ner-models`), into `~/.duckdb/extensions/anofox/ner/<model>/2/` | First NER-based detection, e.g. the first unscoped `pii_detect` / `pii_mask` call on text, when the model is not on disk | `SET anofox_tab_text_auto_download = false`: missing models are not downloaded (status `NOT_DOWNLOADED`), `NAME` falls back silently to the built-in given-name dictionary, `ORGANIZATION`/`LOCATION`/`MISC` are skipped, and pattern recognizers keep working; already-cached verified models still load and run. Set `anofox_ner_required = true` to fail closed instead of falling back when NER is unavailable |
| Local text embedding models | The embedding model chosen with `anofox_tab_text_embed_model` (1,068 MiB for the default `granite-embedding-278m-multilingual`, 465 MiB for `multilingual-e5-small`), from Hugging Face (`datazoo/anofox-text-models` pinned at `d542e9144765b043531a603882f4ed58d31379ba`, overridable via `anofox_tab_text_model_base_url`), into `~/.duckdb/extensions/anofox/text/<model>/<format>/` | `text_download_model(model)`, or the first `text_embed` / `text_map_to_catalogue` / fuzzy `text_match_*` / `text_dedupe_clusters` call when the model is not on disk | `SET anofox_tab_text_auto_download = false`: missing models fail instead of downloading; already-cached verified models keep working |
| Local span extraction model (`text_extract`) | `gliner2-multi-v1` (368 MiB, `gliner2-q8-v1`), from Hugging Face (`datazoo/anofox-text-models` pinned at `d542e9144765b043531a603882f4ed58d31379ba`, overridable via `anofox_tab_text_model_base_url`), into `~/.duckdb/extensions/anofox/text/gliner2-multi-v1/gliner2-q8-v1/` | `text_download_model('gliner2-multi-v1')`, or the first non-NULL `text_extract` call when the model is not on disk | `SET anofox_tab_text_auto_download = false`: missing model fails instead of downloading; already-cached verified model keeps working |
| Postal address data | libpostal data, about 500 MiB, from `public-read-libpostal-data.s3.amazonaws.com`, into `anofox_tab_postal_data_path` (default `~/.duckdb/extensions/libpostal`). Verified via HTTPS TLS only (no SHA-256 check; does **not** check `enable_external_access`) | `postal_load_data()`, or the first `postal_parse_address` / `postal_expand_address` call when the data is missing | `SET anofox_tab_postal_auto_download = false`: a postal call raises an error instead of downloading; only `postal_load_data()` downloads |
| Email modes `dns` and `smtp` | `dns` sends recipient domains in DNS MX/A queries; `smtp` opens a **plaintext TCP connection (port 25 by default, no STARTTLS)** to the MX host and transmits `RCPT TO:<email>` (raw email PII). Does **not** check `enable_external_access` | `email_validate` / `email_is_valid` with mode `dns` or `smtp` | Use mode `regex`, the default |
| Semantic type inference (`profile_semantic_types`, `text_match_records`, `text_match_types`, `text_dedupe_clusters`) | Sampled column values, fixed prompt, and labels — only with a hosted `anofox-decide` model and explicit `allow_remote := true` (`text_match_*` and `text_dedupe_clusters` also default `use_decide := false`) | Unresolved VARCHAR samples during inference; never during binding | Keep `allow_remote := false` (default); `use_decide := false` skips `anofox-decide` completely |
| Semantic checks (`semantic_check`, `run_checks`, `run_checks_spec`, `TABULAR CHECK ... SEMANTIC(...)`) | Hosted `anofox-decide` models receive non-NULL column values cast to VARCHAR and the question (**no `allow_remote` guard**) | Each evaluated non-NULL input (`anofox-decide` may deduplicate requests) | Explicitly choose `stub` or a downloaded local model such as `laya-multilingual`; NULL/default `model` follows `anofox-decide` configuration |
| Python loader fallback (`anofox.connect()`) | Downloads the prebuilt extension binary from `https://get.erpl.io` into `~/.anofox/extensions/` | Only when `INSTALL anofox_tabular FROM community` fails | Pass `extension_path=` or set `ANOFOX_EXT_PATH`, or pre-install in DuckDB's extension directory |
| Telemetry | Pseudonymous usage events (SHA-256 machine ID) to PostHog EU (`https://eu.i.posthog.com`); does **not** check `enable_external_access` | On by default: one `extension_loaded` event at `LOAD`, then per-function call counts | `SET anofox_telemetry_enabled = false` (stops later events), or set `DATAZOO_DISABLE_TELEMETRY` to lowercase `1`, `true`, or `yes` before `LOAD` (also stops `extension_loaded`) |
| Feedback banner | Nothing; it prints a local message | In an interactive terminal, at most once a day | `SET datazoo_banner = false`, or `DATAZOO_NO_BANNER=1` |

`allow_remote := false` (the default) guards `profile_semantic_types`, `text_match_records`,
`text_match_types`, and `text_dedupe_clusters` against hosted `anofox-decide` models. By contrast,
`semantic_check` (including via `run_checks`, `run_checks_spec`, and
`TABULAR CHECK ... SEMANTIC(...)`) has **no** `allow_remote` guard and follows the configured
`anofox-decide` model directly. Provider checks for `allow_remote`-guarded functions run at bind
time and again before inference, but are not atomic with `anofox-decide`'s mutable registry
lookup. Avoid concurrent model re-registration while queries execute; full enforcement needs an
atomic local-only or pinned-model API.

## Offline use

To run without any network access, set these before you use the PII or email functions:

```sql
SET anofox_tab_text_auto_download = false;
SET anofox_tab_postal_auto_download = false;
SET anofox_telemetry_enabled = false;
SET anofox_tab_email_default_validation = 'regex';
```

For semantic profiling, `use_decide := false` uses local validators without decide. With
decide enabled, use a downloaded local model or `stub`; the provider catalog is inspected at
bind time without loading weights. See [semantic profiling](../api/10-profiling.md#profile_semantic_types).

For semantic checks, explicitly choose `stub` or a local model whose weights are already on
disk. `CALL decide_download('laya-multilingual')` downloads weights from Hugging Face once;
subsequent local inference sends no column values. Hosted model requests are independent of
tabular telemetry and are not disabled by its switch. See the
[semantic check reference](../api/07-data-quality.md#semantic_check).

Then do not pass `dns` or `smtp` to the email functions. With the postal switch off, a postal call
without the libpostal data in `anofox_tab_postal_data_path` raises an error instead of downloading
(the `anofox_tab_postal_auto_download` line needs a build with the postal module, not Windows).
Start DuckDB with `DATAZOO_DISABLE_TELEMETRY=1` (exact lowercase `1`, `true`, or `yes`) before
`LOAD` to also suppress the telemetry event sent when the extension loads.

> **Scope of `enable_external_access = false` & air-gapped provisioning:** Only the text/NER
> runtime (`src/anofox_text_runtime.cpp`) checks DuckDB's `enable_external_access` setting —
> libpostal downloads, email `dns`/`smtp`, and PostHog telemetry do **not** check it, so disable
> them explicitly as shown above. For air-gapped NER/text model deployments, use a two-phase
> workflow: (1) provision verified weights with `enable_external_access = true` (from a local
> `file://` mirror via `anofox_tab_text_model_base_url`, or pre-populate
> `~/.duckdb/extensions/anofox/{ner,text}/...`), then (2) run locked-down jobs with
> `SET anofox_tab_text_auto_download = false;` and `SET enable_external_access = false;`
> (already-cached verified weights load and run). For compliance PII masking where silent `NAME`
> dictionary fallback or skipping `ORGANIZATION`/`LOCATION`/`MISC` is unacceptable, also set
> `SET anofox_ner_required = true;` to fail closed when NER weights are absent.

With NER off, the pattern-based PII types (email, phone, IBAN, credit card, SSN and others)
work as before:

```sql
SET anofox_tab_text_auto_download = false;
SELECT pii_mask('Mail jane@example.com, IBAN DE89370400440532013000') AS masked;
```

```text
┌───────────────────────────┐
│          masked           │
│          varchar          │
├───────────────────────────┤
│ Mail [EMAIL], IBAN [IBAN] │
└───────────────────────────┘
```

## NER model

The model is only used for the NER-based PII types: `NAME`, `ORGANIZATION`, `LOCATION` and
`MISC`. It is downloaded once and then loaded from disk. Check its state with
[`anofox_ner_status()`](../api/06-pii.md#anofox_ner_status).

File mirrors must have an empty host or `localhost`; remote hosts and UNC paths
(including encoded leading separators) are rejected at SET and transfer time.
Query interruption also cancels waits for another connection to load or download
the same model. Downloads fail closed if curl cannot enforce the security limits.

NER runs on the bundled ggml CPU backend, including Linux x64, macOS arm64 and Windows x64.
The source is selected from the caller's `anofox_tab_text_model_base_url`; an empty
value uses the registry's pinned model-family revision. NER resolves to
`https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/`.
Only `https://` and `file://` are accepted. Transfers permit at most five redirects,
all to HTTPS, and at most 1.2 times the registered file size. Cancellation interrupts
a stalled transfer and cleans temporary files.

Both automatic and explicit downloads require `enable_external_access=true`, including
local mirrors. Already-cached verified models can load with external access disabled.
`anofox_tab_text_auto_download=false` stops automatic provisioning;
`text_download_model(model)` remains the explicit route when external access permits it.

Three files remain cached under `~/.duckdb/extensions/anofox/ner/<model>/2/`:
`model.q8_0.safetensors`, `vocab.txt` and `config.json`. Loading and downloading verify
size and SHA-256. Explicit provisioning repairs corrupt files in one call, syncing
the replacement before atomic rename. `text_model_status()` only checks existence
and exact sizes; it does not prove content integrity. Old ONNX cache directories are
ignored and left untouched. Model selection and mirror settings are caller-scoped;
immutable loaded resources are shared by model ID and revision.

### Text embedding and extraction models

Non-NER text models (`granite-embedding-278m-multilingual`, `multilingual-e5-small`, and
`gliner2-multi-v1`) cache under `~/.duckdb/extensions/anofox/text/<model>/<format>/`
(`granite-f32-v1` and `e5-f32-v1` with nine verified files each; `gliner2-q8-v1` with eight
verified files including weights, graph, tokenizer, config, license, notice and model card).
When `anofox_tab_text_model_base_url` is empty, downloads resolve to the pinned Hugging Face mirror
`https://huggingface.co/datazoo/anofox-text-models/resolve/d542e9144765b043531a603882f4ed58d31379ba/`.
A single `anofox_tab_text_model_base_url` override spans all text model families (`ner`, `embed`,
`extract`) using a flat `<base>/<model>/<file>` layout.
The same `enable_external_access`, redirect, size-cap and SHA-256 rules apply.

## Telemetry

Telemetry is on by default and sends pseudonymous usage events to PostHog EU
(`https://eu.i.posthog.com`):

- an `extension_loaded` event when the extension loads;
- one `function_executed` event per function and session, with the function name, the number
  of calls and the median duration.

Every event carries the extension and DuckDB version, the platform, flags for CI and
containers, and a stable pseudonymous machine id (SHA-256 of `/etc/machine-id` or MAC address).
It never contains your data: no input values, table or column names, SQL text or error messages.

Turn it off with either of:

```sql no-run
SET anofox_telemetry_enabled = false;
```

```bash
export DATAZOO_DISABLE_TELEMETRY=1
```

A `SET` runs after the extension has loaded, so it stops every later event but not the load
event. The environment variable stops both; only exact lowercase `1`, `true`, or `yes` are
accepted (values such as `TRUE` or `on` silently leave telemetry enabled). Telemetry does not
check `enable_external_access`. The full description is in [TELEMETRY.md](../../TELEMETRY.md).

## Feedback banner

When you load the extension in an interactive terminal, a short banner asks for feedback, at
most once a day. It is printed locally and sends nothing. It does not print when the output is
piped, in notebooks or in CI. Hide it with `SET datazoo_banner = false;` or
`DATAZOO_NO_BANNER=1`.

## See also

- [Configuration](configuration.md)
- [PII detection](../api/06-pii.md)
- [Postal addresses](../api/02-postal.md)
- [Email validation](../api/01-email.md)
