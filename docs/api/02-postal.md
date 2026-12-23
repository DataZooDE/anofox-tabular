# Postal Addresses

> Parse and normalize free-text postal addresses with libpostal.

**Use this page to:**
- Download the libpostal data the module needs
- Split an address string into house number, road, city, state, postcode and country
- Generate normalized variants of an address for matching

> **Data download first.** Address parsing needs the libpostal data files, about 500 MB.
> Download them once with `SELECT postal_load_data();` before you call `postal_parse_address`
> or `postal_expand_address`. If the data is missing, the first parse or expand call starts the
> same download itself, unless `anofox_tab_postal_auto_download` is `false` (see
> [Turning the automatic download off](#turning-the-automatic-download-off)). See
> [Network and privacy](../reference/network-and-privacy.md).

The module wraps [libpostal](https://github.com/openvenues/libpostal). It is compiled in only
when libpostal is found at build time. It is not available on Windows. On macOS the CI script
tries to build libpostal from source, so check your build: when the module is missing, the four
postal functions and the settings `anofox_tab_postal_data_path` and
`anofox_tab_postal_auto_download` are not registered.

```sql
SELECT count(*) > 0 AS postal_available
FROM duckdb_functions() WHERE function_name = 'anofox_tab_postal_parse_address';
```

```text
┌──────────────────┐
│ postal_available │
│     boolean      │
├──────────────────┤
│ true             │
└──────────────────┘
```

> **How this page was checked.** The examples that need the data are marked `no-run`. The
> `postal_parse_address` results in the table below are verified by
> `test/sql/anofox_postal_parse_labels.test`, which runs when `POSTAL_DATA_PATH` points to a
> downloaded data directory. Downloads from the default upstream `v1.1.0` S3 mirror verify
> pinned SHA-256 digests and extract with a sanitized environment (`--no-same-owner`), and
> `postal_parse_address` / `postal_expand_address` deduplicate identical addresses per chunk
> before acquiring the libpostal lock.

## Functions

| Function | Canonical name | Kind | Returns |
|----------|----------------|------|---------|
| [`postal_load_data`](#postal_load_data) | `anofox_tab_postal_load_data` | scalar | `BOOLEAN` |
| [`postal_status`](#postal_status) | `anofox_tab_postal_status` | table | initialization and data status |
| [`postal_parse_address`](#postal_parse_address) | `anofox_tab_postal_parse_address` | scalar | `STRUCT` of address parts |
| [`postal_expand_address`](#postal_expand_address) | `anofox_tab_postal_expand_address` | scalar | `VARCHAR[]` |

## Where the data goes

The setting `anofox_tab_postal_data_path` sets the data directory. Its default is
`~/.duckdb/extensions/libpostal`, in your home directory, next to the NER model cache, so every
working directory shares one copy. DuckDB expands `~` with its `home_directory` setting, else
the environment variable `HOME` (`USERPROFILE` on Windows); a `~` in a path you set yourself is
expanded the same way. The directory and any missing parent directories are created. Set the
path before the first postal call:

```sql no-run
-- A shared location for every user of the machine
SET anofox_tab_postal_data_path = '/opt/libpostal';
SELECT postal_load_data();
```

**Data from older versions.** In release v2026.10.25 and older the default was
`.duckdb/extensions/libpostal`, relative to the working directory of the DuckDB process, so each
new working directory downloaded the data again. While the setting is at its default and the
home directory holds no complete copy, the extension still uses a complete copy in
`.duckdb/extensions/libpostal` under the current working directory and logs once, at level
`info`, that the default is now home-based. `postal_status()` shows which directory is in use.
To stop depending on the working directory, move that directory to
`~/.duckdb/extensions/libpostal`, or set `anofox_tab_postal_data_path` to it. A directory counts
as complete when it holds `language_classifier/language_classifier.dat` and
`address_parser/address_parser_phrases.dat`.

The files come from `https://public-read-libpostal-data.s3.amazonaws.com/v1.1.0/`:
`language_classifier.tar.gz`, `libpostal_data.tar.gz` and `parser.tar.gz`.

### Turning the automatic download off

The setting `anofox_tab_postal_auto_download` (`BOOLEAN`, default `true`) controls whether the
first `postal_parse_address` or `postal_expand_address` call downloads the data when it is
missing. With `false`, such a call raises an error instead, so no query starts a 500 MB download
by surprise, for example on an offline ETL runner. `postal_load_data()` still downloads when you
call it: the explicit call is the consent. `NULL` input rows need no data and still return
`NULL`. `SET anofox_tab_postal_auto_download = NULL` is rejected.

```sql no-run
SET anofox_tab_postal_data_path = '/srv/etl/libpostal';  -- holds no data
SET anofox_tab_postal_auto_download = false;
SELECT postal_parse_address('Hauptstr. 5, 80331 München');
```

```text
IO Error: libpostal data not downloaded: anofox_tab_postal_auto_download is false and '/srv/etl/libpostal' holds no libpostal data. SET anofox_tab_postal_auto_download = true to download it on first use, or call postal_load_data() to download it now (about 500 MB), or SET anofox_tab_postal_data_path to a directory that holds the data
```

The setting applies to the whole process, like `anofox_tab_postal_data_path`.

---

## `postal_load_data`

Canonical name: `anofox_tab_postal_load_data`. Scalar function.

Downloads and unpacks the libpostal data into `anofox_tab_postal_data_path`. Returns `true`
when the data is present afterwards. If the data is already there, it does not download again.
It downloads also when `anofox_tab_postal_auto_download` is `false`; that setting only stops the
automatic download of the parse and expand functions.

```text
postal_load_data() -> BOOLEAN
```

```sql no-run
-- Downloads about 500 MB on the first call
SELECT postal_load_data();
```

---

## `postal_status`

Canonical name: `anofox_tab_postal_status`. Table function.

```text
postal_status() -> TABLE(initialized BOOLEAN, data_present BOOLEAN, data_dir VARCHAR)
```

| Column | Type | Description |
|--------|------|-------------|
| `initialized` | `BOOLEAN` | libpostal has been set up in this process |
| `data_present` | `BOOLEAN` | the data files exist in `data_dir` |
| `data_dir` | `VARCHAR` | the data directory in use |

On a fresh installation, for a user whose home directory is `/home/analyst` (the `SET` only
makes this example print the same path everywhere):

```sql
SET home_directory = '/home/analyst';
SELECT * FROM postal_status();
```

```text
┌─────────────┬──────────────┬────────────────────────────────────────────┐
│ initialized │ data_present │                  data_dir                  │
│   boolean   │   boolean    │                  varchar                   │
├─────────────┼──────────────┼────────────────────────────────────────────┤
│ false       │ false        │ /home/analyst/.duckdb/extensions/libpostal │
└─────────────┴──────────────┴────────────────────────────────────────────┘
```

---

## `postal_parse_address`

Canonical name: `anofox_tab_postal_parse_address`. Scalar function.

Splits an address into its parts. libpostal lower-cases the parts and does not return an ISO
country code (see below). A part that libpostal does not find is `NULL`.

```text
postal_parse_address(address VARCHAR) -> STRUCT(
    house_number VARCHAR,
    road         VARCHAR,
    city         VARCHAR,
    state        VARCHAR,
    postcode     VARCHAR,
    country      VARCHAR
)
```

```sql no-run
-- Needs the libpostal data (see above)
SELECT (p).house_number, (p).road, (p).city, (p).postcode
FROM (SELECT postal_parse_address('221B Baker Street, London') AS p);
-- house_number = '221b', road = 'baker street', city = 'london', postcode = NULL
```

libpostal tags every token of the address and can give the same label to more than one part.
The values of a repeated label are joined with a space, in the order libpostal returns them; no
part is dropped. libpostal labels are not always right, and the join keeps its mistakes visible
instead of hiding them. Results with the libpostal 1.1 data, from the test file
`test/sql/anofox_postal_parse_labels.test`:

| Address | `house_number` | `road` | `city` | `postcode` | `country` |
|---------|----------------|--------|--------|------------|-----------|
| `Prinsengracht 263, 1016 GV Amsterdam` | `263` | `prinsengracht gv` | `amsterdam` | `1016` | `NULL` |
| `Hauptstraße 5, 80331 München, Deutschland` | `5` | `hauptstraße` | `münchen` | `80331` | `deutschland` |
| `10 Downing Street, London SW1A 2AA, United Kingdom` | `10` | `downing street` | `london` | `sw1a 2aa` | `united kingdom` |
| `Flat 3, 12 High Street, Oxford OX1 4AA` | `12 4aa` | `high street ox1` | `oxford` | `NULL` | `NULL` |

All parts are lower-cased, also the `country`, and `country` is the name as written in the
address (`deutschland`, `united kingdom`), not an ISO code; it is `NULL` when the address names
no country. To compare with an ISO country column, map the names yourself, or keep the country
from another column of your data.

libpostal splits the Dutch postcode `1016 GV` into `postcode` `1016` and `road` `gv`, and does
not recognise the UK postcode `OX1 4AA` after `Oxford`. Writing the Dutch postcode without the
space (`1016GV`) gives `postcode` `1016gv`. Labels other than the six columns (for example
`unit` or `level`) are not returned.

A `NULL` address returns `NULL` without loading the data:

```sql
SELECT postal_parse_address(NULL) IS NULL AS is_null;
```

```text
┌─────────┐
│ is_null │
│ boolean │
├─────────┤
│ true    │
└─────────┘
```

---

## `postal_expand_address`

Canonical name: `anofox_tab_postal_expand_address`. Scalar function.

Returns normalized variants of an address, for example with abbreviations expanded. Two
addresses that share a variant probably refer to the same place.

```text
postal_expand_address(address VARCHAR) -> VARCHAR[]
```

```sql no-run
-- Needs the libpostal data (see above)
SELECT postal_expand_address('221B Baker St, London');
```

To find duplicate customers, unnest the variants and join the table with itself on them; the
guide [Clean a customer master](../guides/07-customer-master-data.md#find-duplicate-customers-by-address)
has a worked example with German addresses in two spellings.

## See also

- [Architecture: master data and parsing](../architecture/02-master-data-and-parsing.md)
- [Configuration: postal settings](../reference/configuration.md#postal)
- [Troubleshooting: libpostal data missing](../reference/troubleshooting.md#libpostal-data-missing)
- [Conventions](00-conventions.md)

Postal parsing and expansion are thread-safe: calls into libpostal are serialized internally across DuckDB worker threads. Increasing `threads` does not parallelize libpostal processing.
