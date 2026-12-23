---
name: anofox-tabular-pii
description: >
  PII detection, validation and masking for the anofox_tabular DuckDB extension: `pii_detect`,
  `pii_contains`, `pii_count`, `pii_mask`, `pii_mask_column`, `pii_mask_value`,
  `pii_redact_column`, the `pii_is_valid_iban`-style validators, `pii_scan_table`,
  `pii_audit_table`, `pii_status`, `pii_config`, the NER model (`anofox_ner_status`) and the
  DuckDB 2.0 `TABULAR MASK` / `SCAN PII` / `AUDIT PII` statements.
  Use when a user wants to find, audit, hash, redact or partially mask personal data
  (emails, phones, IBANs, cards, SSNs, German IDs, names) in DuckDB columns or tables.
version: 2026.12.21
user-invocable: false
---

# Anofox Tabular — PII Detection and Masking Cheat Sheet

**Extension:** `anofox_tabular` v2026.12.21 | **DuckDB:** v2.0.1 / v1.5.6 | **Naming:** short alias (`pii_mask`) = canonical `anofox_tab_pii_mask` (exception: `anofox_ner_status` has no alias)

Find PII in text values and tables, check identifiers by checksum, and mask PII with a redact,
partial, asterisk or hash strategy. Pattern types run locally; `NAME`, `ORGANIZATION`,
`LOCATION`, `MISC` use a NER model downloaded from Hugging Face on first use.

Load with `LOAD anofox_tabular;` (install: `INSTALL anofox_tabular FROM community;`).

NER shares the text runtime. Prefer `anofox_tab_text_ner_model`,
`anofox_tab_text_model_base_url`, `anofox_tab_text_auto_download` and
`anofox_tab_text_cache_size`: the corresponding `anofox_ner_*` names are deprecated,
synchronized aliases that warn when set. Defaults and inference behavior are unchanged.
With `warnings_as_errors=true`, use the new names; a rejected legacy SET leaves NER state unchanged.
`anofox_ner_device` and `anofox_ner_required` remain NER-specific. Inspect all registered
models with `text_model_status()`; explicitly provision one with
`text_download_model('bert-multi')`, also when automatic downloads are off.

## Critical gotchas

1. **`pii_mask(text)` always redacts.** `anofox_pii_default_mask_strategy` applies only to
   `pii_redact_column(value)` (one argument) and to `masked_value` of `pii_audit_table`.
2. **Detection-based masking misses PII.** `pii_mask` / `pii_mask_column` change only what
   detection finds: `Li` (short first name), `01511234567` (compact phone without a `Tel`/`Mobil`
   keyword), lower-case names, surnames the NER reads as ORG/LOC all stay in clear text. For a
   column known to hold one PII kind use `pii_mask_value(col, 'NAME', ...)` (masks the whole value,
   no detection). A re-scan of masked output cannot prove it clean.
3. **`pii_scan_table` and `pii_audit_table` run in the caller's transaction (`TEMP` tables and
   uncommitted rows work directly)** in a single pass, and fail closed if a column or view cast
   cannot be read. Use `pii_scan_query((SELECT ...))` / `pii_audit_query((SELECT ...))` to scan
   or audit arbitrary subqueries directly (`pii_audit_query` also takes `mask_strategy :=`).
4. **Column lists accept either comma-separated `VARCHAR`** (`'email, note'`, quote-aware for
   names with commas) **or `VARCHAR[]`** (`['email', 'note']`). Names are case-insensitive; an
   unknown name is a Binder Error listing the available columns. `id_column` of `pii_audit_table`
   is **named only** (`id_column := 'customer_id'`).
5. **PII recognition settings are process-wide and read once per statement.** NER model,
   mirror, cache size, download policy, required and device settings are caller-scoped. `anofox_pii_enabled_types` limits
   every PII function (incl. scans). Empty = all types except `POSTAL_CODE`; add it with
   `'DEFAULT,POSTAL_CODE'`. An unknown type name fails at `SET` (`Unknown PII type: FOO`).
   `pii_mask(text, strategy, types)`, `pii_mask_column`, and `pii_mask_value` take explicit
   type(s) that override the setting without mutating `anofox_pii_enabled_types`.
   `RESET` after a run.
6. **Bad option raises, bad value does not.** Unknown strategy → `Invalid mask strategy: ...`;
   unknown type → `Unknown PII type: ...`. Text without PII → empty list / unchanged text.
   `NULL` input or `NULL` strategy/type → `NULL`. Use `TRY()` when strategy/type come from data.
7. **`SET anofox_pii_default_mask_strategy = 'none'` is rejected**; `'none'` is fine as an
   explicit argument. Strategy names are case-insensitive.
8. **Checksums on by default.** `anofox_pii_require_checksum = true` drops mistyped IBANs/cards
   (they stay unmasked). For masking before an export set it `false` (matches at confidence 0.6)
   and keep `anofox_pii_min_confidence` ≤ 0.6. Validators (`pii_is_valid_*`) stay strict.
9. **`hash` is a pseudonym, not anonymisation:** first 16 hex chars of SHA-256 of the
   normalised value by default (`anofox_pii_hash_key = ''`). Set `SET anofox_pii_hash_key = '<secret>';`
   for keyed `HMAC-SHA-256` pseudonyms (redacted as `<redacted>` in `pii_config()` / `duckdb_settings()`).
   National phone numbers hash via `anofox_tab_phonenumber_default_region` (default `US`) — set it
   before hashing and keep it fixed while joining hashes.
10. **Offsets are UTF-8 bytes** (`start_pos` 0-based, `end_pos` exclusive), not characters.
    On DuckDB 2.0 slice with `decode(array_slice(encode(text), start_pos + 1, end_pos))`
    (`octet_length(VARCHAR)` is absent; use `octet_length(encode(text))`).
11. **NER/offline:** first NER-needing detection downloads the verified format-2 model to
    `~/.duckdb/extensions/anofox/ner/<model>/2/`. `SET anofox_tab_text_auto_download = false` → status
    `NOT_DOWNLOADED`, `NAME` falls back to a given-name dictionary (confidence 0.5),
    ORG/LOC/MISC are not found, scan status gets the suffix ` (NER unavailable)`, and a one-time
    `warn` trace notes the fallback. Set `SET anofox_ner_required = true` to fail closed on any
    missing model or runtime NER inference failure. The ggml CPU
    backend ships on Linux x64, macOS arm64 and Windows x64; unsupported CPUs report
    `NOT_AVAILABLE`. The portable benchmark instructions are in `bench/ner/README.md`.
12. **Raw PII in results:** `sample_values` (scan) and `original_value` / `matched_text` (audit)
    contain raw PII by default. Pass `include_values := false` on `pii_scan_table` /
    `pii_audit_table` to redact matched text to `[TYPE]` labels (or share only `masked_value` /
    aggregate counts).
13. **Not detected:** GDPR Art. 9 special categories (health, religion, ...), Swiss AHV, Austrian
    SVNR, bare 9-digit numbers, dates without a birth keyword.

## PII types

| Type | Notes |
|------|-------|
| `EMAIL` | incl. non-ASCII; inside URL queries / after `mailto:` the bare address matches |
| `PHONE` | `+`/`00` international, national with separator (`089/12345678`), US forms; compact national only after a phone keyword |
| `CREDIT_CARD` | brand prefix + length + Luhn; may wrap over one line break |
| `US_SSN` | `XXX-XX-XXXX` / `XXX XX XXXX` + area check |
| `IBAN` | registered country + length + MOD-97; irregular grouping OK |
| `IP_ADDRESS`, `URL`, `MAC_ADDRESS` | URL userinfo (`user:pw@`) is part of the URL match |
| `UK_NINO`, `US_PASSPORT`, `DE_TAX_ID`, `API_KEY`, `CRYPTO_ADDRESS` | API_KEY skips UUIDs and md5/sha hex digests |
| `DATE_OF_BIRTH` | a real date after a birth keyword (`geb.`, `DOB`, `born`, ...) |
| `DE_SVNR`, `DE_KVNR`, `DE_ID_CARD` | check digit; KVNR always needs a keyword, ID card a keyword or check digit |
| `POSTAL_CODE` | **off by default**; DE/AT/CH/NL/UK in address context |
| `NAME` | NER, dictionary fallback |
| `ORGANIZATION`, `LOCATION`, `MISC` | NER only; `MISC` only with `distilbert-en` |

Type-argument aliases (case-insensitive, for `pii_mask_column` / `pii_mask_value` / the setting):
`SSN`, `CC`/`CREDITCARD`, `IP`, `PERSON`/`PERSON_NAME`, `ORG`/`COMPANY`, `LOC`/`PLACE`/`GEO`,
`PASSPORT`, `CRYPTO`, `NINO`, `MAC`, `KEY`/`APIKEY`, `DOB`/`BIRTH_DATE`, `SVNR`/`RVNR`, `KVNR`,
`PERSONALAUSWEIS`, `POSTCODE`/`ZIP`/`PLZ`, `STEUER_ID`/`GERMAN_TAX_ID`.

## Detection

### `pii_detect`, `pii_detect_batch`, type detectors

```text
pii_detect(text VARCHAR) -> STRUCT(type VARCHAR, text VARCHAR, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE)[]
pii_detect_batch(texts VARCHAR[]) -> STRUCT(...)[][]          -- one list per element; NULL element -> NULL
pii_detect_emails | pii_detect_phones | pii_detect_credit_cards | pii_detect_ssns
  | pii_detect_ibans | pii_detect_names  (text VARCHAR) -> STRUCT(...)[]   -- one type each
```

`confidence`: 1.0 pattern; 0.6 checksum failure (only with `require_checksum = false`); 0.5
dictionary name; NER model score (≥ 0.7). Disabled types are skipped by `pii_detect`.

```sql
SELECT m.type, m.text, m.start_pos, m.end_pos, m.confidence
FROM (SELECT unnest(pii_detect('Contact john.doe@example.com, SSN 123-45-6789')) AS m);
```

```text
EMAIL   john.doe@example.com   8  28  1.0
US_SSN  123-45-6789           34  45  1.0
```

```sql
SELECT [len(x) FOR x IN pii_detect_batch(['a@b.com', 'no pii here', 'SSN 123-45-6789 and c@d.org'])] AS per_element,
       [m.text FOR m IN pii_detect_ibans('Wire to DE89370400440532013000')] AS ibans,
       [m.text FOR m IN pii_detect_phones('Call +1 (415) 555-1234')]        AS phones;
-- per_element = [1, 0, 2]
```

`pii_detect_names('Angela Merkel met Barack Obama')` returns both names with the NER model;
offline (dictionary fallback) only `Angela Merkel` at confidence 0.5.

### `pii_contains`, `pii_count`

```text
pii_contains(text VARCHAR) -> BOOLEAN
pii_count(text VARCHAR) -> BIGINT
```

```sql
SELECT pii_contains('Contact us at support@company.com') AS has_pii,          -- true
       pii_count('Email: a@b.com, SSN: 123-45-6789, Card: 4111111111111111') AS n;  -- 3
```

## Masking

### Strategies (case-insensitive)

| Strategy | Effect |
|----------|--------|
| `redact` | `[TYPE]` label (default of `pii_mask`) |
| `partial` | type-specific, never more than half of letters/digits (`***-**-6789`) |
| `asterisk` | one `*` per character (characters, not bytes) |
| `hash` | 16 hex chars of SHA-256 of the normalised value |
| `none` | unchanged (explicit argument only) |

Partial rules (selection): EMAIL `j*******@*********.com`; PHONE `+***-***-5678`; CREDIT_CARD
`4111********1111` (first 4 only from 16 digits); US_SSN last 4; IBAN `DE89**************3000`;
IP first octet; URL scheme + TLD, path → `/***`; NAME first char per word (words ≤ 4 chars fully
masked); ORG/LOC up to 3 chars; DATE_OF_BIRTH keeps the year (`**.**.1985`); POSTAL_CODE first 2;
DE_SVNR area; DE_KVNR / DE_ID_CARD / US_PASSPORT first char; other types first/last char(s).

Hash normalisation: PHONE → E.164 via the phone module (invalid numbers: separators removed);
CREDIT_CARD, US_SSN, DE_TAX_ID → spaces `-` `.` `/` `(` `)` removed; IBAN, UK_NINO, DE_SVNR,
DE_KVNR, DE_ID_CARD → same plus upper-case; EMAIL → lower-case; others as matched.

### `pii_mask` / `pii_redact_column`

```text
pii_mask(text VARCHAR [, strategy VARCHAR [, types VARCHAR[]]]) -> VARCHAR  -- default 'redact', setting ignored; 3rd arg scopes types per call
pii_redact_column(value VARCHAR [, strategy VARCHAR]) -> VARCHAR            -- default anofox_pii_default_mask_strategy
```

In the 3-argument `pii_mask(text, strategy, types)` overload, `types` overrides
`anofox_pii_enabled_types` for that call only (avoiding NER downloads when only pattern types are
listed): an empty list `[]` raises `pii_mask: types list cannot be empty`, a `NULL` element raises
`pii_mask: types list cannot contain NULL`, an empty string raises `pii_mask: types list cannot
contain empty strings`, `'DEFAULT'` expands all non-opt-in types, and a `NULL` list returns `NULL`.

```sql
SELECT s AS strategy, pii_mask('SSN: 123-45-6789, mail a.b@example.com', s) AS masked
FROM (VALUES ('redact'), ('partial'), ('asterisk'), ('hash'), ('none')) t(s);
```

```text
redact   │ SSN: [US_SSN], mail [EMAIL]
partial  │ SSN: ***-**-6789, mail a**@*******.com
asterisk │ SSN: ***********, mail ***************
hash     │ SSN: 15e2b0d3c33891eb, mail a6f1bad172104d25
none     │ SSN: 123-45-6789, mail a.b@example.com
```

```sql
SELECT pii_mask('x@y.com', 'blur');
```

```text
Invalid Input Error: Invalid mask strategy: blur. Valid values: redact, hash, partial, asterisk, none (case-insensitive)
```

### `pii_mask_column` — mask one detected type

```text
pii_mask_column(value VARCHAR, pii_type VARCHAR, strategy VARCHAR) -> VARCHAR
```

All three required; type and strategy may vary per row; `NULL` argument → `NULL`. Other PII in
the text stays. Detection runs only for that type (no NER inference unless the type is a NER type).

```sql
SELECT pii_mask_column('SSN 123-45-6789, mail a@b.com', 'US_SSN', 'partial') AS masked;
-- SSN ***-**-6789, mail a@b.com
```

### `pii_mask_value` — mask the whole value, no detection

```text
pii_mask_value(value VARCHAR, pii_type VARCHAR, strategy VARCHAR) -> VARCHAR
```

Whole value = one match of `pii_type`. `hash` gives the same value `pii_mask` gives a detected
match (joinable). Empty string stays empty; `NULL` → `NULL`.

```sql
SELECT pii_mask_value('Li', 'NAME', 'redact')                       AS first_name,  -- [NAME]
       pii_mask_value('01511234567', 'PHONE', 'partial')            AS phone,       -- ***-***-4567
       pii_mask_value('jane.doe@acme-corp.com', 'EMAIL', 'partial') AS email,       -- j*******@*********.com
       pii_mask_column('01511234567', 'PHONE', 'redact')            AS not_found;   -- unchanged
```

Hash equality across formats (set the phone region first):

```sql
SET anofox_tab_phonenumber_default_region = 'DE';
SELECT phone, pii_mask_value(phone, 'PHONE', 'hash') = left(sha256('+49301234567'), 16) AS same_as_e164
FROM (VALUES ('030 1234567'), ('+49 30 1234567'), ('0049 30 1234567')) t(phone);   -- all true
RESET anofox_tab_phonenumber_default_region;
```

## Validation (single identifiers, not free text)

```text
pii_is_valid_ssn(ssn VARCHAR) -> BOOLEAN                    -- format + area number
pii_is_valid_iban(iban VARCHAR) -> BOOLEAN                  -- registered country, length, MOD-97
pii_is_valid_credit_card(card_number VARCHAR) -> BOOLEAN    -- Luhn
pii_is_valid_nino(nino VARCHAR) -> BOOLEAN                  -- UK NINO format
pii_is_valid_de_tax_id(tax_id VARCHAR) -> BOOLEAN           -- 11 digits + check digit
pii_is_valid_crypto_address(address VARCHAR) -> BOOLEAN     -- BTC Base58Check / bech32, ETH hex
```

```sql
SELECT pii_is_valid_credit_card('4111111111111111') AS card_ok,   -- true
       pii_is_valid_iban('DE89370400440532013001')  AS iban_bad,  -- false
       pii_is_valid_ssn('000-12-3456')              AS ssn_bad,   -- false (area 000)
       pii_is_valid_nino('AB123456C')               AS nino,      -- true
       pii_is_valid_de_tax_id('65929970489')        AS tax_id,    -- true
       pii_is_valid_crypto_address('1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa') AS btc;  -- true
```

## Table functions

Sample table used below:

```sql
CREATE TABLE customers AS
SELECT * FROM (VALUES
    (101, 'anna@example.com', '123-45-6789', '4111 1111 1111 1111', 'Call me on +1 (415) 555-1234'),
    (102, 'bob@example.org',  NULL,          NULL,                  'No contact details here'),
    (103, 'not an email',     '987-65-4320', NULL,                  'Wire to DE89370400440532013000')
) t(customer_id, email, ssn, card, note);
```

### `pii_scan_table` — which columns hold which PII

```text
pii_scan_table(table_name VARCHAR [, columns VARCHAR] [, include_values := BOOLEAN = true]) -> TABLE(
    column_name VARCHAR, pii_type VARCHAR, match_count BIGINT, sample_values VARCHAR[],
    confidence DOUBLE, values_scanned BIGINT, status VARCHAR, checked_types VARCHAR[],
    ner_model VARCHAR)
```

| Param | Default | Meaning |
|-------|---------|---------|
| `table_name` | required | table or view |
| `columns` | all text columns (`VARCHAR`, `JSON`, nested types containing `VARCHAR`, scanned as their VARCHAR rendering) | comma-separated; positional or `columns := '...'`; a named non-text column is cast to VARCHAR and scanned |
| `include_values` | `true` | named only; `false` redacts `sample_values` to `[TYPE]` labels (`NULL` is a Binder Error) |

One row per (column, type found) plus one row per column without a match, in table column
order, then by `pii_type`. `pii_type` `NULL` / `match_count` 0 on no-match rows.
`status`: `scanned`, `no_match`, `skipped (<TYPE>)` (non-text column), `error (<msg>)`, and
`scanned (NER unavailable)` / `no_match (NER unavailable)` when NER types are enabled but the
model could not run. `checked_types`: types applied (sorted; ORG/LOC/MISC dropped when NER
unavailable). `ner_model`: model that ran, else `NULL`. `match_count` counts matches, not rows.
`sample_values`: up to 5 raw matched values.

```sql
SELECT column_name, pii_type, match_count, values_scanned, status
FROM pii_scan_table('customers')
WHERE pii_type IS NOT NULL;
-- email EMAIL 2 · ssn US_SSN 1 · card CREDIT_CARD 1 · note IBAN 1 · note PHONE 1
-- status is 'scanned' with the NER model, 'scanned (NER unavailable)' offline
```

`no_match` covers only `checked_types`:

```sql
SET anofox_pii_enabled_types = 'EMAIL';
SELECT column_name, status, checked_types, ner_model
FROM pii_scan_table('customers', columns := 'email, note');
-- email scanned [EMAIL] NULL · note no_match [EMAIL] NULL   (no NER type enabled -> no suffix)
RESET anofox_pii_enabled_types;
```

### `pii_audit_table` — one row per match

```text
pii_audit_table(table_name VARCHAR [, columns VARCHAR] [, id_column := VARCHAR] [, include_values := BOOLEAN = true]) -> TABLE(
    row_id BIGINT, [<id_column> <its type>,] column_name VARCHAR, pii_type VARCHAR,
    original_value VARCHAR, masked_value VARCHAR, start_pos BIGINT, end_pos BIGINT,
    confidence DOUBLE, matched_text VARCHAR)
```

`row_id` is the 1-based row number. `masked_value` = whole cell masked with
`anofox_pii_default_mask_strategy` (only detected PII). `original_value`, `matched_text` = raw PII
unless `include_values := false` (which redacts detected PII to `[TYPE]` labels; `NULL` is a
Binder Error). Column read errors fail fast with `Invalid Input Error` instead of skipping the
column. Positions are UTF-8 bytes within the cell (or its VARCHAR rendering for nested columns).

```sql
SELECT customer_id, column_name, pii_type, masked_value
FROM pii_audit_table('customers', 'ssn, note', id_column := 'customer_id')
ORDER BY customer_id, column_name;
```

```text
101 │ note │ PHONE  │ Call me on [PHONE]
101 │ ssn  │ US_SSN │ [US_SSN]
103 │ note │ IBAN   │ Wire to [IBAN]
```

### `pii_status`, `pii_config`

```text
pii_status() -> TABLE(pii_type VARCHAR, recognizer_name VARCHAR, enabled BOOLEAN, pattern_info VARCHAR)  -- 22 rows
pii_config() -> TABLE(option_name VARCHAR, option_value VARCHAR, description VARCHAR)                   -- the 5 anofox_pii_* settings
```

```sql
SELECT pii_type FROM pii_status() WHERE NOT enabled;   -- POSTAL_CODE under the default setting
SELECT option_name, option_value FROM pii_config();
```

### `anofox_ner_status` (no alias)

```text
anofox_ner_status() -> TABLE(onnx_available BOOLEAN, model_status VARCHAR, model_path VARCHAR,
                             model_size_mb DOUBLE, status_message VARCHAR, backend VARCHAR, max_batch_size UBIGINT)
```

`onnx_available` = build has ggml NER (name kept for compatibility). `model_status`:
`NOT_LOADED` (loads/downloads on first NER detection), `DOWNLOADING`, `LOADED`, `FAILED`
(`status_message` says why), `NOT_DOWNLOADED` (not on disk and auto-download off; reported
immediately), `NOT_AVAILABLE` (unsupported CPU or NER not compiled in).

```sql no-run
-- result depends on the build and on whether the model is on disk
SELECT onnx_available, model_status, status_message FROM anofox_ner_status();
```

## NER model

| `anofox_tab_text_ner_model` | Languages | Entities | Download |
|--------------------|-----------|----------|----------|
| `bert-multi` (default) | de, en, fr, es, it, nl, pt, lv, ar, zh | PER, ORG, LOC | 161 MiB |
| `distilbert-multi` | as bert-multi | PER, ORG, LOC | 118 MiB |
| `distilbert-en` | English only | PER, ORG, LOC, MISC | 62 MiB |

File mirrors must have an empty host or `localhost`; remote hosts and UNC paths
(including encoded leading separators) are rejected at SET and transfer time.
Query interruption also cancels waits for another connection to load or download
the same model. Downloads fail closed if curl cannot enforce the security limits.

- `backend` is `ggml`; `AUTO` and `CPU` run on CPU. Total active native threads
  across the shared-weight executor pool are fixed at first load from the loading caller's DuckDB `threads` and
  available physical cores. `SET threads=1` before first load means one native thread. Later changes do not resize the pool. Large batches
  split across executors; concurrent callers can combine partial batches.
  Legacy GPU/NPU/indexed/list device settings remain accepted at SET but fail on load with
  `ggml backend: device '<value>' is not supported; use AUTO or CPU`.
- `max_batch_size` is the largest successful native batch in this process (windows,
  0 before inference, at most 32); cache hits do not increase it.
- Source: `anofox_tab_text_model_base_url` defaults to empty (per-family), resolving for NER to
  `https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/` (a pinned commit).
  A mirror or `file:///absolute/path/to/anofox-ner-models/` with the same layout works too.
  Cache: `~/.duckdb/extensions/anofox/ner/<model>/2/`, with `model.q8_0.safetensors`, `vocab.txt`
  and `config.json`. Downloads are SHA-256/size checked before atomic rename. Old ONNX folders
  are ignored and retained. The weights contain q8_0 projections and q6_K word embeddings;
  the graph and tensor map are embedded.
- `anofox_tab_text_ner_model` is caller-scoped and can change between statements.
  Two connections can load different models. Immutable resources are shared by model
  ID/revision; typed result caches and failures belong to the calling connection.
  Both provisioning paths honor `enable_external_access`; `text_model_status()` checks
  only sizes, while load/download verify hashes. Downloads repair corruption in one call.

- Models are cased: lower-case names (`klaus fischer`) are not found. NER < 0.7 never reported.
  Pattern matches win over overlapping NER spans; NER spans widen to whole words; bare ISO
  country/currency codes (`DE`, `EUR`) are dropped.
- Cost: batched CPU inference per distinct text/window (LRU cache `anofox_tab_text_cache_size`).
  Unique free-text values average ~4.7 ms/row (~210 rows/s) with NER vs ~0.6 µs/row (~8,000× faster)
  pattern-only. Values with no word, or whose letters all lie inside pattern matches, skip the model.
  Long texts are windowed (256 tokens, 64 overlap). For bulk scans, restrict `anofox_pii_enabled_types`
  to pattern types so no inference runs.
- **Large tables:** `pii_scan_table` reads every row of every column (no sampling), and
  `pii_audit_table` is a second full pass; with NER, 1M distinct texts take hours. Scan a sample
  first (`CREATE VIEW crm_sample AS SELECT * FROM crm USING SAMPLE 10000;`), then audit only the
  columns the scan flagged.
- Dictionary fallback (`NAME` without model): capitalised known given name plus up to two
  following capitalised words (`Sabine Weiß`), confidence 0.5; a surname alone is not found.

With the model loaded (shown, not run here):

```text
pii_mask('Mit freundlichen Grüßen Jürgen Schäfer, Allianz Versicherungs-AG, München')
-> Mit freundlichen Grüßen [NAME], [ORGANIZATION], [LOCATION]
```

## Settings

| Setting | Type | Default | Meaning |
|---------|------|---------|---------|
| `anofox_pii_enabled_types` | VARCHAR | `''` (all except POSTAL_CODE) | comma-separated types; `DEFAULT` = default set; unknown type errors at SET |
| `anofox_pii_min_confidence` | DOUBLE | `0.5` | drop matches below (0.0–1.0, else error) |
| `anofox_pii_default_mask_strategy` | VARCHAR | `redact` | for `pii_redact_column(value)` and audit `masked_value`; `none` rejected; stored lower-case |
| `anofox_pii_require_checksum` | BOOLEAN | `true` | `false`: report checksum-failing IBAN/card at 0.6 |
| `anofox_pii_deep_validation` | BOOLEAN | `false` | drop phone matches whose length the phone module finds impossible |
| `anofox_tab_text_auto_download` | BOOLEAN | `true` | `false`: never download; NER skipped (`NOT_DOWNLOADED`) |
| `anofox_tab_text_ner_model` | VARCHAR | `bert-multi` | `bert-multi`, `distilbert-multi`, `distilbert-en` |
| `anofox_ner_device` | VARCHAR | `AUTO` | `CPU`, `GPU`, `NPU`, `GPU.0`, `HETERO:GPU,CPU`, ...; stored upper-case |
| `anofox_tab_text_cache_size` | BIGINT | `10000` | LRU entries for NER results; `0` disables |
| `anofox_ner_required` | BOOLEAN | `false` | `true`: NER-needing detection raises when model unavailable |
| `anofox_tab_phonenumber_default_region` | VARCHAR | `US` | region for national phone numbers in hashing / deep validation |

Offline / fully pattern-based run:

```sql
SET anofox_tab_text_auto_download = false;
SET anofox_pii_enabled_types = 'EMAIL,PHONE,CREDIT_CARD,US_SSN,IBAN,IP_ADDRESS';
SELECT pii_mask('Anna Schmidt, anna@example.com, server 10.0.0.7') AS masked;
-- Anna Schmidt, [EMAIL], server [IP_ADDRESS]
RESET anofox_pii_enabled_types;
```

`anofox_ner_required` fails loudly instead of silently skipping NER:

```sql no-run
-- result depends on whether the model is on disk
SET anofox_tab_text_auto_download = false;
SET anofox_ner_required = true;
SELECT pii_mask('Ticket from Anna Schmidt');
```

```text
Invalid Input Error: anofox_ner_required is true but the NER model is not available (status NOT_DOWNLOADED: NER model not downloaded: anofox_tab_text_auto_download is false.
```

(Only when the model is not on disk; detections of pattern-only types are not affected.)

## Canonical workflow — scan, audit, mask for export

```sql
-- 1. the data
CREATE TABLE crm_contacts AS
SELECT * FROM (VALUES
    (1, 'Li',    'li@example.com',    '01511234567', '4111 1111 1111 1111', 'Refund to DE89 3704 0044 0532 0130 00'),
    (2, 'Carol', 'carol@example.net', '030 1234567', NULL,                  'Server 192.168.1.20 is down'),
    (3, 'Bo',    'not an email',      NULL,          '5500 0000 0000 0004', 'SSN 219-09-9999 on file')
) t(contact_id, first_name, email, phone, card, note);

-- 2. which columns hold PII (keep the full result as the audit record)
CREATE TABLE crm_scan AS
SELECT column_name, pii_type, match_count, values_scanned, status, checked_types, ner_model
FROM pii_scan_table('crm_contacts');

-- 3. findings per row, without raw values
SELECT contact_id, column_name, pii_type, masked_value
FROM pii_audit_table('crm_contacts', 'note, card', id_column := 'contact_id')
ORDER BY contact_id, column_name;
```

```sql
-- 4. export preset: mask mistyped numbers too, explicit settings
SET anofox_pii_require_checksum = false;
SET anofox_pii_min_confidence = 0.5;
SET anofox_tab_phonenumber_default_region = 'DE';

-- 5. known-PII columns: pii_mask_value; free text: pii_mask
CREATE TABLE crm_export AS
SELECT contact_id,
       pii_mask_value(first_name, 'NAME', 'redact')   AS first_name,
       pii_mask_value(email, 'EMAIL', 'partial')      AS email,
       pii_mask_value(phone, 'PHONE', 'hash')         AS phone_pseudonym,
       pii_mask_value(card, 'CREDIT_CARD', 'hash')    AS card_pseudonym,
       pii_mask(note, 'redact')                       AS note
FROM crm_contacts;

-- 6. record the effective settings next to the export, then reset
SELECT current_setting('anofox_pii_require_checksum') AS require_checksum,
       current_setting('anofox_pii_enabled_types')    AS enabled_types,
       current_setting('anofox_tab_text_ner_model')            AS ner_model;
RESET anofox_pii_require_checksum;
RESET anofox_pii_min_confidence;
RESET anofox_tab_phonenumber_default_region;
```

## Common patterns

```sql
-- Flag rows with any PII in a free-text column
SELECT customer_id, pii_count(note) AS findings FROM customers WHERE pii_contains(note);

-- Per-row type/strategy from a policy table; TRY() guards bad policy entries
SELECT TRY(pii_mask_column(v, t, s)) AS masked
FROM (VALUES ('SSN 123-45-6789', 'ssn', 'partial'), ('a@b.com', 'EMAIL', 'hash'), ('x', 'EMAIL', 'blur')) p(v, t, s);

-- Mask in place
UPDATE customers SET note = pii_mask(note, 'redact');

-- Add postal codes to the default types
SET anofox_pii_enabled_types = 'DEFAULT,POSTAL_CODE';
SELECT pii_mask('Musterstraße 12, 80331 München') AS masked;   -- Musterstraße 12, [POSTAL_CODE] München
RESET anofox_pii_enabled_types;

-- Pseudonymous join key: hashes of differently formatted cards match
SELECT pii_mask_value('4111-1111-1111-1111', 'CREDIT_CARD', 'hash')
     = pii_mask_value('4111 1111 1111 1111', 'CREDIT_CARD', 'hash') AS same;   -- true

-- Mask specific PII types without mutating anofox_pii_enabled_types
SELECT pii_mask('Mail a@b.de, call +49 171 1234567', 'redact', ['EMAIL']) AS masked;
```

## PEG SQL dialect (`TABULAR MASK` / `SCAN PII` / `AUDIT PII`, DuckDB 2.0+)

```text
TABULAR SCAN PII  [SQL] ON <table> [(<col>, ...)]                   -- lowers to pii_scan_table
TABULAR AUDIT PII [SQL] ON <table> [(<col>, ...)] [BY <id_col>]     -- lowers to pii_audit_table
TABULAR MASK      [SQL] ON <table> | (<subquery>) (
    <col> USING <strategy>,                    -- pii_mask: all enabled types, NER included
    <col> (<TYPE>, ...) USING <strategy>,      -- pii_mask: only these types
    <col> AS <TYPE> USING <strategy>           -- pii_mask_value: whole value, no detection
)                                              -- all columns come back, the listed ones masked
```

`SQL` after the verb returns the lowered query in one `sql` column and runs nothing.
`TABULAR MASK <expr> ... USING <strategy>` also works inline in a `SELECT` list.

```sql
-- DuckDB 2.0+
SET active_grammar_extensions = ['tabular'];
SET anofox_pii_enabled_types = 'EMAIL,PHONE,US_SSN,CREDIT_CARD,IBAN';   -- pattern types, no NER model

SELECT column_name, pii_type, match_count
FROM (TABULAR SCAN PII ON customers)
WHERE pii_type IS NOT NULL;

SELECT customer_id, pii_type, masked_value
FROM (TABULAR AUDIT PII ON customers (note) BY customer_id);

SELECT customer_id, email, ssn, note
FROM (
    TABULAR MASK ON (SELECT customer_id, email, ssn, note FROM customers) (
        email AS EMAIL USING partial,
        ssn AS US_SSN USING hash,
        note (PHONE, IBAN) USING redact
    )
)
ORDER BY customer_id;

TABULAR MASK SQL ON customers (note (PHONE) USING redact);
RESET anofox_pii_enabled_types;
```

Pitfalls:

- **Activate first:** `SET active_grammar_extensions = ['tabular'];` (a list, combines with other
  grammar extensions). The legacy `SET current_dialect = 'tabular';` holds one dialect and
  overrides the list.
- **Governance logs must not hold raw PII.** Store scan and audit results with
  `include_values := false`: `pii_scan_table('customers', include_values := false)`,
  `pii_audit_table('customers', id_column := 'customer_id', include_values := false)`. The
  `SCAN PII` / `AUDIT PII` statements have no `WITH` clause for it: use the functions, or select
  only columns without raw values (`masked_value`, counts).
- **Compliance masking must fail closed:** `SET anofox_ner_required = true;` before an unscoped
  `<col> USING <strategy>`. Otherwise a missing NER model leaves organisations, locations and most
  names unmasked.
- **Known-PII columns:** use `<col> AS <TYPE> USING ...`. The other two forms mask only what
  detection finds.
- Column names, types and strategies are identifiers here (`email AS EMAIL USING partial`), not
  strings as in the functions.

See `docs/guides/tabular-sql-dialect.md`.

For recognizer anti-false-positive gates, UTF-8 byte-offset normalization, and the `ggml` NER executor pool, see `docs/architecture/03-pii-and-ner-engine.md`.
