# Troubleshooting

> Common errors and how to fix them.

**Use this page to:**
- Get the extension installed and loaded
- Fix errors about missing tables, data or models
- Quiet the log output

## The extension is not found

```text
Catalog Error: ... anofox_tabular ... not found
```

Install it from the DuckDB community repository, then load it:

```sql no-run
INSTALL anofox_tabular FROM community;
LOAD anofox_tabular;
```

To upgrade to the newest release, install again with `FORCE`:

```sql no-run
FORCE INSTALL anofox_tabular FROM community;
```

The extension is built for DuckDB v1.5.6 and DuckDB 2.0, on `linux_amd64`, `osx_arm64` (Apple
silicon) and `windows_amd64`. Intel Macs (`osx_amd64`) are no longer supported since v2026.10.31.
Other DuckDB versions or platforms cannot load it. Check your
version with `SELECT version();`.

## Tracing output (`[anofox]` lines on stderr)

Tracing defaults to `warn`, so normal queries stay quiet and only warnings and errors are
printed to stderr. To inspect detailed diagnostics, raise the level to `info` or `debug`; to
silence even warnings, turn tracing off:

```sql
SET anofox_tab_trace_level = 'info';
SET anofox_tab_trace_enabled = false;
```

Set `ANOFOX_TRACE_LEVEL=off` (or `info`/`debug`) in the environment before starting DuckDB to
control tracing during `LOAD`. See [Configuration: tracing](configuration.md#tracing).

## TEMP tables, CTEs, and open transactions

All profiling, anomaly detection, PII, data quality, diffing, and text table functions run
inside the caller's own session and transaction: `TEMP` tables and uncommitted rows inside
`BEGIN ... COMMIT` work directly:

```sql
CREATE TEMP TABLE scratch AS SELECT range * 1.0 AS v FROM range(50);
SELECT total_count FROM isolation_forest('scratch', 'v', seed := 42);
```

```text
┌─────────────┐
│ total_count │
│    int64    │
├─────────────┤
│          50 │
└─────────────┘
```

To pass an ad-hoc subquery or CTE directly to anomaly detection or PII scanning without
materializing a table, use the `*_query` table functions (`isolation_forest_query`,
`dbscan_query`, `outlier_tree_query`, `pii_scan_query`, `pii_audit_query`). Only a checks
*view* passed to `run_checks` still reads outside the open transaction; pass a checks table
(`TEMP` or regular) or `run_checks_spec(...)` inside an uncommitted transaction instead. See
[API conventions](../api/00-conventions.md#table-and-column-arguments).

## Stopping a long call

Ctrl-C in the DuckDB CLI and `Connection.interrupt()` in Python stop the long-running table
functions within a moment: the anomaly functions while they fit or score, `pii_scan_table` and
`pii_audit_table` between input chunks and before each NER inference, the profiling functions
during their queries, and the NER-based scalar functions (`pii_mask`, `pii_detect`, ...) before
each NER inference. The call fails with `INTERRUPT Error: Interrupted!`.

## "Invalid named parameter"

Most parameters are positional. Only a few accept `name := value`; the list is in
[API conventions](../api/00-conventions.md#named-parameters).

## libpostal data missing

`postal_parse_address` and `postal_expand_address` need about 500 MB of data. Download it once:

```sql no-run
SELECT postal_load_data();
```

An error `libpostal data not downloaded: anofox_tab_postal_auto_download is false` means the
automatic download on first use is switched off; `postal_load_data()` still downloads, or
`SET anofox_tab_postal_auto_download = true`.

The data goes to `anofox_tab_postal_data_path`, by default `~/.duckdb/extensions/libpostal` in
your home directory. `postal_status()` shows the directory in use and whether the data is there:

```sql no-run
SELECT data_present, data_dir FROM postal_status();
```

Release v2026.10.25 and older stored the data relative to the working directory, in
`.duckdb/extensions/libpostal`, so every new working directory downloaded it again. A complete
copy there is still used while the home directory has none; move it to
`~/.duckdb/extensions/libpostal` to use it from every working directory. See
[Postal addresses: where the data goes](../api/02-postal.md#where-the-data-goes).

The postal functions are not available on Windows, and may be missing on macOS builds. See
[Postal addresses](../api/02-postal.md).

## "Problem with the SSL CA cert" when downloading the NER model or postal data

```text
[anofox] [warn] ner: Download attempt 1 failed: Problem with the SSL CA cert (path? access rights?) (HTTP 0)
```

The download of the NER model or the libpostal data could not load a list of trusted
certificate authorities (CA bundle). `anofox_ner_status()` then reports `FAILED` with
`Failed to download model`, and `postal_load_data()` fails.

The extension looks for a CA bundle before each download, in this order:

1. The file named by the environment variable `CURL_CA_BUNDLE`, else `SSL_CERT_FILE`. The file is
   used even when it does not exist, so a wrong path fails visibly.
2. The bundle compiled into the bundled libcurl, when that file exists.
3. The first existing file of `/etc/ssl/certs/ca-certificates.crt` (Debian, Ubuntu, Arch),
   `/etc/pki/tls/certs/ca-bundle.crt` (RHEL, Fedora), `/etc/ssl/ca-bundle.pem` (openSUSE),
   `/etc/pki/tls/cacert.pem`, `/etc/ssl/cert.pem` (macOS, Alpine),
   `/usr/local/etc/openssl/cert.pem` and `/opt/homebrew/etc/openssl@3/cert.pem` (Homebrew).

`SSL_CERT_DIR`, when set, adds a directory of certificates. If the error persists, your bundle
is in another place: set the variable before you start DuckDB, for example

```bash
SSL_CERT_FILE=/etc/ssl/certs/ca-certificates.crt duckdb
```

The trace at level `debug` shows which bundle a download used (`ner: TLS CA bundle ...`).

**Release v2026.10.25 and older.** These releases do not look for a bundle: the Linux build
only knows `/etc/pki/tls/certs/ca-bundle.crt`, which exists on RHEL and Fedora but not on Debian,
Ubuntu or Arch, and the environment variables above have no effect on them. Upgrade
(`FORCE INSTALL anofox_tabular FROM community;`), or work around it in one of two ways:

- Link your system bundle to the expected path (needs root):

  ```bash
  sudo mkdir -p /etc/pki/tls/certs
  sudo ln -s /etc/ssl/certs/ca-certificates.crt /etc/pki/tls/certs/ca-bundle.crt
  ```

- Download the files with the system `curl` into the places the extension reads them from:

  ```bash
  # NER model: the default bert-multi (about 169 MB); for distilbert-en or distilbert-multi
  # replace the model name in both lines
  model=bert-multi
  dir=~/.duckdb/extensions/anofox/ner/$model/2
  base=https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/$model
  mkdir -p "$dir"
  for f in model.q8_0.safetensors vocab.txt config.json; do curl -L -o "$dir/$f" "$base/$f"; done

  # libpostal data (about 500 MB); use the directory of anofox_tab_postal_data_path
  dir=~/.duckdb/extensions/libpostal
  mkdir -p "$dir"
  for f in language_classifier.tar.gz libpostal_data.tar.gz parser.tar.gz; do
    curl -L "https://public-read-libpostal-data.s3.amazonaws.com/v1.1.0/$f" | tar -xz -C "$dir"
  done
  ```

  `~/.duckdb/extensions/libpostal` is the default data path; if you unpack the data elsewhere,
  `SET anofox_tab_postal_data_path` to that directory before the first postal call.

## Names, organizations or locations are not detected

These PII types need the NER model. Check its state:

```sql
SELECT onnx_available, model_status FROM anofox_ner_status();
```

```text
┌────────────────┬──────────────┐
│ onnx_available │ model_status │
│    boolean     │   varchar    │
├────────────────┼──────────────┤
│ true           │ NOT_LOADED   │
└────────────────┴──────────────┘
```

| `model_status` | Meaning |
|----------------|---------|
| `NOT_LOADED` | The model loads on the first NER-based detection |
| `DOWNLOADING` | The model is being downloaded |
| `LOADED` | NER is active |
| `NOT_DOWNLOADED` | The model is not on disk and `anofox_ner_auto_download` is `false` |
| `FAILED` | Download or load failed; `status_message` says why. After fixing the cause, `SET anofox_ner_device` or `SET anofox_ner_model` makes the next detection load again |
| `NOT_AVAILABLE` | This build has no NER backend (`onnx_available = false`); shipped builds report `backend = 'ggml'` |

A failed load does not stop detection: `NAME` falls back to the name dictionary, and
`ORGANIZATION`, `LOCATION` and `MISC` are not detected. Check `status_message` for missing, corrupt or incompatible model assets and verify
`anofox_ner_model_base_url` is reachable. The ggml backend runs on `CPU` or `AUTO`;
loading with `GPU` fails with a `ggml backend: device 'GPU' is not supported` message.
Set `anofox_ner_device = 'CPU'` to retry. After fixing the model source, set
`anofox_ner_model` again and retry detection.
To make a missing model an error instead of a silent fallback, `SET anofox_ner_required = true`.

The default model `bert-multi` handles German, English and eight other languages; values longer
than 256 tokens are read in overlapping windows.
Without the model, `pii_scan_table` reports `scanned (NER unavailable)` or
`no_match (NER unavailable)`. See
[PII detection](../api/06-pii.md#anofox_ner_status).

## SMTP checks time out

The `smtp` mode connects to the mail host, usually on port 25, which many networks block. The
SMTP timeouts default to 5000 ms, which is also their maximum; larger values are rejected:

```sql
SET anofox_tab_email_smtp_connect_timeout_ms = 10000;
```

```text
Invalid Input Error: anofox_tab_email_smtp_connect_timeout_ms must be between 1 and 5000
```

If port 25 is blocked, use the `dns` mode, which checks the MX records only.

## Error messages that end with "Unexpected? Please report it"

Some errors end with a link to the issue tracker, also for wrong arguments. If the error is
about your input, fix the call. If it looks like a bug, please
[open an issue](https://github.com/DataZooDE/anofox-tabular/issues) with the query and a small
sample of the data.

## See also

- [Configuration](configuration.md)
- [Network and privacy](network-and-privacy.md)
- [Getting started](../guides/01-getting-started.md)
