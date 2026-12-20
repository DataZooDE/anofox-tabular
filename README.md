<h1 align="center">Anofox Tabular</h1>
<p align="center"><strong>Data quality, validation, PII detection and anomaly detection for DuckDB</strong></p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-BSL%201.1-blue.svg" alt="License: BSL 1.1"></a>
  <a href="https://duckdb.org"><img src="https://img.shields.io/badge/DuckDB-1.5.6%20%7C%202.0-green.svg" alt="DuckDB 1.5.6 | 2.0"></a>
  <a href="https://pypi.org/project/anofox-tabular/"><img src="https://img.shields.io/pypi/v/anofox-tabular.svg" alt="PyPI"></a>
  <img src="https://img.shields.io/badge/modules-10-blue.svg" alt="10 modules">
  <a href="#claude-code-skills"><img src="https://img.shields.io/badge/Claude_Code-skills_plugin-8A2BE2.svg" alt="Claude Code skills plugin"></a>
</p>

Anofox Tabular is a DuckDB extension with about 100 SQL functions for checking and cleaning
tabular data. It validates emails, phone numbers, addresses, VAT numbers and money values, runs
data quality checks, finds and masks personal data, scores anomalies, diffs tables and profiles
columns. Everything runs inside DuckDB, on your tables, with SQL.

> **Using an AI assistant?** The repository is also a [Claude Code plugin](#claude-code-skills):
> six skills that give Claude the exact signatures, output columns and pitfalls of every
> function, so it writes working SQL from a request such as *"check orders for nulls and
> duplicates every night and keep the results"*. Install with
> `/plugin marketplace add DataZooDE/anofox-tabular`, then
> `/plugin install anofox-tabular@anofox-tabular`.

## Key Features

| Module | What it does | Docs |
|--------|--------------|------|
| Text embeddings | Local Granite FLOAT[768] embeddings, optional E5 FLOAT[384], cosine retrieval and verified model provisioning | [api/12-text](docs/api/12-text.md) |
| Email | Validate addresses by regex (format only: a typo like `gmail.con` passes), DNS MX lookup or SMTP handshake | [api/01-email](docs/api/01-email.md) |
| Postal | Parse and normalize addresses with libpostal (thread-safe, internally serialized); needs ~500 MB of data in `~/.duckdb/extensions/libpostal`; parts are lower-case and the country is the name as written, not an ISO code | [api/02-postal](docs/api/02-postal.md) |
| Phone | Parse, validate, format and compare phone numbers of all 245 libphonenumber regions and its non-geographic numbers (`+800`, ...), with libphonenumber's metadata (a number with an unknown region or country code is not judged: `NULL`) | [api/03-phone](docs/api/03-phone.md) |
| Money | Exact `DECIMAL(18,3)` money values, currency-safe arithmetic, formatting for 38 currencies | [api/04-money](docs/api/04-money.md) |
| VAT | Validate VAT numbers of 28 countries (27 EU member states plus GB/XI): syntax for all, check digits for 16 of them | [api/05-vat](docs/api/05-vat.md) |
| PII | Detect and mask emails, card numbers, IBANs, SSNs, dates of birth, German SV, health insurance (KVNR) and ID card numbers, names and more; scan whole tables | [api/06-pii](docs/api/06-pii.md) |
| Data quality | 18 checks including `semantic_check` via anofox-decide, a table-driven suite runner and event outputs | [api/07-data-quality](docs/api/07-data-quality.md) |
| Anomaly detection | Isolation Forest, DBSCAN and OutlierTree with explanations | [api/08-anomaly-detection](docs/api/08-anomaly-detection.md) |
| Diffing | Row-level diff of two tables on a primary key, column-level schema drift | [api/09-diffing](docs/api/09-diffing.md) |
| Profiling | Per-column statistics, semantic types (`profile_semantic_types`) with local-by-default decide, table overview, correlations | [api/10-profiling](docs/api/10-profiling.md) |

## Table of Contents

- [Installation](#installation)
- [Quick Start](#quick-start)
- [Conventions](#conventions)
- [Network and Privacy](#network-and-privacy)
- [Python](#python)
- [Claude Code Skills](#claude-code-skills)
- [Documentation](#documentation)
- [Development](#development)
- [Support and Feedback](#support-and-feedback)
- [License](#license)
- [Citation](#citation)
- [Acknowledgments](#acknowledgments)

## Installation

### Community extension

```sql
INSTALL anofox_tabular FROM community;
LOAD anofox_tabular;
```

To upgrade to the newest release:

```sql
FORCE INSTALL anofox_tabular FROM community;
```

Supported: DuckDB v1.5.6 and 2.0 on `linux_amd64`, `osx_arm64` (Apple silicon) and
`windows_amd64`. Intel Macs (`osx_amd64`) are no longer supported since v2026.10.31. Releases use
date versions such as `v2026.12.10`.

The community build can be older than these docs. Check which release you have:

```sql
SELECT extension_version FROM duckdb_extensions() WHERE extension_name = 'anofox_tabular';
```

This is the date version of the release (`v2026.12.10`). Builds for DuckDB v1.5.6 up to
v2026.10.29 report the short git commit hash of the release instead (for example `a3bc642`), as
does a build made from a checkout without the release tags. To map a hash to its release, open `https://github.com/DataZooDE/anofox-tabular/commit/<hash>`
(GitHub lists the release tags that contain the commit), or run `git tag --contains <hash>` in
a clone of the repository.

NER-based PII types (names, organizations, locations) run on the bundled ggml CPU backend,
including Linux x64, macOS arm64 and Windows x64. The postal module is unavailable on Windows.
The [NER benchmark](bench/ner/README.md#windows-and-macos) collects the same measurement
schema on all three platforms for comparison against the committed Linux references.
NER artifacts are verified against pinned SHA-256 checksums. Set `anofox_tab_text_model_base_url`
to a `file://` mirror for offline provisioning; see [NER configuration](docs/reference/configuration.md#ner).
The default Hugging Face model repository is pending publication; use the local exported artifacts
until it is available. `anofox_ner_status()` reports `backend = 'ggml'` and
`max_batch_size`, the largest successfully executed native batch in windows (at most 32).
NER shares weights across a bounded executor pool. Its total active native threads
are fixed at first load from that caller's `threads` setting and physical cores;
`SET threads=1` before first load uses one native thread. Later changes do not resize the loaded pool. Large batches can use multiple executors,
and concurrent callers can combine partial batches.

### Python

```bash
pip install anofox-tabular      # or: uv add anofox-tabular
```

The package is imported as `anofox`. See [Python](#python).

### From source

See [docs/dev/building.md](docs/dev/building.md).

## Quick Start

This runs as pasted in the DuckDB CLI after the `INSTALL` above. It creates its own data.

```sql
LOAD anofox_tabular;
SET anofox_tab_trace_level = 'warn';   -- optional: hide the [anofox] [info] trace lines

-- Validate contact data
SELECT email_is_valid('user@example.com') AS email_ok,
       vat_is_valid('DE136695976') AS vat_ok;

-- Find and mask PII in free text
SELECT pii_mask('Reach jane@corp.com, card 4111 1111 1111 1111', 'redact') AS masked;

-- A data quality check: one pass/fail row with a message
CREATE TABLE orders AS
  SELECT i AS id,
         CASE WHEN i % 50 = 0 THEN NULL ELSE i % 7 END AS customer_id,
         CASE WHEN i = 77 THEN 99999.0 ELSE 20 + i % 13 END AS amount
  FROM range(1, 501) t(i);
SELECT status, message FROM null_rate('orders', 'customer_id', 0.01);

-- Anomaly scores with Isolation Forest
-- (trees, sample size, contamination, output mode, seed)
SELECT row_id, value, round(anomaly_score, 3) AS score, is_anomaly
FROM isolation_forest('orders', 'amount', 100, 256, 0.01, 'scores', 42)
ORDER BY anomaly_score DESC
LIMIT 3;

-- Compare two versions of a table
CREATE TABLE customers_v1 AS
  FROM (VALUES (1, 'Ada', 'ada@example.com'),
               (2, 'Bob', 'bob@example.com'),
               (3, 'Cy',  'cy@example.com')) t(id, name, email);
CREATE TABLE customers_v2 AS
  FROM (VALUES (1, 'Ada', 'ada@example.com'),
               (2, 'Bob', 'robert@example.com'),
               (4, 'Dee', 'dee@example.com')) t(id, name, email);
SELECT * FROM diff_joindiff('customers_v1', 'customers_v2', 'id') ORDER BY id;
```

Expected output:

```
┌──────────┬─────────┐
│ email_ok │ vat_ok  │
├──────────┼─────────┤
│ true     │ true    │
└──────────┴─────────┘
┌───────────────────────────────────┐
│              masked               │
├───────────────────────────────────┤
│ Reach [EMAIL], card [CREDIT_CARD] │
└───────────────────────────────────┘
┌─────────┬──────────────────────────────────────────────┐
│ status  │                   message                    │
├─────────┼──────────────────────────────────────────────┤
│ fail    │ Null rate 0.02 (10/500) exceeds maximum 0.01 │
└─────────┴──────────────────────────────────────────────┘
┌────────┬─────────┬────────┬────────────┐
│ row_id │  value  │ score  │ is_anomaly │
├────────┼─────────┼────────┼────────────┤
│     77 │ 99999.0 │  0.752 │ true       │
│     25 │    32.0 │  0.557 │ false      │
│     38 │    32.0 │  0.557 │ false      │
└────────┴─────────┴────────┴────────────┘
┌───────────┬───────┬─────────┬────────────────────┬─────────────────┐
│ diff_type │  id   │  name   │       email        │ changed_columns │
├───────────┼───────┼─────────┼────────────────────┼─────────────────┤
│ changed   │     2 │ Bob     │ robert@example.com │ [email]         │
│ removed   │     3 │ NULL    │ NULL               │ NULL            │
│ added     │     4 │ Dee     │ dee@example.com    │ NULL            │
└───────────┴───────┴─────────┴────────────────────┴─────────────────┘
```

The first PII call downloads the NER model used for names, organizations and locations
(`bert-multi`, ~169 MB, for German, English and eight other languages; `anofox_tab_text_ner_model`
selects the smaller English-only `distilbert-en` instead). Run `SET anofox_tab_text_auto_download = false;` first to skip it; the pattern-based
types (email, credit card, IBAN, …) work without it, and the output above is the same.

To try the Python example scripts, see [`examples/README.md`](examples/README.md).

More: [Getting started](docs/guides/01-getting-started.md). Importing CRM data? The
[CRM import recipe](docs/guides/07-customer-master-data.md#8-recipe-check-a-crm-import-in-one-query)
checks email, phone, VAT, amounts and currencies of a text import in one query.

### Typed text matching

Use `text_match_score(a, b, kind := 'email')` for validated scalar comparison,
or fuzzy kinds such as `person_name` and `material_text` with the shared Granite
runtime. Inspect the returned status, components and evidence alongside score.
`text_match_records` compares mapped fields of paired records;
`text_match_types` previews their inferred kinds. Records require at least two
jointly usable ordinary fields. KIND compares literal trimmed NFC text, so
DECIMAL 10.00 differs from INTEGER 10. Auto column inference excludes bad input;
truncated material matching bounds Monge–Elkan to 512 code points. Material v3 normalizes seal aliases and length notation for Granite and classical measures, and applies a .10 penalty to conflicting model-code sets. See [typed matching](docs/api/12-text.md#typed-pair-matching)
for signatures, weights, constraints and examples.

Fuzzy pair matching batches each DuckDB chunk through the shared Granite pool.
The [text API](docs/api/12-text.md#typed-pair-matching) documents accepted kinds,
diagnostics and development throughput measurements.

```sql
SELECT text_match_score('alice@example.com', 'alice@EXAMPLE.COM',
                        kind := 'email') AS comparison;
```

## Conventions

Every function has a canonical name with the prefix `anofox_tab_` and a short alias, so
`vat_is_valid` and `anofox_tab_vat_is_valid` are the same function. Arguments are positional;
`id_column`, `start_date`/`end_date` and every `diff_*` parameter also accept the named form
`name := value`. `semantic_check` takes named options `min_rate`, `threshold` and `model`.
Table functions take the table name as a string, and a few of them need a regular table instead of a TEMP table and read only committed data; see
[API conventions](docs/api/00-conventions.md).

A few things that often trip people up:

- Email mode `regex`, the default, checks the format only: `claire@exemple` and `gmail.con`
  pass. Mode `dns` also looks up the domain's mail servers.
- The phone `region` argument is an ISO 3166 alpha-2 code such as `'DE'`; `'UK'` is accepted as
  `'GB'`; three-letter codes such as `'DEU'` leave the number unjudged (`NULL`). `phonenumber_region(phone, region)`
  also takes the region; pass `NULL` to use `anofox_tab_phonenumber_default_region`.
- `money_format(money, style)` and `vat_format(vat, style)` need a style: `'symbol'`, `'long'`
  or `'code'` for money, `'plain'` or `'iso'` for VAT.
- `money('1250.00', 'EUR')` with a string literal is a binder error (the `DOUBLE` and `DECIMAL`
  overloads tie), also inside `TRY()`. Cast first: `money(CAST('1250.00' AS DECIMAL(18,3)), 'EUR')`.
- Validation functions return `false` or `NULL` for bad values; `money` raises for an unknown
  currency. The table in [API conventions](docs/api/00-conventions.md#null-or-error) lists what
  each module does.

- `profile_semantic_types` needs anofox_decide for VARCHAR columns unless you pass
  `use_decide := false`. Its named options support TEMP tables and uncommitted rows;
  hosted models require explicit `allow_remote := true`.

[`text_map_to_catalogue`](docs/api/12-text.md#text_map_to_catalogue) maps messy EN/DE material
text to distinct catalogue keys with embedding cosine plus normalized-number Tversky
(weight 0.75, catalogue-only penalty 0.25) across every eligible key, without a cosine
shortlist. It keeps every input
row and reports a runner-up. For the evaluated bilingual layout, supply one joined
English ` | ` German canonical description per key; separate language rows use a
per-description maximum and are not equivalent. It uses no reranker;
`min_score := NULL` means no rejection because no calibrated threshold exists. Number
rules cover decimal commas, units and nominal sizes with documented limits.
Exact block scoring uses `anofox_tab_text_catalogue_memory` (25% of DuckDB's memory limit by default, or a size such as `'2GB'`) and spills larger workloads; see [measured runtimes](bench/text/catalogue-scale.md). With eight threads, 10k unique requests against 10k/100k development descriptions took 7.0/34.2 minutes including inference; the budget is not a total RSS cap. Disabling numbers also removes numeric token-node charges from text staging.
[Expected quality](bench/text/granite-heldout5.md): about 9 in 10 messy EN↔DE first hits, 95–99% same-language; aliases without shared words are weak (AUC ≈0.69), so review low-margin rows.

## Network and Privacy

[`text_embed(text, kind := 'passage')`](docs/api/12-text.md#text_embed) returns local,
L2-normalized embeddings. The default `granite-embedding-278m-multilingual` returns `FLOAT[768]`
with CLS pooling and no prefixes; `kind` is validated but has no effect.
`multilingual-e5-small` remains the small option (`FLOAT[384]`, query/passage prefixes). Artifacts currently require an explicit verified local/HTTPS mirror.

[`text_model_status()` and `text_download_model(model)`](docs/api/12-text.md) inspect and
explicitly provision local text models, including NER. Status inspection uses no network;
explicit downloads work with automatic downloads disabled. Text sent to NER stays local.

`anofox_ner_model`, `anofox_ner_model_base_url`, `anofox_ner_auto_download` and
`anofox_ner_cache_size` are deprecated aliases of the corresponding `anofox_tab_text_*`
settings (the model setting is `anofox_tab_text_ner_model`). Both names stay synchronized;
setting an old name warns. They will remain for at least two releases after deprecation.
`anofox_ner_device` and `anofox_ner_required` remain unchanged.

The core functions run locally and send nothing. These parts use the network:

| Feature | Network use | Opt out |
|---------|-------------|---------|
| Semantic profiling | Local by default; hosted decide models require `allow_remote := true` | `use_decide := false` runs only local validators |
| PII names, organizations, locations (NER) | Downloads verified model artifacts on first use from a pinned Hugging Face revision (~169 MB for `bert-multi`, ~66 MB for `distilbert-en`) | `SET anofox_tab_text_auto_download = false` |
| Text model provisioning | `text_download_model(model)` explicitly downloads verified model artifacts, including when auto-download is off | Use a `file://` mirror for offline provisioning; `text_model_status()` uses no network |
| Postal addresses | Downloads ~500 MB of libpostal data on first use or with `postal_load_data()` | `SET anofox_tab_postal_auto_download = false` (then only `postal_load_data()` downloads) |
| Email modes `dns` and `smtp` | DNS query; SMTP connection to the mail host | Use mode `regex` (the default) |
| Semantic checks | Hosted anofox-decide models send non-NULL column values and the question to their provider | Use `stub` or a downloaded local model such as `laya-multilingual` |
| Telemetry | Anonymous usage events to PostHog EU; on by default | `SET anofox_telemetry_enabled = false` or `DATAZOO_DISABLE_TELEMETRY=1` |

Telemetry sends the extension and DuckDB version, the platform and per-function call counts,
never your data, table names or SQL. The environment variable also stops the event sent when
the extension loads. Details: [Network and privacy](docs/reference/network-and-privacy.md) and
[TELEMETRY.md](TELEMETRY.md).

File mirrors must have an empty host or `localhost`; remote hosts and UNC paths
(including encoded leading separators) are rejected at SET and transfer time.
Query interruption also cancels waits for another connection to load or download
the same model. Downloads fail closed if curl cannot enforce the security limits.

Text model downloads honor `enable_external_access`, including `file://` mirrors.
Only HTTPS/file transfers and at most five HTTPS redirects are allowed; each transfer
is capped at 1.2× the registry size and supports query interruption. Status inspection
checks file sizes; load/download verify SHA-256. See [network and privacy](docs/reference/network-and-privacy.md).

## Python

```python
import anofox
import pandas as pd
from anofox import validate, anomaly

conn = anofox.connect()  # downloads the extension on first use

customers = pd.DataFrame({
    "id": [1, 2, 3],
    "email": ["ana@example.com", "bob(at)example.com", "carla@example.org"],
})
print(validate.email_is_valid(conn, customers, column="email"))

readings = pd.DataFrame({
    "sensor_id": range(1, 21),
    "value": [10.0 + (i % 5) for i in range(19)] + [95.0],
})
scores = anomaly.isolation_forest(
    conn, readings, "value",
    output_mode="scores", n_trees=100, sample_size=16, contamination=0.05,
    id_column="sensor_id",
)
print(scores[scores["is_anomaly"]][["sensor_id", "value"]])
```

The extension also loads into any DuckDB client (R, Node.js, Java, Go, Rust, ...) with
`INSTALL anofox_tabular FROM community`. See the [Python guide](docs/guides/06-python.md)
and [python/README.md](python/README.md).

## Claude Code Skills

The repository ships a [Claude Code](https://claude.com/claude-code) plugin. Its skills hold the
SQL surface of the extension: signatures and parameter order, output columns, settings, and the
pitfalls (TEMP tables, list versus comma-separated column arguments, network use). With the
plugin installed, Claude writes the queries for a request in plain language instead of guessing
at signatures.

Install it in any Claude Code session:

```text
/plugin marketplace add DataZooDE/anofox-tabular
/plugin install anofox-tabular@anofox-tabular
```

| Skill | Covers |
|-------|--------|
| `anofox-tabular-data-quality` | The 18 checks, `_events` outputs, `run_checks` suites with a result history, the integration contract |
| `anofox-tabular-anomaly` | Isolation Forest, DBSCAN and OutlierTree: output modes, `id_column`, explanations, gating a pipeline |
| `anofox-tabular-pii` | PII detection and masking, table scans and audits, NER and its settings |
| `anofox-tabular-text` | Embeddings, zero-shot span extraction, catalogue mapping, verified downloads and shared settings |
| `anofox-tabular-master-data` | Email, phone, VAT, postal address and money validation and standardisation |
| `anofox-tabular-diff` | `diff_joindiff`, `diff_hashdiff`, `diff_schema` and migration sign-off |
| `anofox-tabular-profiling` | `profile_table`, `profile_semantic_types`, `profile_summary`, `profile_correlations` |

The skills live in [`plugins/anofox-tabular/`](plugins/anofox-tabular/). Every SQL example in
them runs against the extension in CI (`make check-docs`), like the examples in these docs. An
on-demand `claude plugin eval` suite (`make eval-plugin`, see
[docs/dev/testing.md](docs/dev/testing.md)) checks that Claude loads the right skill for a
request and that the SQL it writes runs. To try a local change to the skills, start Claude Code
with `claude --plugin-dir ./plugins/anofox-tabular`.

## Documentation

The full map is in [docs/README.md](docs/README.md).

### Guides

| Guide | Topic |
|-------|-------|
| [Getting started](docs/guides/01-getting-started.md) | Install and run a first check, PII scan and anomaly score |
| [Data quality checks](docs/guides/02-data-quality-checks.md) | Single checks, check suites, result history |
| [Anomaly detection](docs/guides/03-anomaly-detection.md) | Score, explain and gate on outliers |
| [PII](docs/guides/04-pii.md) | Find, audit and mask personal data |
| [Diffing and migration](docs/guides/05-diffing-and-migration.md) | Compare two versions of a table |
| [Python](docs/guides/06-python.md) | The `anofox` package with DataFrames |
| [Customer master data](docs/guides/07-customer-master-data.md) | Clean emails, phones, VAT numbers and money |

### API reference

| Page | Page | Page |
|------|------|------|
| [00 Conventions](docs/api/00-conventions.md) | [04 Money](docs/api/04-money.md) | [08 Anomaly detection](docs/api/08-anomaly-detection.md) |
| [01 Email](docs/api/01-email.md) | [05 VAT](docs/api/05-vat.md) | [09 Diffing](docs/api/09-diffing.md) |
| [02 Postal](docs/api/02-postal.md) | [06 PII](docs/api/06-pii.md) | [10 Profiling](docs/api/10-profiling.md) |
| [03 Phone](docs/api/03-phone.md) | [07 Data quality](docs/api/07-data-quality.md) | [11 Integration contract](docs/api/11-integration-contract.md) |

### Reference

- [Configuration](docs/reference/configuration.md): all settings with type and default
- [Network and privacy](docs/reference/network-and-privacy.md)
- [Troubleshooting](docs/reference/troubleshooting.md)

## Development

Zero-shot EN/DE span extraction (`text_extract`, canonical `anofox_tab_text_extract`)
runs locally on GLiNER2 (`gliner2-multi-v1`, Apache-2.0, `q8_0` default weights) with
overlapping 512-token windows and Duden D2 written-unit-abbreviation period attachment;
see [Local text models](docs/api/12-text.md#text_extract),
[GLiNER2 development](docs/dev/text-extract.md), and the heldout2 results in `bench/text/`.

Build, test and architecture notes are in [docs/dev/](docs/dev/):
[building](docs/dev/building.md), [testing](docs/dev/testing.md),
[architecture](docs/dev/architecture.md), [tokenizers](docs/dev/tokenizers.md) and
[updating DuckDB](docs/dev/updating-duckdb.md).
The [Granite export and validation workflow](tools/export_text/granite/README.md) covers the
default IBM Granite embedder, pinned artifacts and validation evidence. The [Granite heldout5 floors passed](bench/text/granite-heldout5.md). The single
[GTE heldout3 gate](bench/text/gte-heldout3.md) failed EN→DE recall@1; GTE is no longer registered and its record is retained. The
[E5 workflow](tools/export_text/e5/README.md) retains the small model's frozen evidence.
Both use shared length-bucketed inference through `text_embed`.
Contributions are welcome; see [CONTRIBUTING.md](CONTRIBUTING.md).

## Support and Feedback

- Documentation: [docs/](docs/README.md)
- Issues: [GitHub Issues](https://github.com/DataZooDE/anofox-tabular/issues)
- Discussions: [GitHub Discussions](https://github.com/DataZooDE/anofox-tabular/discussions)

If `anofox_tabular` misbehaves (a profile that looks wrong, a PII match it missed, a diff that
surprises you), please [open an issue](https://github.com/DataZooDE/anofox-tabular/issues).
Results depend on real data shapes we cannot reproduce here, so a report with a small sample of
your input is the fastest path to a fix. If it saved you time, a star on the repo helps other
people find it.

The first time you load the extension in an interactive terminal each day, a small banner says
the same. It never prints when output is piped, in notebooks or in CI. Silence it with
`SET datazoo_banner = false;` or `DATAZOO_NO_BANNER=1`.

## License

Business Source License 1.1. Production use is permitted, except offering the extension to
third parties on a hosted or embedded basis. Each version converts to MPL 2.0 five years after
its first publication. See [LICENSE](LICENSE) for the full terms and
[THIRD_PARTY_NOTICE](THIRD_PARTY_NOTICE) for the licenses of the bundled libraries.

## Citation

If you use this extension in research, please cite:

```bibtex
@software{anofox_tabular,
  title  = {Anofox Tabular: Data Quality and Validation for DuckDB},
  author = {Joachim Rosskopf and DataZoo GmbH},
  year   = {2026},
  url    = {https://github.com/DataZooDE/anofox-tabular}
}
```

## Acknowledgments

Built on:

- [DuckDB](https://duckdb.org) and its extension framework
- [libpostal](https://github.com/openvenues/libpostal) for address parsing
- [anofox-ggml-adapter](https://github.com/DataZooDE/anofox-ggml-adapter), ggml and NER models from Hugging Face
  (Davlan's multilingual NER-HRL BERT and DistilBERT, an English CoNLL-2003 DistilBERT) for
  name, organization and location detection
- [c-ares](https://github.com/c-ares/c-ares) for DNS lookups, [spdlog](https://github.com/gabime/spdlog)
  for logging, [curl](https://curl.se/) and [OpenSSL](https://www.openssl.org/)
- [isotree](https://github.com/david-cortes/isotree), whose ideas (Extended IF, SCiForest,
  density scoring) shaped the Isolation Forest options
- Google's [libphonenumber](https://github.com/google/libphonenumber), the model for the phone
  module

Mixed E.164/national phone columns can resolve to phone when all sampled values
are phone-shaped and there is no conflicting structured evidence. National
values still require a suitable region to validate. Ambiguous scalar results
have NULL kind. Unresolved record fields retain unresolved_column_type evidence
and are excluded from eligibility and scoring; at least two other fields must remain.

Practice-v2 matching rules recognize explicit material lengths, dimensions,
diameters and inch fractions, plus expanded sealing materials and German names.
An attribute stated on only one side never establishes a veto. Address unit
conflicts require corroborating street, house number and postcode; bare units
and labelled apartment/floor forms are supported. Record eligibility requires
at least two usable ordinary fields; invalid-column counts remain reported.
These rule changes do not change scoring weights or approve new benchmark floors.

Company matching separates position-independent legal forms from core-name
Monge–Elkan. It uses .10 cosine + .85 core ME + .05 legal Jaccard, minus .10
per unmatched distinctive token (cap .60), clipped to [0,1]. Exact initialisms
receive core ME 1 without a token penalty. Legal conflicts are evidence, not
vetoes. Components expose core_monge_elkan, legal_jaccard, initialism,
unmatched_distinctive and distinctive_penalty. These are fixed rules, not settings.


Material-v3 limitations:

- At least one shared code suppresses the penalty; masked codes and shared grades can hide conflicts.
- Uppercase words, code spelling variants and attached units can create false conflicts.
- Seal aliases are finite (11/26 audited spellings); spelled-out names do not generally activate the strict seal veto.

See the [material limitations](docs/api/12-text.md#material-v3-limitations)
before using scores as automatic decisions.
