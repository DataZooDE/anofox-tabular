# Getting Started

> Install anofox-tabular, run scalar validators and table-level checks in SQL, and pick the right module for your workload.

Most data quality and privacy work in DuckDB ends up split across fragile SQL regexes, Python
post-processing scripts, and ad-hoc checks that nobody runs twice. `anofox-tabular` brings
those operations into SQL with two complementary primitives:

- **Scalar functions** operate on one value at a time (email, phone, VAT, money, postal
  addresses, PII masking, local text embeddings and span extraction) and compose inside any
  `SELECT`, `WHERE`, or `CREATE TABLE AS`.
- **Table functions** inspect whole tables or pairs of tables (data quality checks, check
  suites, PII scans, anomaly detectors, profiling, table diffing) and return structured result
  tables that feed downstream SQL or CI gates.

Standard SQL (`anofox_tab_*` and short aliases) is the portable default and runs identically on
both DuckDB v1.5.6 and DuckDB 2.0+. On DuckDB 2.0+, you can optionally switch on the
declarative `'tabular'` SQL dialect (`SET current_dialect = 'tabular';`), which lowers to the
same underlying functions; see [TABULAR SQL dialect](tabular-sql-dialect.md).

**Use this guide to:**
- Install and load the extension in DuckDB
- Validate values with scalar functions and know which stages touch the network
- Run a data quality check, a PII scan, an anomaly score and a profile on one table
- See the optional DuckDB 2.0+ declarative syntax alongside portable standard SQL
- Route to the right module guide and architecture chapter

## Install

The extension is published in the DuckDB community repository for DuckDB v1.5.6 and DuckDB 2.0
on Linux (x64), macOS (Apple silicon / arm64) and Windows (x64). Intel macOS (x64) builds ended
in v2026.10.31.

```sql no-run
INSTALL anofox_tabular FROM community;
LOAD anofox_tabular;

-- later, to upgrade to the newest release
FORCE INSTALL anofox_tabular FROM community;
```

The community build can be older than these docs, so a function or option described here may
be missing or behave differently in your copy. Check the installed release (a date version
such as `v2026.12.23`) and upgrade if it is older than you expect:

```sql no-run
SELECT extension_version FROM duckdb_extensions() WHERE extension_name = 'anofox_tabular';
```

In the DuckDB CLI the extension prints a few `[anofox] [info]` lines when it loads. They go to
stderr. To hide them:

```sql
SET anofox_tab_trace_level = 'warn';
```

For Python, see [the Python guide](06-python.md).

## Validate single values

Scalar functions work on one value at a time, like any DuckDB function:

```sql
SELECT email_is_valid('user@example.com') AS email_ok,
       vat_is_valid('DE111111125') AS vat_ok,
       phonenumber_format('6502530000', 'US', 'INTERNATIONAL') AS phone,
       pii_mask('Call +1 650-253-0000 or mail ana@example.com', 'redact', ['EMAIL', 'PHONE']) AS masked;
```

```text
┌──────────┬─────────┬─────────────────┬──────────────────────────────┐
│ email_ok │ vat_ok  │      phone      │            masked            │
│ boolean  │ boolean │     varchar     │           varchar            │
├──────────┼─────────┼─────────────────┼──────────────────────────────┤
│ true     │ true    │ +1 650-253-0000 │ Call [PHONE] or mail [EMAIL] │
└──────────┴─────────┴─────────────────┴──────────────────────────────┘
```

`email_is_valid` defaults to `regex` mode: it runs offline in microseconds and catches format
mistakes, but a typo in the domain such as `ana@gmail.con` still passes. Switch to `dns` (or
`smtp`) when you need mail-server verification and can accept network latency; see
[Email](../api/01-email.md). The phone `region` (`'US'` above) is an ISO 3166 alpha-2 country
code (`'UK'` is accepted as `'GB'`). Passing `['EMAIL', 'PHONE']` as the third argument to
`pii_mask` restricts masking to deterministic pattern recognizers so the query stays completely
offline; omitting that third argument enables NER types (`NAME`, `ORGANIZATION`, `LOCATION`) by
default and triggers a one-time 161 MiB `bert-multi` model download unless it is already cached
or `anofox_tab_text_auto_download` is set to `false`.

Every function has a canonical `anofox_tab_` name (for example `anofox_tab_email_is_valid`) and
a short alias (`email_is_valid`). Use the canonical prefix when avoiding collisions with other
extensions; see [API conventions](../api/00-conventions.md).

## Create a small table

The rest of this guide uses one table of customer orders:

```sql
CREATE TABLE orders AS
SELECT
    i AS order_id,
    DATE '2026-01-01' + (i % 30)::INTEGER AS order_date,
    CASE WHEN i % 10 = 0 THEN NULL ELSE 'customer' || (i % 7) || '@example.com' END AS email,
    CASE WHEN i = 77 THEN 5000.0 ELSE 20.0 + (i % 13) END AS amount,
    CASE WHEN i % 25 = 0 THEN 'SSN 123-45-6789' ELSE 'ok' END AS note
FROM range(1, 201) t(i);
```

Keep `orders` as a committed regular table rather than `CREATE TEMP TABLE`: while check
functions accept `TEMP` tables, the PII, anomaly, and profiling table functions below scan
tables through a secondary DuckDB connection (see
[Table and column arguments](../api/00-conventions.md#table-and-column-arguments)).

## Check the data

The check functions return one row with a `status` of `pass` or `fail` and a message:

```sql
SELECT status, message FROM null_rate('orders', 'email', 0.05);
```

```text
┌─────────┬─────────────────────────────────────────────┐
│ status  │                   message                   │
│ varchar │                   varchar                   │
├─────────┼─────────────────────────────────────────────┤
│ fail    │ Null rate 0.1 (20/200) exceeds maximum 0.05 │
└─────────┴─────────────────────────────────────────────┘
```

Ten percent of the emails are missing, more than the 5% allowed. Check the format of the ones
that are present:

```sql
SELECT status, match_rate, message
FROM regex_match('orders', 'email', '^[^@]+@[^@]+$', 0.99);
```

```text
┌─────────┬────────────┬─────────────────────────────────────────────────────┐
│ status  │ match_rate │                       message                       │
│ varchar │   double   │                       varchar                       │
├─────────┼────────────┼─────────────────────────────────────────────────────┤
│ pass    │        1.0 │ Match rate 1.0 (180/180) is within acceptable range │
└─────────┴────────────┴─────────────────────────────────────────────────────┘
```

There are 18 checks, plus table-driven and inline-JSON suite runners (`run_checks` and
`run_checks_spec`) that evaluate many rules in one call and persist results over time; see
[Data quality checks](02-data-quality-checks.md).

## Find PII

`pii_scan_table` inspects every text-bearing column and reports which PII types appear (plus
rows with a `NULL` `pii_type` for columns where it found none, giving an auditable coverage
record). Pattern types such as `EMAIL` and `US_SSN` run deterministically offline in
microseconds; entity types (`NAME`, `ORGANIZATION`, `LOCATION`) are enabled by default and
download the local `ggml` NER model (`bert-multi`, 161 MiB) on first run unless cached. For an
offline, pattern-only scan, set `SET anofox_tab_text_auto_download = false;` or restrict
`SET anofox_pii_enabled_types = 'EMAIL,US_SSN';` first:

```sql
SELECT column_name, pii_type, match_count
FROM pii_scan_table('orders')
WHERE pii_type IS NOT NULL
ORDER BY column_name, pii_type;
```

```text
┌─────────────┬──────────┬─────────────┐
│ column_name │ pii_type │ match_count │
│   varchar   │ varchar  │    int64    │
├─────────────┼──────────┼─────────────┤
│ email       │ EMAIL    │         180 │
│ note        │ US_SSN   │           8 │
└─────────────┴──────────┴─────────────┘
```

See [PII detection and masking](04-pii.md).

## Find unusual values

Rule-based checks require you to know the threshold in advance. When you do not, Isolation Forest
scores every row by how quickly random splits isolate it, and a fixed seed makes scores
reproducible. Because Isolation Forest always flags roughly the `contamination` share of rows,
use it to rank rows for review rather than as a hard pass/fail gate (where DBSCAN or
OutlierTree fit better).

The positional arguments below are `n_trees` (`100`), `sample_size` (`256`), `contamination`
(`0.01`), `output_mode` (`'scores'` for per-row output instead of a single summary row), and
`seed` (`42`). Positional parameters cannot be passed by name; optional modifiers such as
`id_column := 'order_id'` use DuckDB's `:=` named-parameter syntax (see
[Parameters](../api/00-conventions.md#parameters)):

```sql
SELECT order_id, value AS amount, round(anomaly_score, 3) AS score
FROM isolation_forest('orders', 'amount', 100, 256, 0.01, 'scores', 42, id_column := 'order_id')
WHERE is_anomaly
ORDER BY score DESC;
```

```text
┌──────────┬────────┬────────┐
│ order_id │ amount │ score  │
│  int64   │ double │ double │
├──────────┼────────┼────────┤
│       77 │ 5000.0 │  0.931 │
└──────────┴────────┴────────┘
```

See [Anomaly detection](03-anomaly-detection.md).

## Profile the table

`profile_table` summarizes every column's storage type, null rate, cardinality, and detected
text pattern in one scan so you can pick check thresholds and spot mixed-format text columns:

```sql
SELECT column_name, column_type, null_rate, distinct_count, pattern_summary
FROM profile_table('orders')
ORDER BY column_name;
```

```text
┌─────────────┬───────────────┬───────────┬────────────────┬─────────────────┐
│ column_name │  column_type  │ null_rate │ distinct_count │ pattern_summary │
│   varchar   │    varchar    │  double   │     int64      │     varchar     │
├─────────────┼───────────────┼───────────┼────────────────┼─────────────────┤
│ amount      │ DECIMAL(21,1) │       0.0 │             14 │ NULL            │
│ email       │ VARCHAR       │       0.1 │              7 │ email           │
│ note        │ VARCHAR       │       0.0 │              2 │ mixed           │
│ order_date  │ DATE          │       0.0 │             30 │ NULL            │
│ order_id    │ BIGINT        │       0.0 │            200 │ NULL            │
└─────────────┴───────────────┴───────────┴────────────────┴─────────────────┘
```

See [Profiling](../api/10-profiling.md).

## Optional: declarative syntax on DuckDB 2.0+

Standard SQL above runs on both DuckDB v1.5.6 and DuckDB 2.0+. On DuckDB 2.0+, setting
`current_dialect = 'tabular'` adds `TABULAR`-prefixed declarative statements with zero new
reserved keywords. Here, one query drops rows with invalid or `NULL` emails (`order_id = 10`
below) and masks emails and SSNs on the surviving rows using type-scoped pattern recognizers
(offline, no NER download):

```sql
-- DuckDB 2.0+
SET current_dialect = 'tabular';

WITH clean AS (
    TABULAR CHECK ON orders (
        pos_amt: amount > 0,
        valid_email: TABULAR VALIDATE EMAIL email
    ) ON VIOLATION DROP
)
SELECT order_id, email, note
FROM (
    TABULAR MASK ON clean (
        email (EMAIL) USING partial,
        note (US_SSN) USING redact
    )
)
WHERE order_id IN (9, 10, 11, 25)
ORDER BY order_id;
```

```text
┌──────────┬───────────────────────┬──────────────┐
│ order_id │         email         │     note     │
│  int64   │        varchar        │   varchar    │
├──────────┼───────────────────────┼──────────────┤
│        9 │ c********@*******.com │ ok           │
│       11 │ c********@*******.com │ ok           │
│       25 │ c********@*******.com │ SSN [US_SSN] │
└──────────┴───────────────────────┴──────────────┘
```

Every `TABULAR` statement compiles directly to standard DuckDB SQL and `anofox_tab_*` functions
(append `SQL` after the verb, such as `TABULAR CHECK SQL ...`, to inspect the generated query).
Keep standard SQL when you need scripts to stay portable across DuckDB 1.5.6 and 2.0; see
[TABULAR SQL dialect](tabular-sql-dialect.md) for the full syntax.

## List the functions

`duckdb_functions()` lists what the extension registers. Each module has its own prefix:

```sql
SELECT DISTINCT function_name
FROM duckdb_functions()
WHERE function_name LIKE 'anofox_tab_money%'
ORDER BY function_name
LIMIT 5;
```

```text
┌───────────────────────────┐
│       function_name       │
│          varchar          │
├───────────────────────────┤
│ anofox_tab_money          │
│ anofox_tab_money_abs      │
│ anofox_tab_money_add      │
│ anofox_tab_money_amount   │
│ anofox_tab_money_currency │
└───────────────────────────┘
```

## Let Claude Code write the queries

If you use [Claude Code](https://claude.com/claude-code), install the anofox-tabular plugin. Its
skills hold the signatures, output columns and pitfalls of every function, so Claude writes
working SQL for a request such as "mask the emails and phone numbers in customers":

```text
/plugin marketplace add DataZooDE/anofox-tabular
/plugin install anofox-tabular@anofox-tabular
```

> [!NOTE]
> **Under the hood:** See [Extension Architecture](../architecture/01-extension-architecture.md)
> for how `LoadInternal` registers dual-named functions, why table functions split into
> `bind_replace` SQL rewrites versus secondary-connection C++ scans (which explains why some
> accept `TEMP` tables while others require regular tables or views), and how one codebase
> targets both DuckDB 1.5.6 and 2.0. Browse all internal chapters in the
> [Architecture Hub](../architecture/README.md).

## Next steps

- [Data quality checks](02-data-quality-checks.md): suites of checks, history, time-aware checks
- [Anomaly detection](03-anomaly-detection.md): Isolation Forest, DBSCAN, OutlierTree
- [PII detection and masking](04-pii.md): find, audit and mask personal data
- [Diffing and migration](05-diffing-and-migration.md): compare two versions of a table
- [Python](06-python.md): the `anofox` package
- [Customer master data](07-customer-master-data.md): clean email, phone, VAT, postal and money together
- [Text cleansing workflows](text-cleansing.md): local embeddings, catalogue mapping, matching, span extraction and deduplication
- [TABULAR SQL dialect (DuckDB 2.0+)](tabular-sql-dialect.md): declarative `TABULAR` syntax and SQL lowering
- [API reference](../api/00-conventions.md) and [configuration](../reference/configuration.md)
- [Network and privacy](../reference/network-and-privacy.md): what uses the network, and how to
  turn it off
