# Network and Privacy

> What anofox-tabular sends or fetches over the network, and how to turn each part off.

**Use this page to:**
- Run the extension without network access
- Know which functions download data, and how much
- Opt out of telemetry and the feedback banner

Validation, money, VAT, anomaly detection, diffing, statistical profiling and pattern-based PII
detection run locally inside DuckDB and send no table values. Semantic profiling is local by
default; `profile_semantic_types` can use hosted decide models only with explicit
`allow_remote := true`. Quality checks also run locally, except `semantic_check` when
configured with a hosted decide model.

## What uses the network

| Feature | What it fetches or sends | When | Opt out |
|---------|--------------------------|------|---------|
| PII name, organization and location detection (NER) | The NER model chosen with `anofox_ner_model` (178 MB for the default `bert-multi`, 135 MB for `distilbert-multi`, 66 MB for `distilbert-en`), from Hugging Face, into `~/.duckdb/extensions/anofox/ner/<model>/` | First NER-based detection, e.g. the first `pii_detect` call on text, when the model is not on disk | `SET anofox_ner_auto_download = false`: NER detection is skipped (status `NOT_DOWNLOADED`), the pattern recognizers keep working |
| Postal address data | libpostal data, about 500 MB, from `public-read-libpostal-data.s3.amazonaws.com`, into `anofox_tab_postal_data_path` (default `~/.duckdb/extensions/libpostal`) | `postal_load_data()`, or the first `postal_parse_address` / `postal_expand_address` call when the data is missing | `SET anofox_tab_postal_auto_download = false`: a postal call raises an error instead of downloading; only `postal_load_data()` downloads |
| Email modes `dns` and `smtp` | DNS MX query for the domain; for `smtp` also a TCP connection to the mail host (port 25 by default) | `email_validate` / `email_is_valid` with mode `dns` or `smtp` | Use mode `regex`, the default |
| Semantic profiling (`profile_semantic_types`) | Sampled distinct values, the fixed question and labels, only with a hosted decide model and `allow_remote := true` | Unresolved VARCHAR samples; never during binding | Keep `allow_remote := false` (default); `use_decide := false` runs only local validators |
| Semantic checks (`semantic_check`, including `run_checks`) | Hosted anofox-decide models receive non-NULL column values cast to VARCHAR and the question | Each evaluated non-NULL input (decide may deduplicate requests) | Choose `stub` or a downloaded local model such as `laya-multilingual`; NULL/default `model` follows decide configuration |
| Telemetry | Anonymous usage events to PostHog EU | On by default: one event when the extension loads, then counts of function calls | `SET anofox_telemetry_enabled = false`, or the environment variable `DATAZOO_DISABLE_TELEMETRY=1` (also stops the load event) |
| Feedback banner | Nothing; it prints a local message | In an interactive terminal, at most once a day | `SET datazoo_banner = false`, or `DATAZOO_NO_BANNER=1` |

`allow_remote` applies only to `profile_semantic_types`. `semantic_check` and
`run_checks` follow the configured decide model without that opt-in. Semantic profiling
checks the provider at bind time and again before inference, but these checks are not
atomic with decide's mutable registry lookup. Avoid concurrent model re-registration
while queries execute; full enforcement needs an atomic local-only or pinned-model API.

## Offline use

To run without any network access, set these before you use the PII or email functions:

```sql
SET anofox_ner_auto_download = false;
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
(the `anofox_tab_postal_auto_download` line needs a build with the postal module, not Windows). Start DuckDB with
`DATAZOO_DISABLE_TELEMETRY=1` to also suppress the telemetry event that is sent when the
extension loads.

With NER off, the pattern-based PII types (email, phone, IBAN, credit card, SSN and others)
work as before:

```sql
SET anofox_ner_auto_download = false;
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

NER runs on the bundled ggml CPU backend, including Linux x64, macOS arm64 and Windows x64.
The model source is configurable with `anofox_ner_model_base_url`, including `file://` mirrors.
Three verified files are cached under `~/.duckdb/extensions/anofox/ner/<model>/2/`:
`model.q8_0.safetensors`, `vocab.txt` and `config.json`. SHA-256 mismatches fail loading and
remove the corrupt file. Old ONNX cache directories are ignored and left untouched.
The default Hugging Face repository is pending publication; use the local exported artifacts
until upload. `anofox_ner_auto_download = false` prevents downloads, including from local mirrors.

## Telemetry

Telemetry is on by default. It sends:

- an `extension_loaded` event when the extension loads;
- one `function_executed` event per function and session, with the function name, the number
  of calls and the median duration.

Every event carries the extension and DuckDB version, the platform, flags for CI and
containers, and a pseudonymous machine id (a SHA-256 hash). It never contains your data: no
input values, table or column names, SQL text or error messages.

Turn it off with either of:

```sql no-run
SET anofox_telemetry_enabled = false;
```

```bash
export DATAZOO_DISABLE_TELEMETRY=1
```

A `SET` runs after the extension has loaded, so it stops every later event but not the load
event. The environment variable stops both. The full description is in
[TELEMETRY.md](../../TELEMETRY.md).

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
