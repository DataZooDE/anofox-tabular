# Clean a Customer Master

> Validate, normalize, and triage contact, tax, address, and currency fields across multi-country customer tables.

**Use this guide to:**
- Understand the three-valued validation model (`true` / `false` / `NULL`) and why routing on `valid` prevents silent gaps
- Normalize and validate email addresses, and distinguish format failures from inconclusive DNS lookups
- Parse phone numbers with per-row country hints, split off extensions, and store canonical E.164 keys
- Check EU VAT numbers stored with or without their country prefix (offline syntax + check digits)
- Construct exact `DECIMAL(18,3)` money values without letting one bad currency code abort a batch
- Find duplicate customers whose addresses are spelled differently via libpostal expansion
- Score column cleanliness and triage a raw text CRM import in a single SQL query (section 8)

Every example creates its own data. Run them in order in one DuckDB session, after
`LOAD anofox_tabular;`. On DuckDB 2.0+, the same scalar validators and parsers are also exposed as
inline `TABULAR VALIDATE` and `TABULAR PARSE` expressions; see
[TABULAR SQL dialect](tabular-sql-dialect.md).

## The validation model

Dirty master data breaks binary `valid` / `invalid` assumptions. A blank CSV cell, a SQL `NULL`,
an unreachable DNS server, and an unknown country code are four distinct failure modes that require
different operational actions. `anofox-tabular` makes those distinctions explicit:

- **Three-valued validity:** Validators return `true` (confirmed valid), `false` (confirmed bad,
  accompanied by a machine-readable `reason`), or `NULL` (missing input, or an outcome the engine
  cannot judge — such as a DNS timeout, an unsupported region `'XX'`, or an unassigned country
  code `+999`). Blank strings (`''`, `'   '`) are **not** `NULL`: they return `false` with
  `reason = 'empty'`.
- **Invariant — route on `valid`, never on `reason` alone:** `reason` is `NULL` both for a valid
  value and for a `NULL` input. Checking `reason IS NULL` silently treats missing contact data as
  clean.
- **Offline by default, explicit external boundaries:** Email `regex` mode, phone parsing
  (embedded libphonenumber metadata for 245 regions), VAT validation (28 countries, syntax plus
  check digits — no live VIES lookup), and money arithmetic make zero data-plane network calls.
  Only email `dns`/`smtp` modes touch the network, and postal parsing/expansion requires a
  one-time ~500 MB libpostal data bundle (Linux and macOS only; not compiled on Windows). For
  default extension usage telemetry at `LOAD` time and `DATAZOO_DISABLE_TELEMETRY=1`, see
  [Network & privacy](../reference/network-and-privacy.md).
- **Fail-soft validators vs. fail-fast constructors:** Validators never throw on malformed cell
  values; they raise only on invalid configuration options (such as an unknown format name).
  `money()` is the deliberate exception: an unknown currency code raises an error so dirty codes
  cannot silently distort financial sums. Wrap untrusted imports in a single `TRY(money(...))` and
  reuse the alias.

> [!NOTE]
> **Under the hood:** For the three-stage email state machine (RE2 → async `c-ares` DNS cache →
> socket SMTP deadlines), generated libphonenumber rule tables, why libpostal serializes calls
> behind a global mutex, and the 16 VAT check-digit algorithms plus `DECIMAL(18,3)` money
> representation, see [Architecture: Master Data & Parsing](../architecture/02-master-data-and-parsing.md).

## 1. The table

A customer master merged from several systems: emails with stray spaces and capitals, phone
numbers in local notation with labels, extensions and a typo, VAT numbers with and without the country prefix, and amounts with
free-text currency codes:

```sql
CREATE TABLE customers AS SELECT * FROM (VALUES
  (1, 'DE', ' Anna.Schmidt@Example.com ', 'Tel. 030 12345678 ext. 12', 'DE136695976',   1250.00, 'EUR'),
  (2, 'GB', 'tom@example.co.uk',          '07400 123456',      'GB123456782',    880.50, 'gbp'),
  (3, 'FR', 'claire@exemple',             '01 23 45 67 89',    'FR40303265045',  410.00, ' EUR'),
  (4, 'CH', 'luca@example.ch',            '044 668 18 0O',     NULL,             99.90, 'CHF'),
  (5, 'NL', 'not-an-email',               '020 123 4567',      'NL004495445B01', 310.00, 'EURO'),
  (6, 'AT', 'eva@example.at',             '+43 1 58800',       'ATU13585627',    720.00, 'EUR')
) t(id, country, email, phone, vat, amount, currency);
```

## 2. Emails

`email_validate` ignores the spaces around an address, so validate the column as it is; store
the trimmed, lower-cased form. `email_validate` returns the stage that decided and a `reason`
when the address fails:

```sql
SELECT id,
       lower(trim(email)) AS email_clean,
       (email_validate(email, 'regex')).valid AS valid,
       (email_validate(email, 'regex')).reason AS reason
FROM customers
ORDER BY id;
```

```text
┌───────┬──────────────────────────┬─────────┬────────────────┐
│  id   │       email_clean        │  valid  │     reason     │
│ int32 │         varchar          │ boolean │    varchar     │
├───────┼──────────────────────────┼─────────┼────────────────┤
│     1 │ anna.schmidt@example.com │ true    │ NULL           │
│     2 │ tom@example.co.uk        │ true    │ NULL           │
│     3 │ claire@exemple           │ true    │ NULL           │
│     4 │ luca@example.ch          │ true    │ NULL           │
│     5 │ not-an-email             │ false   │ invalid_format │
│     6 │ eva@example.at           │ true    │ NULL           │
└───────┴──────────────────────────┴─────────┴────────────────┘
```

The `regex` mode checks the format only, so `claire@exemple` passes although its domain has no
top-level domain. The `dns` mode also looks up the domain's mail servers, which catches such
addresses and typos like `gmail.con`. It needs network access and caches one result
per domain:

```sql no-run
SELECT id, (email_validate(email, 'dns')).valid,
       (email_validate(email, 'dns')).reason
FROM customers;
```

When a lookup cannot finish (a timeout, an unreachable DNS server), `valid` is `NULL` rather than
`false`, and `reason` says what happened (`dns_timeout`, `dns_server_unreachable`): the address is
not known to be bad. Section 6 shows how to score such rows.

See [Email](../api/01-email.md) for all reason codes.

## 3. Phone numbers

Pass each customer's country as the region, so local numbers like `030 12345678` are read
correctly. The region is an ISO 3166 alpha-2 code (`'DE'`, `'GB'`; `'UK'` is accepted as `'GB'`).
The phone module carries libphonenumber's metadata for every country. A country code it does not
know (`'XX'` as the region, `+999`) leaves the number unjudged: `valid` is `NULL` with the reason
`unsupported_region` or `unsupported_country_code`. A leading label such as `Tel.` is dropped
and a trailing extension (`ext. 12`, `x12`, `Durchwahl 12`) is returned in `extension` instead
of being read as part of the number. Any other letter makes a number invalid: the Swiss number
has a letter `O` typed for a zero. `reason` says why a number is rejected:

```sql
SELECT id, country,
       (phonenumber_parse(phone, country)).valid AS valid,
       (phonenumber_parse(phone, country)).reason AS reason,
       (phonenumber_parse(phone, country)).extension AS ext,
       phonenumber_format(phone, country, 'E164') AS e164,
       phonenumber_format(phone, country, 'INTERNATIONAL') AS international
FROM customers
ORDER BY id;
```

```text
┌───────┬─────────┬─────────┬──────────────────────────┬─────────┬───────────────┬───────────────────┐
│  id   │ country │  valid  │       reason       │   ext   │     e164      │   international   │
│ int32 │ varchar │ boolean │      varchar       │ varchar │    varchar    │      varchar      │
├───────┼─────────┼─────────┼────────────────────┼─────────┼───────────────┼───────────────────┤
│     1 │ DE      │ true    │ NULL               │ 12      │ +493012345678 │ +49 30 12345678   │
│     2 │ GB      │ true    │ NULL               │ NULL    │ +447400123456 │ +44 7400 123456   │
│     3 │ FR      │ true    │ NULL               │ NULL    │ +33123456789  │ +33 1 23 45 67 89 │
│     4 │ CH      │ false   │ invalid_characters │ NULL    │ NULL          │ NULL              │
│     5 │ NL      │ true    │ NULL               │ NULL    │ +31201234567  │ +31 20 123 4567   │
│     6 │ AT      │ true    │ NULL               │ NULL    │ +43158800     │ +43 1 58800       │
└───────┴─────────┴─────────┴────────────────────┴─────────┴───────────────┴───────────────────┘
```

Store the `E164` form; it is unique per number and the other formats can be derived from it.
`phonenumber_format` returns `NULL` for every number that `phonenumber_is_valid` rejects, also
for numbers of a possible length outside an assigned range, so the stored column holds only valid
numbers and `reason` explains the gaps. See [Phone numbers](../api/03-phone.md).

Without a region (a `NULL` country), a local number is read in the default region, `US` unless
`anofox_tab_phonenumber_default_region` is set. It then fails with reason `region_missing`, and
the `region` field shows the region it was read in, so a missing country column is not mistaken
for a bad number:

```sql
SELECT (phonenumber_parse('030 12345678', NULL)).region AS region,
       (phonenumber_parse('030 12345678', NULL)).reason AS reason;
```

```text
┌─────────┬────────────────┐
│ region  │     reason     │
│ varchar │    varchar     │
├─────────┼────────────────┤
│ US      │ region_missing │
└─────────┴────────────────┘
```

## 4. VAT numbers

The VAT functions expect the country prefix. Add it where it is missing, then validate:

```sql
SELECT id, vat,
       vat_normalize(CASE WHEN regexp_matches(vat, '^[A-Za-z]{2}') THEN vat ELSE country || vat END) AS vat_clean,
       vat_is_valid(CASE WHEN regexp_matches(vat, '^[A-Za-z]{2}') THEN vat ELSE country || vat END) AS valid
FROM customers
WHERE vat IS NOT NULL
ORDER BY id;
```

```text
┌───────┬────────────────┬────────────────┬─────────┐
│  id   │      vat       │   vat_clean    │  valid  │
│ int32 │    varchar     │    varchar     │ boolean │
├───────┼────────────────┼────────────────┼─────────┤
│     1 │ DE136695976    │ DE136695976    │ true    │
│     2 │ GB123456782    │ GB123456782    │ true    │
│     3 │ FR40303265045  │ FR40303265045  │ true    │
│     5 │ NL004495445B01 │ NL004495445B01 │ true    │
│     6 │ ATU13585627    │ ATU13585627    │ true    │
└───────┴────────────────┴────────────────┴─────────┘
```

`vat_is_valid` checks the format of every country and the check digits of most of them; it does
not ask VIES whether the number is registered. When a number fails, `vat_validate` says why:

```sql
SELECT v AS vat, (vat_validate(v)).reason AS reason
FROM (VALUES ('DE136695977'), ('DE13669597'), ('136695976'), ('UK123456789')) t(v);
```

```text
┌─────────────┬─────────────────────┐
│     vat     │       reason        │
│   varchar   │       varchar       │
├─────────────┼─────────────────────┤
│ DE136695977 │ checksum_mismatch   │
│ DE13669597  │ invalid_format      │
│ 136695976   │ missing_prefix      │
│ UK123456789 │ unsupported_country │
└─────────────┴─────────────────────┘
```

See [VAT](../api/05-vat.md).

## 5. Money

`money` raises an error for a currency code it does not know, which would stop the whole query.
Find those codes first with `is_valid_currency`, which returns `false` instead of raising, or
wrap `money` in `TRY()` to get `NULL` for those rows; surrounding spaces and lower case are
accepted by both:

```sql
SELECT id, currency,
       is_valid_currency(currency) AS known_code,
       TRY(money(amount, currency)) AS amount_money,
       TRY(money(amount, currency)) IS NULL AS needs_review
FROM customers
ORDER BY id;
```

```text
┌───────┬──────────┬────────────┬────────────────────────────────────────────────┬──────────────┐
│  id   │ currency │ known_code │                  amount_money                  │ needs_review │
│ int32 │ varchar  │  boolean   │ struct(amount decimal(18,3), currency varchar) │   boolean    │
├───────┼──────────┼────────────┼────────────────────────────────────────────────┼──────────────┤
│     1 │ EUR      │ true       │ {'amount': 1250.000, 'currency': EUR}          │ false        │
│     2 │ gbp      │ true       │ {'amount': 880.500, 'currency': GBP}           │ false        │
│     3 │  EUR     │ true       │ {'amount': 410.000, 'currency': EUR}           │ false        │
│     4 │ CHF      │ true       │ {'amount': 99.900, 'currency': CHF}            │ false        │
│     5 │ EURO     │ false      │ NULL                                           │ true         │
│     6 │ EUR      │ true       │ {'amount': 720.000, 'currency': EUR}           │ false        │
└───────┴──────────┴────────────┴────────────────────────────────────────────────┴──────────────┘
```

When the amount is a string, for example from a CSV file read as text, cast it to
`DECIMAL(18,3)` first. `money('1250.00', 'EUR')` is a binder error, because a string literal
fits both the `DOUBLE` and the `DECIMAL` variant of `money`, and `TRY()` does not catch binder
errors:

```sql
SELECT TRY(money(CAST('1250.00' AS DECIMAL(18,3)), 'EUR')) AS amount_money;
```

```text
┌────────────────────────────────────────────────┐
│                  amount_money                  │
│ struct(amount decimal(18,3), currency varchar) │
├────────────────────────────────────────────────┤
│ {'amount': 1250.000, 'currency': EUR}          │
└────────────────────────────────────────────────┘
```

See [Money](../api/04-money.md) for the supported currencies. `sum()` does not take money
values; to total the amounts per currency, group by `money_currency(amount)` and sum
`money_amount(amount)`, see [Totals per currency](../api/04-money.md#totals-per-currency).

## 6. Score the table

[`compliance`](../api/07-data-quality.md#compliance) gives the share of rows for which an
expression holds. One row per column shows where the cleanup effort goes:

```sql
SELECT 'email' AS field, round(compliance_rate, 3) AS compliance_rate
FROM compliance('customers', '(email_validate(email, ''regex'')).valid')
UNION ALL
SELECT 'phone', round(compliance_rate, 3)
FROM compliance('customers', 'phonenumber_is_valid(phone, country)')
UNION ALL
SELECT 'currency', round(compliance_rate, 3)
FROM compliance('customers', 'TRY(money(amount, currency)) IS NOT NULL')
ORDER BY field;
```

```text
┌──────────┬─────────────────┐
│  field   │ compliance_rate │
│ varchar  │     double      │
├──────────┼─────────────────┤
│ currency │           0.833 │
│ email    │           0.833 │
│ phone    │           0.833 │
└──────────┴─────────────────┘
```

`compliance` counts a row whose expression is `NULL` as not compliant. That matters for checks
that can end without an answer, such as `email_is_valid(email, 'dns')`, which is `NULL` when the
DNS lookup timed out. Choose what an unknown result counts as in the expression itself:

```sql no-run
-- Uses the network. Unknown outcomes count against the score (strict) ...
SELECT round(compliance_rate, 3)
FROM compliance('customers', 'email_is_valid(email, ''dns'')');
-- ... or are given the benefit of the doubt
SELECT round(compliance_rate, 3)
FROM compliance('customers', 'coalesce(email_is_valid(email, ''dns''), true)');
```

To leave them out of the score entirely, score a view of the rows with a known result, e.g.
`CREATE VIEW checked AS SELECT * FROM customers WHERE email_is_valid(email, 'dns') IS NOT NULL`,
and run `compliance('checked', ...)`. Re-check the excluded rows later.

## 7. Addresses

`postal_parse_address` splits an isolated address string into structured components using
libpostal. Two operational trade-offs apply before turning it on in a pipeline: it is **not
built on Windows**, and libpostal loads roughly ~3 GB of resident memory on first initialization
while serializing concurrent calls behind an internal mutex (so increasing DuckDB `threads` does
not parallelize postal parsing).

> **About 500 MB download.** If the data is missing, the first `postal_parse_address` call
> downloads it, inside your query, and the query waits for it. Download it on purpose first,
> once per machine; it goes to `~/.duckdb/extensions/libpostal` (set
> `anofox_tab_postal_data_path` before the first postal call to choose another directory):
>
> ```sql no-run
> SELECT postal_load_data();
> SELECT data_present, data_dir FROM postal_status();
> ```
>
> `SET anofox_tab_postal_auto_download = false` makes a postal call without the data raise an
> error instead of downloading; `postal_load_data()` still downloads.

```sql no-run
SELECT postal_parse_address('Hauptstraße 5, 80331 München, Deutschland');
-- {'house_number': 5, 'road': hauptstraße, 'city': münchen, 'state': NULL,
--  'postcode': 80331, 'country': deutschland}
```

The parts are lower-cased, and `country` is the country name as written in the address
(`deutschland`), not an ISO code; it is `NULL` when the address has no country. Keep the
`country` column of the table as the ISO code, and store the parsed parts next to the original
address rather than replacing it.

### Find duplicate customers by address

The same customer is often entered twice with the address spelled differently: an abbreviation
(`Hauptstr.`), `ß` or `ü` written as `ss` and `ue`, a missing comma. `postal_expand_address`
returns the normalized variants of an address, lower-cased with abbreviations expanded and
umlauts transliterated:

```sql no-run
SELECT address, postal_expand_address(address) AS variants
FROM (VALUES ('Hauptstr. 5, 80331 München'), ('Hauptstraße 5 80331 Muenchen')) t(address);
```

```text
┌──────────────────────────────┬──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│           address            │                                                           variants                                                           │
│           varchar            │                                                          varchar[]                                                           │
├──────────────────────────────┼──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┤
│ Hauptstr. 5, 80331 München   │ [hauptstrasse 5 80331 muenchen, haupt strasse 5 80331 muenchen, hauptstrasse 5 80331 munchen, haupt strasse 5 80331 munchen] │
│ Hauptstraße 5 80331 Muenchen │ [hauptstrasse 5 80331 muenchen, haupt strasse 5 80331 muenchen]                                                              │
└──────────────────────────────┴──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

Two addresses that share a variant are likely the same place. Unnest the variants and join the
table with itself on them; `a.customer_id < b.customer_id` reports each pair once:

```sql no-run
CREATE TABLE crm_customers AS SELECT * FROM (VALUES
    (1001, 'Bäckerei Huber GmbH', 'Hauptstr. 5, 80331 München'),
    (1002, 'Baeckerei Huber',     'Hauptstraße 5 80331 Muenchen'),
    (1003, 'Huber Immobilien KG', 'Hauptstraße 7, 80331 München'),
    (1004, 'Schreinerei Wagner',  'Lindenallee 12, 50968 Köln'),
    (1005, 'Wagner Schreinerei',  'Lindenallee 12, 50968 Koeln')
) t(customer_id, name, address);

WITH variants AS (
    SELECT customer_id, unnest(postal_expand_address(address)) AS variant
    FROM crm_customers
),
pairs AS (
    SELECT DISTINCT a.customer_id AS customer_id, b.customer_id AS possible_duplicate
    FROM variants a
    JOIN variants b ON a.variant = b.variant AND a.customer_id < b.customer_id
)
SELECT p.customer_id, c1.address, p.possible_duplicate, c2.address AS duplicate_address
FROM pairs p
JOIN crm_customers c1 ON c1.customer_id = p.customer_id
JOIN crm_customers c2 ON c2.customer_id = p.possible_duplicate
ORDER BY p.customer_id;
```

```text
┌─────────────┬────────────────────────────┬────────────────────┬──────────────────────────────┐
│ customer_id │          address           │ possible_duplicate │      duplicate_address       │
│    int32    │          varchar           │       int32        │           varchar            │
├─────────────┼────────────────────────────┼────────────────────┼──────────────────────────────┤
│        1001 │ Hauptstr. 5, 80331 München │               1002 │ Hauptstraße 5 80331 Muenchen │
│        1004 │ Lindenallee 12, 50968 Köln │               1005 │ Lindenallee 12, 50968 Koeln  │
└─────────────┴────────────────────────────┴────────────────────┴──────────────────────────────┘
```

Customer 1003 at house number 7 is not matched. A shared address is a candidate for review,
not proof: two companies can share a building, so compare the names as well before merging.
The examples need the libpostal data, so they are marked `no-run`; the output above is from a
run with the data in the default directory.

See [Postal addresses](../api/02-postal.md).

## 8. Recipe: check a CRM import in one query

A CRM export usually arrives as text: every column `VARCHAR`, amounts in the format of the
exporting system, a country column that is sometimes empty, contact fields that were never
filled in. One query gives each row the reason why a field fails and a route, so the import can
load the clean rows, send the failing ones to review and ask for the missing ones:

```sql
CREATE TABLE crm_import AS SELECT * FROM (VALUES
  ('C-1001', 'DE', ' Jana.Koch@Example.de ', '030 1234567',     'DE 136 695 976', '1250.00', 'EUR'),
  ('C-1002', 'GB', 'tom@example.co.uk',      '07400 123456',    'GB123456782',    '880.50',  'gbp'),
  ('C-1003', NULL, 'info@example.fr',        '01 23 45 67 89',  'FR40303265045',  '410',     'EUR'),
  ('C-1004', 'AT', 'eva@@example.at',        '01 5321234',      'ATU13585626',    '99.90',   'EURO'),
  ('C-1005', 'NL', 'piet@example.nl',        '+31 20 123 4567', '004495445B01',   '1.250,00', 'EUR'),
  ('C-1006', 'DE', NULL,                     NULL,              NULL,             '75.00',   'EUR'),
  ('C-1007', 'DE', '',                       '   ',             '',               '320,00',  'EUR')
) t(customer_ref, country, email, phone, vat_id, amount, currency);

WITH checked AS (
  SELECT customer_ref, amount,
         email_validate(email) AS e,
         phonenumber_parse(phone, country) AS p,
         phonenumber_format(phone, country, 'E164') AS phone_e164,
         vat_validate(vat_id) AS v,
         -- German '1.250,00' / '320,00' to '1250.00' / '320.00'; other values as they are
         TRY(money(TRY_CAST(CASE WHEN regexp_full_match(amount, '\d{1,3}(\.\d{3})*,\d+|\d+,\d+')
                                 THEN replace(replace(amount, '.', ''), ',', '.')
                                 ELSE amount END AS DECIMAL(18, 2)), currency)) AS amount_money
  FROM crm_import
)
SELECT customer_ref,
       e.reason AS email_reason,
       phone_e164,
       p.reason AS phone_reason,
       v.reason AS vat_reason,
       amount_money,
       CASE WHEN e.valid IS NULL OR (p.valid IS NULL AND p.reason IS NULL) OR v.valid IS NULL OR amount IS NULL
                 OR 'empty' IN (e.reason, p.reason, v.reason) THEN 'missing'
            WHEN e.valid AND p.valid AND v.valid AND amount_money IS NOT NULL THEN 'clean'
            ELSE 'review' END AS route
FROM checked
ORDER BY customer_ref;
```

```text
┌──────────────┬────────────────┬───────────────┬────────────────────┬───────────────────┬────────────────────────────────────────────────┬─────────┐
│ customer_ref │  email_reason  │  phone_e164   │  phone_reason  │    vat_reason     │                  amount_money                  │  route  │
│   varchar    │    varchar     │    varchar    │    varchar     │      varchar      │ struct(amount decimal(18,3), currency varchar) │ varchar │
├──────────────┼────────────────┼───────────────┼────────────────┼───────────────────┼────────────────────────────────────────────────┼─────────┤
│ C-1001       │ NULL           │ +49301234567  │ NULL           │ NULL              │ {'amount': 1250.000, 'currency': EUR}          │ clean   │
│ C-1002       │ NULL           │ +447400123456 │ NULL           │ NULL              │ {'amount': 880.500, 'currency': GBP}           │ clean   │
│ C-1003       │ NULL           │ NULL          │ region_missing │ NULL              │ {'amount': 410.000, 'currency': EUR}           │ review  │
│ C-1004       │ invalid_format │ +4315321234   │ NULL           │ checksum_mismatch │ NULL                                           │ review  │
│ C-1005       │ NULL           │ +31201234567  │ NULL           │ missing_prefix    │ {'amount': 1250.000, 'currency': EUR}          │ review  │
│ C-1006       │ NULL           │ NULL          │ NULL           │ NULL              │ {'amount': 75.000, 'currency': EUR}            │ missing │
│ C-1007       │ empty          │ NULL          │ empty          │ empty             │ {'amount': 320.000, 'currency': EUR}           │ missing │
└──────────────┴────────────────┴───────────────┴────────────────┴───────────────────┴────────────────────────────────────────────────┴─────────┘
```

How each field is checked, and how the route is chosen:

- **Route on `valid`, not on `reason` alone**: `reason` is `NULL` for a valid value and also for
  a `NULL` input, so a row without email, phone or VAT number (`C-1006`) would look clean.
  `valid` tells the two apart: `true` for a valid value, `false` with a `reason` for an invalid
  one, `NULL` when there was nothing to check. A blank value (an empty quoted CSV cell, or only
  spaces) is no `NULL`: it is `valid = false` with the reason `empty` (`C-1007`). The query
  routes both `valid IS NULL` and the reason `empty` to `missing`; in
  `dns` or `smtp` mode an email's `valid` is also `NULL` when a lookup cannot finish, so such a
  row is re-checked later rather than loaded.
- **Email**: `(email_validate(email)).reason` is `NULL` for a valid address and names the rule
  otherwise. The query uses the default `regex` mode. With network access,
  `email_validate(email, 'dns')` also catches domains without mail servers; its `valid` is
  `NULL` when a lookup cannot finish, see [section 2](#2-emails).
- **Phone**: the per-row `country` column is the region. A row whose country is `NULL` falls
  back to `anofox_tab_phonenumber_default_region` (`US` unless set), and a local number then
  fails with `region_missing` (`C-1003`), which tells a missing country from a bad number. A
  number the module cannot judge, with an unknown country code (`'XX'`, `+999`), has `valid`
  `NULL` and the reason `unsupported_region` or `unsupported_country_code`; the query sends it
  to `review` (`p.valid IS NULL AND p.reason IS NULL` is only a missing phone).
- **VAT**: `(vat_validate(vat_id)).reason` says why a number fails: `checksum_mismatch`,
  `invalid_format`, `missing_prefix` (`C-1005`, add the country as in [section 4](#4-vat-numbers))
  or `unsupported_country`.
- **Money**: cast the text amount to a `DECIMAL` with `TRY_CAST`, so an amount in a format it
  cannot read becomes `NULL` instead of failing the query, and wrap `money` in `TRY()` for
  unknown currency codes (`EURO`, `C-1004`). Do not pass the text itself:
  `money('1250.00', 'EUR')` is a binder error (a string fits both the `DOUBLE` and the
  `DECIMAL` variant), and `TRY()` cannot catch binder errors.
- **German amounts**: the query rewrites only the values written the German way (`1.250,00`,
  `C-1005`; `320,00`, `C-1007`) and casts all others as they are, see
  [German amounts in a mixed column](#german-amounts-in-a-mixed-column).
- **Addresses**: set the libpostal data directory before the first postal call of the process
  and check that the data is there before an import parses addresses (no network needed once
  the data is present):

  ```sql no-run
  SET anofox_tab_postal_data_path = '/srv/libpostal';
  SELECT data_present, data_dir FROM postal_status();
  ```

### German amounts in a mixed column

An amount column exported from several systems mixes `1250.00` and `1.250,00`. Rewrite only
the values that are written the German way (a decimal comma, optionally `.` as thousands
separator: `1.250,00`, `320,00`) and cast all others as they are. Removing every `.` and turning
every `,` into `.` is wrong on a mixed column: it turns `1250.00` into `125000.00` and
`1,250.00` into `1.25` without an error:

```sql
SELECT amount,
       TRY_CAST(replace(replace(amount, '.', ''), ',', '.') AS DECIMAL(18, 2)) AS replace_all,
       TRY_CAST(CASE WHEN regexp_full_match(amount, '\d{1,3}(\.\d{3})*,\d+|\d+,\d+')
                     THEN replace(replace(amount, '.', ''), ',', '.')
                     ELSE amount END AS DECIMAL(18, 2)) AS safe
FROM (VALUES ('1250.00'), ('1.250,00'), ('320,00'), ('410'), ('1,250.00')) t(amount);
```

```text
┌──────────┬───────────────┬───────────────┐
│  amount  │  replace_all  │     safe      │
│ varchar  │ decimal(18,2) │ decimal(18,2) │
├──────────┼───────────────┼───────────────┤
│ 1250.00  │     125000.00 │       1250.00 │
│ 1.250,00 │       1250.00 │       1250.00 │
│ 320,00   │        320.00 │        320.00 │
│ 410      │        410.00 │        410.00 │
│ 1,250.00 │          1.25 │          NULL │
└──────────┴───────────────┴───────────────┘
```

The safe recipe leaves `1,250.00` (an English thousands separator) `NULL`, so the row goes to
review instead of being loaded with a wrong amount.

## Next steps

- [Guide: PII](04-pii.md), to find and mask the personal data in the same table
- [Guide: Data quality checks](02-data-quality-checks.md), to run these checks on every load
- [Guide: Text cleansing workflows](text-cleansing.md), to deduplicate supplier and customer records across free-text fields
- [Guide: TABULAR SQL dialect](tabular-sql-dialect.md), for inline `TABULAR VALIDATE` and `TABULAR PARSE` syntax on DuckDB 2.0+
- [Conventions: errors and `TRY()`](../api/00-conventions.md)
- [Architecture: Master Data & Parsing](../architecture/02-master-data-and-parsing.md), for the underlying C++ parsing, caching, and checksum engines
