# Configuration

> Every setting of anofox-tabular, with its type, default and effect.

**Use this page to:**
- Find the setting that controls a module
- Change a setting with `SET`
- Read the current values

Set a value with `SET name = value;` and read it with `current_setting('name')` or
`duckdb_settings()`. All settings have global scope.

A statement reads the PII settings (`anofox_pii_*`, `anofox_ner_required`) and the email settings
(`anofox_tab_email_*`) once and uses those values for all of its rows: a `SET` from another
connection while the statement runs applies from the next statement on, never to part of a
result.

The names use four prefixes: `anofox_tab_` for the email, phone, postal, local text model and
tracing settings, `anofox_pii_` and `anofox_ner_` for PII/NER detection (four `anofox_ner_*` names
are deprecated aliases of `anofox_tab_text_*`), `anofox_telemetry_` for telemetry, and
`datazoo_banner` for the feedback banner that DataZoo extensions share.

```sql
SELECT name, input_type
FROM duckdb_settings()
WHERE name LIKE 'anofox_tab_%'
ORDER BY name;
```

```text
┌──────────────────────────────────────────┬────────────┐
│                   name                   │ input_type │
│                 varchar                  │  varchar   │
├──────────────────────────────────────────┼────────────┤
│ anofox_tab_email_allow_private_ips       │ BOOLEAN    │
│ anofox_tab_email_default_validation      │ VARCHAR    │
│ anofox_tab_email_dns_timeout_ms          │ BIGINT     │
│ anofox_tab_email_dns_tries               │ INTEGER    │
│ anofox_tab_email_regex_pattern           │ VARCHAR    │
│ anofox_tab_email_smtp_connect_timeout_ms │ BIGINT     │
│ anofox_tab_email_smtp_helo_domain        │ VARCHAR    │
│ anofox_tab_email_smtp_mail_from          │ VARCHAR    │
│ anofox_tab_email_smtp_port               │ INTEGER    │
│ anofox_tab_email_smtp_read_timeout_ms    │ BIGINT     │
│ anofox_tab_phonenumber_default_region    │ VARCHAR    │
│ anofox_tab_postal_auto_download          │ BOOLEAN    │
│ anofox_tab_postal_data_path              │ VARCHAR    │
│ anofox_tab_text_auto_download            │ BOOLEAN    │
│ anofox_tab_text_cache_size               │ BIGINT     │
│ anofox_tab_text_catalogue_memory         │ VARCHAR    │
│ anofox_tab_text_embed_model              │ VARCHAR    │
│ anofox_tab_text_extract_model            │ VARCHAR    │
│ anofox_tab_text_match_model              │ VARCHAR    │
│ anofox_tab_text_max_workers              │ INTEGER    │
│ anofox_tab_text_model_base_url           │ VARCHAR    │
│ anofox_tab_text_ner_model                │ VARCHAR    │
│ anofox_tab_trace_enabled                 │ BOOLEAN    │
│ anofox_tab_trace_level                   │ VARCHAR    │
└──────────────────────────────────────────┴────────────┘
  24 rows                                     2 columns
```

`semantic_check` adds no global settings. Its named options are `min_rate` (1.0),
`threshold` (0.5), `model` (NULL, decide's session default), and `allow_remote` (`false`,
blocking hosted `anofox-decide` models unless opted in); NULL rate options select their
defaults. Model setup and inference settings belong to the separately loaded anofox-decide
extension. See [semantic checks](../api/07-data-quality.md#semantic_check) and
[network and privacy](network-and-privacy.md).

## All settings

| Setting | Type | Default | Module |
|---------|------|---------|--------|
| `anofox_tab_email_default_validation` | `VARCHAR` | `regex` | [Email](#email) |
| `anofox_tab_email_regex_pattern` | `VARCHAR` | see [Email](#email) | [Email](#email) |
| `anofox_tab_email_dns_timeout_ms` | `BIGINT` | `1000` | [Email](#email) |
| `anofox_tab_email_dns_tries` | `INTEGER` | `1` | [Email](#email) |
| `anofox_tab_email_smtp_port` | `INTEGER` | `25` | [Email](#email) |
| `anofox_tab_email_smtp_connect_timeout_ms` | `BIGINT` | `5000` | [Email](#email) |
| `anofox_tab_email_smtp_read_timeout_ms` | `BIGINT` | `5000` | [Email](#email) |
| `anofox_tab_email_smtp_helo_domain` | `VARCHAR` | `duckdb.local` | [Email](#email) |
| `anofox_tab_email_smtp_mail_from` | `VARCHAR` | `validator@duckdb.local` | [Email](#email) |
| `anofox_tab_email_allow_private_ips` | `BOOLEAN` | `false` | [Email](#email) |
| `anofox_tab_phonenumber_default_region` | `VARCHAR` | `US` | [Phone](#phone) |
| `anofox_tab_postal_data_path` | `VARCHAR` | `~/.duckdb/extensions/libpostal` | [Postal](#postal) |
| `anofox_tab_postal_auto_download` | `BOOLEAN` | `true` | [Postal](#postal) |
| `anofox_tab_trace_enabled` | `BOOLEAN` | `true` | [Tracing](#tracing) |
| `anofox_tab_trace_level` | `VARCHAR` | `warn` | [Tracing](#tracing) |
| `anofox_pii_enabled_types` | `VARCHAR` | empty (all types except `POSTAL_CODE`) | [PII](#pii) |
| `anofox_pii_min_confidence` | `DOUBLE` | `0.5` | [PII](#pii) |
| `anofox_pii_default_mask_strategy` | `VARCHAR` | `redact` | [PII](#pii) |
| `anofox_pii_hash_key` | `VARCHAR` | empty (unkeyed SHA-256; redacted as `<redacted>` when set) | [PII](#pii) |
| `anofox_pii_deep_validation` | `BOOLEAN` | `false` | [PII](#pii) |
| `anofox_pii_require_checksum` | `BOOLEAN` | `true` | [PII](#pii) |
| `anofox_tab_text_catalogue_memory` | `VARCHAR` | `25%` of DuckDB `memory_limit` | [Text models](#text-models) |
| `anofox_tab_text_max_workers` | `INTEGER` | `8` (valid `1..64`) | [Text models](#text-models) |
| `anofox_tab_text_embed_model` | `VARCHAR` | `granite-embedding-278m-multilingual` | [Text models](#text-models) |
| `anofox_tab_text_match_model` | `VARCHAR` | `NULL` (model selection pending) | [Text models](#text-models) |
| `anofox_tab_text_extract_model` | `VARCHAR` | `gliner2-multi-v1` | [Text models](#text-models) |
| `anofox_tab_text_ner_model` | `VARCHAR` | `bert-multi` | [Text models](#text-models) |
| `anofox_tab_text_model_base_url` | `VARCHAR` | empty (pinned mirror per family) | [Text models](#text-models) |
| `anofox_tab_text_auto_download` | `BOOLEAN` | `true` | [Text models](#text-models) |
| `anofox_tab_text_cache_size` | `BIGINT` | `10000` | [Text models](#text-models) |
| `anofox_ner_model_base_url` | `VARCHAR` | empty (deprecated alias) | [Text models](#text-models) |
| `anofox_ner_auto_download` | `BOOLEAN` | `true` (deprecated alias) | [Text models](#text-models) |
| `anofox_ner_model` | `VARCHAR` | `bert-multi` (deprecated alias) | [Text models](#text-models) |
| `anofox_ner_device` | `VARCHAR` | `AUTO` | [NER](#ner) |
| `anofox_ner_cache_size` | `BIGINT` | `10000` (deprecated alias) | [Text models](#text-models) |
| `anofox_ner_required` | `BOOLEAN` | `false` | [NER](#ner) |
| `anofox_telemetry_enabled` | `BOOLEAN` | `true` (`false` when `DATAZOO_DISABLE_TELEMETRY` is `1`, `true`, `yes`, or `on`, case-insensitive, or when `enable_external_access = false`) | [Telemetry](#telemetry) |
| `anofox_telemetry_key` | `VARCHAR` | the project's PostHog key | [Telemetry](#telemetry) |
| `datazoo_banner` | `BOOLEAN` | `true` | [Banner](#banner) |

The postal settings exist only in builds with the postal module (not on Windows). The defaults above are
the values `duckdb_settings()` reports in a new session.

## Email

Used by [`email_is_valid` and `email_validate`](../api/01-email.md).

| Setting | Effect |
|---------|--------|
| `anofox_tab_email_default_validation` | Mode used when the `mode` argument is omitted or `NULL`: `regex`, `dns` or `smtp` (`full` is stored as `smtp`); case-insensitive, an unknown mode raises an error |
| `anofox_tab_email_regex_pattern` | Regular expression of the `regex` stage, in [RE2 syntax](https://github.com/google/re2/wiki/Syntax) (linear-time matching; no backreferences, lookahead or lookbehind). It must match the whole address. An invalid or unsupported pattern is an error at `SET`, and the previous pattern stays. Default: ``^[A-Za-z0-9!#$%&'*+/=?^_`{\|}~-]+(?:\.[A-Za-z0-9!#$%&'*+/=?^_`{\|}~-]+)*@(?:[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?\.)*[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?$``, plus the rule that the last domain label is not all digits; see [Syntax rules](../api/01-email.md#syntax-rules-of-the-regex-stage) and [Custom patterns](../api/01-email.md#custom-patterns). The 254/64-character length limits apply to any pattern. `RESET` restores the default |
| `anofox_tab_email_dns_timeout_ms` | Timeout of one DNS query, in milliseconds (1 to 5000) |
| `anofox_tab_email_dns_tries` | Number of DNS attempts before the stage fails (1 to 10) |
| `anofox_tab_email_smtp_port` | Port of the MX host for the `smtp` stage (1 to 65535) |
| `anofox_tab_email_smtp_connect_timeout_ms` | TCP connect timeout of the `smtp` stage, in milliseconds (1 to 5000) |
| `anofox_tab_email_smtp_read_timeout_ms` | Read and write timeout of the `smtp` stage, in milliseconds (1 to 5000) |
| `anofox_tab_email_smtp_helo_domain` | Domain sent with `EHLO` (must contain no control characters or whitespace) |
| `anofox_tab_email_smtp_mail_from` | Address sent with `MAIL FROM` (must contain no control characters, whitespace, `<`, or `>`) |
| `anofox_tab_email_allow_private_ips` | `false` (default): block loopback, RFC 1918 private, CGNAT, link-local/metadata, ULA, and other non-public IPv4/IPv6 addresses as mail hosts in `dns` and `smtp` modes (SSRF protection). Set to `true` only to test against internal mail servers. `NULL` is rejected |

`email_config()` lists the current email values:

```sql
SET anofox_tab_email_dns_timeout_ms = 2000;
SELECT key, value FROM email_config() WHERE key LIKE 'dns%';
```

```text
┌───────────────────────┬─────────┐
│          key          │  value  │
│        varchar        │ varchar │
├───────────────────────┼─────────┤
│ dns_timeout_ms        │ 2000    │
│ dns_tries             │ 1       │
│ dns_cache_ttl_s       │ 300     │
│ dns_cache_max_entries │ 10000   │
└───────────────────────┴─────────┘
```

## Phone

| Setting | Effect |
|---------|--------|
| `anofox_tab_phonenumber_default_region` | Region used by the [phone functions](../api/03-phone.md) when the `region` argument is `NULL`. Must be a region code of the phone metadata (all 245 libphonenumber regions), else `SET` raises an error (a per-call `region` argument with an unknown code instead leaves only that row unjudged: the validity functions return `NULL`, reason `unsupported_region`); case-insensitive, surrounding spaces are ignored and `UK` is stored as `GB`. Read when a query is bound. A number without `+` that is invalid in this region when no `region` argument is given has the `phonenumber_parse` reason `region_missing`. The PII `hash` strategy also uses it: a detected national phone number is hashed in its E.164 form for this region (see [Hashing](../api/06-pii.md#hashing)). |

## Postal

| Setting | Effect |
|---------|--------|
| `anofox_tab_postal_data_path` | Directory of the libpostal data. The default is in the home directory (`~` is expanded with DuckDB's `home_directory` setting, else `HOME`, or `USERPROFILE` on Windows). At the default, a complete copy in `.duckdb/extensions/libpostal` under the working directory, the default of v2026.10.25 and older, is still used when the home directory has none. `RESET` returns to the default. See [Postal addresses](../api/02-postal.md#where-the-data-goes). |
| `anofox_tab_postal_auto_download` | `true` (default): the first `postal_parse_address` or `postal_expand_address` call downloads the libpostal data (about 500 MB) when it is not in `anofox_tab_postal_data_path`. `false` never downloads on first use: such a call raises an `IO Error` that names the directory and how to get the data. An explicit `postal_load_data()` still downloads, as the call itself is the consent. `NULL` is rejected. See [Postal addresses](../api/02-postal.md#turning-the-automatic-download-off). |

## Tracing

The extension writes trace messages directly to stderr, without a logging library. A mutex guards
each write of one complete line, so lines of parallel threads do not mix. Lines start with
`[anofox] [<level>]`.

| Setting | Effect |
|---------|--------|
| `anofox_tab_trace_enabled` | `false` turns all tracing output off |
| `anofox_tab_trace_level` | Lowest level that is printed: `trace`, `debug`, `info`, `warn`, `error`, `critical` or `off` |

Tracing defaults to `warn`: only warnings and errors are printed. Set the environment variable
`ANOFOX_TRACE_LEVEL` before starting DuckDB (same values as `anofox_tab_trace_level`,
case-insensitive, e.g. `ANOFOX_TRACE_LEVEL=info` or `ANOFOX_TRACE_LEVEL=off`) to control the
initial level before `LOAD` runs; an unknown value keeps the default. In a session, show more
detail with:

```sql
SET anofox_tab_trace_level = 'info';
SELECT current_setting('anofox_tab_trace_level') AS level;
```

```text
┌─────────┐
│  level  │
│ varchar │
├─────────┤
│ info    │
└─────────┘
```

## PII

Used by the [PII functions](../api/06-pii.md).

| Setting | Effect |
|---------|--------|
| `anofox_pii_enabled_types` | Comma-separated list of PII types to detect, e.g. `'EMAIL,US_SSN'`. Empty means all types except `POSTAL_CODE`, which is detected only when listed. `DEFAULT` stands for the default set, so `'DEFAULT,POSTAL_CODE'` adds postal codes. All PII functions honor it, including `pii_mask`, `pii_scan_table` and `pii_audit_table`; an explicit type argument (`pii_mask_column`) overrides it. |
| `anofox_pii_min_confidence` | Matches below this confidence (0.0 to 1.0) are dropped, whatever their type. Pattern matches have confidence 1.0, checksum failures (`anofox_pii_require_checksum = false`) 0.6, dictionary name matches 0.5, and NER matches the model score (at least 0.7). |
| `anofox_pii_default_mask_strategy` | Strategy of `pii_redact_column(value)` without a strategy argument and of the `masked_value` column of `pii_audit_table`: `redact`, `hash`, `partial` or `asterisk` (case-insensitive, stored by its lower-case name). `none` is rejected, because a default that turns masking off would expose raw PII; pass `'none'` as an explicit argument instead. `pii_mask(text)` always redacts. |
| `anofox_pii_hash_key` | Optional secret key for keyed HMAC-SHA-256 under the `hash` strategy. Default `""` keeps backward-compatible unkeyed SHA-256 pseudonyms. When non-empty, `pii_config()`, `current_setting('anofox_pii_hash_key')` and `duckdb_settings()` display `<redacted>` instead of the key, and trace logs never print it. `NULL` is rejected. |
| `anofox_pii_deep_validation` | `true` validates detected phone numbers with the phone module and drops a match only when the module can judge the number and finds its length impossible. A number with `+CC`, or with the international prefix of `anofox_tab_phonenumber_default_region` (`00` for `DE`, `011` for `US`), is judged for that country; a national number is judged for `anofox_tab_phonenumber_default_region` when it is written in that region's format. A national number in another country's format (`0171 1234567` or `0049 171 1234567` with the default region `US`) cannot be judged and is kept, so deep validation never unmasks a number because the default region differs. |
| `anofox_pii_require_checksum` | `true` (default) reports an IBAN or credit card number only when its checksum (MOD-97, Luhn) holds. `false` also reports values of the right shape whose checksum fails, at confidence `0.6`, so mistyped numbers are masked too; an IBAN must still have its country's length. `pii_is_valid_iban` and `pii_is_valid_credit_card` stay strict. A `anofox_pii_min_confidence` above 0.6 drops these matches again. |

`pii_config()` lists the current PII values as `current_setting()` shows them (the mask strategy by its lower-case name, an empty `anofox_pii_enabled_types` for the default set), with a description per setting.

```sql
SET anofox_pii_enabled_types = 'EMAIL';
SELECT pii_mask('Mail a@b.com or call (555) 123-4567') AS masked;
```

```text
┌─────────────────────────────────────┐
│               masked                │
│               varchar               │
├─────────────────────────────────────┤
│ Mail [EMAIL] or call (555) 123-4567 │
└─────────────────────────────────────┘
```

### An export preset

The PII defaults are set for discovery: `anofox_pii_require_checksum = true` is deliberate, so a
scan does not report every order or invoice number of the right length as an IBAN or card number.
A masking run before an export has the opposite priority: a mistyped account number must be
masked, and a false positive only masks a digit run. Set the run's settings explicitly instead
of relying on whatever the session holds, including `anofox_pii_min_confidence`, which must stay
at or below `0.6` or it drops the checksum-failing matches again:

```sql
SET anofox_pii_require_checksum = false;
SET anofox_pii_min_confidence = 0.5;
SET anofox_pii_enabled_types = 'EMAIL,PHONE,IBAN,CREDIT_CARD,NAME';
SET anofox_pii_default_mask_strategy = 'redact';
SELECT pii_mask('Refund to DE89 3704 0044 0532 0130 01, card 4111 1111 1111 1112') AS masked;
```

```text
┌──────────────────────────────────────┐
│                masked                │
│               varchar                │
├──────────────────────────────────────┤
│ Refund to [IBAN], card [CREDIT_CARD] │
└──────────────────────────────────────┘
```

Settings are process-wide and a later `SET` changes them for every connection, so record the
effective values next to the scan or export they belong to:

```sql
SELECT current_setting('anofox_pii_require_checksum') AS require_checksum,
       current_setting('anofox_pii_min_confidence') AS min_confidence,
       current_setting('anofox_pii_enabled_types') AS enabled_types,
       current_setting('anofox_pii_default_mask_strategy') AS mask_strategy,
       current_setting('anofox_tab_text_ner_model') AS ner_model;
```

```text
┌──────────────────┬────────────────┬───────────────────────────────────┬───────────────┬────────────┐
│ require_checksum │ min_confidence │           enabled_types           │ mask_strategy │ ner_model  │
│     boolean      │     double     │              varchar              │    varchar    │  varchar   │
├──────────────────┼────────────────┼───────────────────────────────────┼───────────────┼────────────┤
│ false            │            0.5 │ EMAIL,PHONE,IBAN,CREDIT_CARD,NAME │ redact        │ bert-multi │
└──────────────────┴────────────────┴───────────────────────────────────┴───────────────┴────────────┘
```

`pii_config()` returns the same values as rows. Reset the preset when the run is done:

```sql
RESET anofox_pii_require_checksum;
RESET anofox_pii_min_confidence;
RESET anofox_pii_enabled_types;
RESET anofox_pii_default_mask_strategy;
```

Masking with this preset still leaves the PII that detection misses in clear text; see the
residual-risk note in [`pii_audit_table`](../api/06-pii.md#pii_audit_table).

## Text models

`text_map_to_catalogue` binds `embed_model` from `anofox_tab_text_embed_model` when omitted
or NULL, and shares embedding provisioning settings. `numbers`
(default true) and `min_score` (NULL, no rejection) are per-call named options. Every eligible
key is ranked by final score; there is no candidate-count option.
Mapping does not use `anofox_tab_text_match_model` or a reranker.

`anofox_tab_text_catalogue_memory` controls the per-execution catalogue/scoring
allocation budget. Its default `25%` is resolved against DuckDB's current
`memory_limit` when execution initializes. Positive absolute sizes such as `2GB`
and percentages in `(0,100]` are accepted. Part of the budget is reserved for
building blocks, numeric indexes, text staging, the shared query cache and scoring
scratch. One reservation covers the whole execution regardless of threads or
concurrent DuckDB local states: callers take turns using it, with parallel work
inside each batch. Blocks and request batches are sized from that reservation.
Spilling can start before vector bytes alone reach the limit. A block or request
that cannot fit raises an error naming this setting. Text is capped at the
embedder's 64 KiB UTF-8 boundary before owning staging or deduplication.
`numbers := false` omits numeric token-node charges from that staging allowance.

```sql
SET anofox_tab_text_catalogue_memory = '2GB';
SET anofox_tab_text_catalogue_memory = '25%';
```

This is not a process RSS limit. Shared model weights/inference workspaces and
DuckDB-managed collection/sort buffers have separate lifetimes and accounting;
DuckDB's `memory_limit` and temporary-directory settings govern those buffers.
Model weights and inference allocations sit outside DuckDB's `memory_limit`.
Original input/output payloads and spilled catalogue vectors use DuckDB-managed storage.
Spilled requests are decoded once in bounded batches; each block is loaded once
per batch and shared read-only by workers. Results are emitted batch by batch.
A best/runner-up state costs 64 bytes per decoded request; resident scoring also
uses one 64-byte partial state per worker and decoded request. These states,
float vectors (3,072 bytes per Granite request) and numeric token sets are included
in the reservation. There is no heap result array proportional to all requests.
No block is skipped and no approximate index is used.


File mirrors must have an empty host or `localhost`; remote hosts and UNC paths
(including encoded leading separators) are rejected at SET and transfer time.
Query interruption also cancels waits for another connection to load or download
the same model. Downloads fail closed if curl cannot enforce the security limits.

Shared settings apply to local text tasks, including NER, in the caller's DuckDB
SESSION/GLOBAL scope. The base URL defaults to an empty string, meaning the registry
entry's pinned model-family URL. For NER the resolved default is
`https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/`.
For extraction (`gliner2-multi-v1`), the resolved default is
`https://huggingface.co/datazoo/anofox-text-models/resolve/d542e9144765b043531a603882f4ed58d31379ba/`.
Each family's registry entry pins its revision. An explicit `anofox_tab_text_model_base_url`
overrides the base for every task and accepts `https://` or a `file://` mirror directory.
Files retain their registered size and SHA-256 requirements under an override.

`anofox_tab_text_ner_model` defaults to `bert-multi`. Embedding defaults to `granite-embedding-278m-multilingual` (FLOAT[768], CLS, no prefixes; kind is validated but has no effect). `multilingual-e5-small` remains available (FLOAT[384], mean pooling, query/passage prefixes). Extraction defaults to `gliner2-multi-v1` (EN/DE zero-shot span extraction, `q8_0` weights, Duden D2 unit-period attachment). Match selection remains NULL. `anofox_tab_text_cache_size`
is the bounded LRU capacity (default `10000`, `0` disables caching) for NER results, `text_extract`, cross-chunk `text_embed` caching, and the dedupe query cache.
`anofox_tab_text_max_workers` (`INTEGER`, default `8`, valid range `1..64`) caps native worker concurrency across the shared text executor pool, catalogue scoring, and deduplication stages.
Model resources are shared by model ID and artifact revision, while two connections
can select different models, mirrors, download policies and cache capacities.

The provisional NULL `anofox_tab_text_match_model` selection follows DuckDB's unset-option semantics:
`RESET GLOBAL` leaves it unset, so `current_setting` then reports an unrecognized
parameter. An explicit `SET ... = NULL` restores a readable NULL.

`anofox_tab_text_auto_download` defaults to true. False prevents implicit downloads;
use [`text_download_model`](../api/12-text.md#text_download_model) for explicit provisioning.
Both paths require `enable_external_access=true`, including local mirrors. Transfers
allow HTTPS/file only, at most five HTTPS redirects, a 1.2× registry-size cap, and
query cancellation. Download verifies SHA-256 and repairs corrupt files in one call;
status inspection checks only existence and exact sizes.
NER preserves its optional dictionary fallback, and `anofox_ner_required=true` still
turns unavailable NER into an error. The error also names explicit provisioning.

| Deprecated setting | Replacement |
|---|---|
| `anofox_ner_model` | `anofox_tab_text_ner_model` |
| `anofox_ner_model_base_url` | `anofox_tab_text_model_base_url` |
| `anofox_ner_auto_download` | `anofox_tab_text_auto_download` |
| `anofox_ner_cache_size` | `anofox_tab_text_cache_size` |

Both names read the same value; setting either updates the other in the same scope.
Setting a deprecated name writes a trace warning and a DuckDB warning log entry
(visible in `duckdb_logs()` when warning logging is enabled). Aliases remain for at least
two releases after deprecation. NER predictions, default model, download policy, cache capacity and cache directories
are unchanged. The mirror setting now exposes the empty per-family sentinel. `anofox_ner_device` and `anofox_ner_required` are not deprecated.
With `warnings_as_errors=true`, a deprecated `SET` is rejected before changing
either SQL setting or NER's internal configuration; use the replacement name.

### Typed matching settings

`text_match_score` and `text_match_records` reuse the Granite embedding runtime,
model cache and provisioning settings. Strict kinds and NULL paths need no model.
The reserved `anofox_tab_text_match_model` setting does not select this scorer.
The named `region` option defaults to `anofox_tab_phonenumber_default_region`.
Address matching requires existing postal assets and abstains when unavailable;
it does not trigger a postal download. Record inference defaults to `sample_size := 200`,
`use_decide := false` and `allow_remote := false`. With `truncate := true` (default),
Monge–Elkan uses a 512-code-point normalized-text window; the 262,144 code-point work
budget applies only when `truncate := false` (the 64 KiB limit always applies).
Fuzzy matching submits chunk-wide batches to the shared embedding pool; see
[typed matching](../api/12-text.md#typed-pair-matching).

### Typed deduplication

`text_dedupe_clusters` pins Granite independently of `anofox_tab_text_embed_model`.
It uses query-local singleton vectors; setting `anofox_tab_text_cache_size = 0`
also disables its query cache. A positive setting enables its byte-bounded cache
(4 KiB per configured entry, capped at 128 MiB and one-sixteenth of the memory limit).
Eviction recomputes deterministic singleton vectors and preserves clustering semantics.
Frozen defaults are `block_k = 20`, `threshold = 0.93`, and `retrieval = 'auto'`
(Exact AVX2 up to `2,048` rows per block; above `2,048` rows, local-only `duckir` -> `vss`
on DuckDB `2.0+`, falling back to the built-in deterministic IVF-Flat ANN prefilter with exact
rescoring rather than quadratic all-pairs scoring).
See [typed deduplication](../api/12-text.md#typed-record-deduplication).

## NER

Named-entity recognition finds person names, organizations, locations and other entities. It
uses the ggml CPU backend with verified quantized weights downloaded on first use. See
[PII detection](../api/06-pii.md#anofox_ner_status).

The first load of each shared model fixes its native executor budget to
`min(threads, physical cores)` from the loading caller. Setting `threads=1` before
that first load creates a one-thread pool. Executors share prepared weights and keep
separate activation arenas. Large batches split across executors, and concurrent
callers can combine partial batches. Later `threads` changes do not rebuild or resize that loaded pool. Independent model
revisions have independent pools. No separate NER thread
setting is needed.

| Setting | Effect |
|---------|--------|
| `anofox_tab_text_model_base_url` | Base for `<model>/model.q8_0.safetensors`, `vocab.txt` and `config.json`. Default: empty (per-family); NER resolves to `https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/` (a pinned commit of [datazoo/anofox-ner-models](https://huggingface.co/datazoo/anofox-ner-models)). Supports `file:///absolute/path/to/anofox-ner-models/`. Files must match the registry SHA-256 and sizes; corrupt files are repaired in the same download call. Cache: `~/.duckdb/extensions/anofox/ner/<model>/2/`. Old ONNX caches are ignored and left untouched. |
| `anofox_tab_text_auto_download` | `true` downloads the model (161 MiB for the default `bert-multi`, see `anofox_tab_text_ner_model`) from Hugging Face when it is not on disk. `false` never downloads: already-cached verified models still load and run, while missing models skip NER detection (`NAME` falls back silently to the given-name dictionary, `ORGANIZATION`/`LOCATION`/`MISC` are skipped, pattern recognizers keep working, `anofox_ner_status()` reports `NOT_DOWNLOADED`, and `pii_scan_table` marks status with `(NER unavailable)`). Set `anofox_ner_required = true` to fail closed instead of falling back. |
| `anofox_tab_text_ner_model` | Model name: `bert-multi` (default, 161 MiB) or `distilbert-multi` (118 MiB; German, English, French, Spanish, Italian, Dutch, Portuguese, Latvian, Arabic, Chinese), or `distilbert-en` (English only, 62 MiB, the only model that tags `MISC`). Selection is per caller; changing it selects another cached model or loads it on next use. Setting it after a load that failed (`FAILED`) or found no model (`NOT_DOWNLOADED`) makes the next detection load again. See [NER model](../api/06-pii.md#ner-model). |
| `anofox_ner_device` | `AUTO` (default) and `CPU` run on the ggml CPU backend. Legacy values (`GPU`, `NPU`, indexed devices, `AUTO:`, `HETERO:` and `MULTI:` lists) still pass the same SET-time validation and normalization, but fail at model load with `ggml backend: device '<value>' is not supported; use AUTO or CPU`. Setting a device or model after a failed load permits another attempt. Once loaded, a changed device takes effect only in a new process. |
| `anofox_tab_text_cache_size` | Number of NER results kept in an LRU cache; `0` disables the cache |
| `anofox_ner_required` | `false` (default): when the model is not available (`NOT_DOWNLOADED`, `FAILED`, `NOT_AVAILABLE`), detection goes on without it: `NAME` falls back to the name dictionary, and `ORGANIZATION`, `LOCATION` and `MISC` are not detected. `true`: a detection that needs the model (the default types, or a type list with `NAME`, `ORGANIZATION`, `LOCATION` or `MISC`) raises an error that names the status and how to fix it. Detections of pattern-based types only are not affected. |

The NER diagnostic `anofox_ner_status().max_batch_size` is the largest successfully
executed ggml batch in this process, measured in windows (0 before inference,
at most 32). It is observational, not a setting; cache hits do not increase it.

## Semantic profiling

`profile_semantic_types` adds no global settings. Its named options default to
`sample_size := 200`, `use_decide := true`, `allow_remote := false`; `columns` and
`labels` default as described in [Profiling](../api/10-profiling.md#profile_semantic_types).
The phone validator reads `anofox_tab_phonenumber_default_region` (unlike
`profile_table`, which uses `US`). The email validator explicitly uses regex mode.
The decide model id is resolved at bind time from `model` (or its alias `decide_model`), else decide's
`anofox_decide_model` setting. Passing `model`/`decide_model`/`allow_remote` with `use_decide := false` raises a `BinderException`. Hosted providers are rejected at bind and checked again
before inference unless `allow_remote := true` is explicit. This does not pin the
registry entry; see the [runtime guard limitation](../api/10-profiling.md#profile_semantic_types).

## Telemetry

Pseudonymous usage telemetry is sent to PostHog EU (`https://eu.i.posthog.com`) and honors
`enable_external_access`: when a database opens with `enable_external_access = false`, telemetry
defaults to disabled and no load event is sent.

| Setting | Effect |
|---------|--------|
| `anofox_telemetry_enabled` | `false` stops all later telemetry events of the process. The default is `true`, or `false` after any of the opt-outs below, so `current_setting('anofox_telemetry_enabled')` shows the effective state. `NULL` is rejected. |
| `anofox_telemetry_key` | PostHog project key the events are sent with |

**An opt-out applies to the whole process and is sticky.** All databases of a process share one
telemetry client. Once one of them opts out, telemetry also stays off for every database that
loads the extension later in that process. Each of these is an opt-out:

- `SET anofox_telemetry_enabled = false`, or the same value in the configuration the database is
  opened with
- opening the database with `enable_external_access = false`
- the environment variable `DATAZOO_DISABLE_TELEMETRY` set to `1`, `true`, `yes` or `on`
  (case-insensitive, surrounding whitespace ignored)

Only `SET anofox_telemetry_enabled = true` clears a sticky opt-out. While
`DATAZOO_DISABLE_TELEMETRY` is set, the extension still sends no load event for a new database.

A `SET` runs after the extension has loaded, so it cannot stop the one `extension_loaded` event.
Set `DATAZOO_DISABLE_TELEMETRY=1` (or `true`/`yes`/`on`, case-insensitive) in the environment or
open DuckDB with `enable_external_access = false` before `LOAD` to stop that one too. See
[Network and privacy](network-and-privacy.md#telemetry) and [TELEMETRY.md](../../TELEMETRY.md).

## Banner

| Setting | Effect |
|---------|--------|
| `datazoo_banner` | `false` hides the feedback banner. The banner prints at most once a day per extension, and only in an interactive terminal. The environment variable `DATAZOO_NO_BANNER=1` hides it too. |

## See also

- [Network and privacy](network-and-privacy.md)
- [Troubleshooting](troubleshooting.md)
- [API conventions](../api/00-conventions.md)
