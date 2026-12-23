# PII Detection and Masking

> Find, validate and mask personal data such as emails, card numbers, IBANs, dates of birth,
> German social insurance and ID card numbers, and names in text.

**Use this page to:**
- Detect PII in a text value and get its type, position and confidence
- Mask PII with a redact, partial, asterisk or hash strategy
- Scan whole tables for PII columns and audit single rows
- Check card numbers, IBANs, SSNs and other identifiers by checksum
- Check whether the NER model for names, organizations and locations is available

Pattern-based detection runs locally. Detection of `NAME`, `ORGANIZATION`, `LOCATION` and `MISC`
uses a NER model that is downloaded from Hugging Face on first use (see [NER model](#ner-model)
and [Network and privacy](../reference/network-and-privacy.md)).

## Functions

| Function | Canonical name | Kind | Returns |
|----------|----------------|------|---------|
| [`pii_detect`](#pii_detect) | `anofox_tab_pii_detect` | scalar | list of matches |
| [`pii_detect_batch`](#pii_detect_batch) | `anofox_tab_pii_detect_batch` | scalar | one list of matches per list element |
| [`pii_detect_emails`](#type-specific-detection) | `anofox_tab_pii_detect_emails` | scalar | `EMAIL` matches |
| [`pii_detect_phones`](#type-specific-detection) | `anofox_tab_pii_detect_phones` | scalar | `PHONE` matches |
| [`pii_detect_credit_cards`](#type-specific-detection) | `anofox_tab_pii_detect_credit_cards` | scalar | `CREDIT_CARD` matches |
| [`pii_detect_ssns`](#type-specific-detection) | `anofox_tab_pii_detect_ssns` | scalar | `US_SSN` matches |
| [`pii_detect_ibans`](#type-specific-detection) | `anofox_tab_pii_detect_ibans` | scalar | `IBAN` matches |
| [`pii_detect_names`](#type-specific-detection) | `anofox_tab_pii_detect_names` | scalar | `NAME` matches |
| [`pii_mask`](#pii_mask) | `anofox_tab_pii_mask` | scalar | text with all PII masked |
| [`pii_mask_column`](#pii_mask_column) | `anofox_tab_pii_mask_column` | scalar | text with one PII type masked |
| [`pii_mask_value`](#pii_mask_value) | `anofox_tab_pii_mask_value` | scalar | the whole value masked as one PII type, without detection |
| [`pii_redact_column`](#pii_redact_column) | `anofox_tab_pii_redact_column` | scalar | text with all PII masked |
| [`pii_contains`](#pii_contains) | `anofox_tab_pii_contains` | scalar | `BOOLEAN` |
| [`pii_count`](#pii_count) | `anofox_tab_pii_count` | scalar | `BIGINT` |
| [`pii_is_valid_ssn`](#validation-functions) | `anofox_tab_pii_is_valid_ssn` | scalar | `BOOLEAN` |
| [`pii_is_valid_iban`](#validation-functions) | `anofox_tab_pii_is_valid_iban` | scalar | `BOOLEAN` |
| [`pii_is_valid_credit_card`](#validation-functions) | `anofox_tab_pii_is_valid_credit_card` | scalar | `BOOLEAN` |
| [`pii_is_valid_nino`](#validation-functions) | `anofox_tab_pii_is_valid_nino` | scalar | `BOOLEAN` |
| [`pii_is_valid_de_tax_id`](#validation-functions) | `anofox_tab_pii_is_valid_de_tax_id` | scalar | `BOOLEAN` |
| [`pii_is_valid_crypto_address`](#validation-functions) | `anofox_tab_pii_is_valid_crypto_address` | scalar | `BOOLEAN` |
| [`pii_scan_table`](#pii_scan_table) | `anofox_tab_pii_scan_table` | table | one row per column and PII type, plus one per column without a match |
| [`pii_scan_query`](#pii_scan_query) | `anofox_tab_pii_scan_query` | table | same scan over a subquery `TABLE` argument |
| [`pii_audit_table`](#pii_audit_table) | `anofox_tab_pii_audit_table` | table | one row per match |
| [`pii_audit_query`](#pii_audit_query) | `anofox_tab_pii_audit_query` | table | same audit over a subquery `TABLE` argument |
| [`pii_status`](#pii_status) | `anofox_tab_pii_status` | table | the registered recognizers |
| [`pii_config`](#pii_config) | `anofox_tab_pii_config` | table | the current PII settings |
| [`anofox_ner_status`](#anofox_ner_status) | `anofox_ner_status` (no alias) | table | the state of the NER model |

## PII types

`pii_status()` lists the types. Detection uses patterns plus a checksum where one exists. The four
NER types need the NER model.

| Type | Detects | Method |
|------|---------|--------|
| `EMAIL` | Email addresses, also with non-ASCII letters (`jörg.k@müller-gmbh.de`); a local part of at most 64 characters and domain labels of at most 63. The local part ends at `/`, `?`, `#`, `&`, `=` and `:`, so an address in a URL query or path or after `mailto:` is matched as the bare address (`max@web.de` in `https://shop.example.com/unsubscribe?email=max@web.de&id=7`) | pattern |
| `PHONE` | International numbers with a `+` or `00` prefix (`+49 (0) 221 4711-0`, `0049 171 1234567`, `0049(0)171-2345678`), national numbers with an area code and a space, dash or slash, also with spaces around the slash (`0171 1234567`, `089/12345678`, `0171 / 2345678`, `(089) 123 456 78`) and US numbers: `(555) 123-4567`, with dashes only (`212-555-0123`, `1-212-555-0123`) and with the country code `1` before the area code (`1 (212) 555-0123`), the leading `1` being part of the match. A dashed US number needs an area code and exchange that start with 2 to 9, as every US number does, so dates (`2026-10-31`), ZIP+4 codes (`10001-1234`), SSNs (`123-45-6789`, a `US_SSN`) and invoice numbers (`INV-2026-0042`) are no `PHONE`; 7 to 15 digits. A compact `00` number (`00491712345678`) is matched only when the [phone module](03-phone.md) finds its digits a possible length for the country of its code, so most order and account numbers that start with `00` stay unmatched; one that happens to fit a country's lengths (`0012345678` reads as the local US number `+1 234 5678`) is masked, as masking errs on the side of masking. A compact national number without separators (`01701234567`) is matched only right after a phone keyword (`Tel`, `Tel.`, `Telefon`, `Telefonnummer`, `Mobil`, `Handy`, `Fon`, `Fax`, `phone`, `mobile`, `cell`, optionally followed by `:` or `-Nr.`), because order and claim numbers have the same shape. A number starts and ends at the text boundary or at any character that is no letter, digit or `+`, so numbers in JSON values (`"phone":"+49 171 2345678"`), CSV fields, HTML cells (`<td>+49 30 1234567</td>`), `tel=+49...` and `Tel.+49...` are found. A number joined by a dash to letters or digits (`INC-0221-4711`, the groups of a UUID), or following a digit and a space, `/` or `.` (the groups of an IBAN), is part of a longer token and not matched | pattern |
| `CREDIT_CARD` | Card numbers of Visa, Mastercard (51-55, 2221-2720), American Express, Discover, Maestro, JCB, Diners Club and UnionPay: 13 to 19 digits, compact or in groups joined by one space, dash or dot (`4111 1111 1111 1111`, `3782-822463-10005`, `4111.1111.1111.1111`). The digits must carry a brand prefix with a length the brand issues; digits that continue a longer token (`DE89 3704 ...`, `SN4111...`, `4111...-01`) are not matched | pattern + Luhn checksum + brand prefix |
| `US_SSN` | US Social Security Numbers `XXX-XX-XXXX` or `XXX XX XXXX`; bare 9-digit numbers are not matched | pattern + area validation |
| `IBAN` | International Bank Account Numbers, compact or in groups of four separated by single spaces or dashes (`DE89 3704 0044 0532 0130 00`). Irregular grouping (`DE89 37040044 0532013000`, `DE 89 370 400 440 532 013 000`, mixed spaces and dashes) is matched when the IBAN ends after exactly the country's length and its MOD-97 checksum holds. The country code must be in the SWIFT IBAN registry and the IBAN must have that country's length (`DE` 22, `NL` 18, ...), so a hex id such as `ce78d1da254c0843eb23951ae077ff5f` whose MOD-97 checksum holds by chance is no IBAN | pattern + registered country and length + MOD-97 checksum |
| `IP_ADDRESS` | IPv4 and IPv6 addresses. IPv6 in all RFC 4291 text forms: full, compressed with `::` (`2001:db8::1`, `::1`), with an IPv4 tail (`::ffff:192.0.2.1`) and with a zone (`fe80::1%eth0`); an IPv6 address needs at least one decimal digit, so `cafe::beef` and `std::vector` are not matched | pattern |
| `URL` | HTTP, HTTPS, FTP and FTPS URLs. The userinfo of a URL (`user` or `user:password` before the `@` that ends it, in the part between `://` and the first `/`, `?` or `#`) is part of the URL match, also where `password@host` has the shape of an email address: `https://john.smith:pass123@claims.example.com/case` and `ftp://admin:secret@files.example.org` are each one `URL` match, so user name and password are masked with the URL; a URL with userinfo stays one match even when its query also holds an email address. A URL without userinfo that contains an email address in its path or query (`mailto:` addresses are no URLs) is not a `URL` match: the address inside is the `EMAIL` match and the rest of the URL stays readable (`https://shop.example.com/unsubscribe?email=[EMAIL]&id=7`), so hash pseudonyms of the address match those of an email column. Without `EMAIL` among the enabled types the whole URL is matched | pattern |
| `MAC_ADDRESS` | MAC addresses with colons or hyphens (`00:1A:2B:3C:4D:5E`) or dots (`0026.5e8b.1c2a`: exactly three groups of four with at least one letter A-F, so `4111.1111.1111.1111` is no MAC); without separators only a standalone 12-character hex token with at least one letter A-F and one digit that is not the last group of a UUID | pattern |
| `UK_NINO` | UK National Insurance Numbers | pattern |
| `US_PASSPORT` | A letter and 8 digits (`C12345678`) | pattern |
| `DE_TAX_ID` | German tax ID (Steueridentifikationsnummer, 11 digits) | pattern + checksum |
| `API_KEY` | AWS and GitHub tokens, high-entropy strings of 32 to 64 characters; a run next to `+` or `/` is a piece of a base64 or path token (an inline attachment) and not matched. UUIDs (`8-4-4-4-12` hex groups in any case, with or without braces) and md5, sha1 and sha256 hex digests (32, 40 or 64 hex characters, all lower or all upper case) are identifiers, not keys, and not matched | pattern + entropy |
| `CRYPTO_ADDRESS` | Bitcoin (P2PKH, P2SH, SegWit) and Ethereum addresses | pattern + checksum where available |
| `DATE_OF_BIRTH` | A date (`12.03.1985`, `3.7.1962`, `05.05.80`, `1985-03-12`, `12/03/1985`, `12. März 1985`, `March 12, 1985`) that follows a birth keyword (`geboren`, `geb.`, `Geburtsdatum`, `Geburtstag`, `DOB`, `D.O.B.`, `date of birth`, `birthday`, `born`) with at most three words and no comma or sentence end in between. A date without a keyword is not matched. It must be a real calendar date from 1900 up to today. A two-digit year (`05.05.80`, `5.5.80`) up to this year's two digits is `20yy`, above them `19yy` (`80` is 1980, `19` is 2019), and the date must still lie in the past | pattern + keyword + date check |
| `DE_SVNR` | German pension insurance number (Rentenversicherungsnummer, often called Sozialversicherungsnummer): area, birth date `DDMMYY`, initial letter, serial, check digit, with or without spaces (`65 170839 J 003`, `65170839J003`) | pattern + check digit |
| `DE_KVNR` | German health insurance number (Krankenversichertennummer, the number on the eGK): a capital letter and 9 digits (`A123456780`). The last digit is the check digit (the letter as its position `01`-`26`, then the first 8 digits, weighted alternately 1 and 2, digit sums of the products added, modulo 10). One in ten numbers of this shape passes the check by chance, so it must also follow a keyword (`Krankenversichertennummer`, `Versichertennummer`, `Versicherten-Nr.`, `KVNR`, `KV-Nr.`, `eGK`, `Gesundheitskarte`, `health insurance number`) with at most three words and no digit, comma or sentence end in between. Alias `KVNR` | pattern + check digit + keyword |
| `DE_ID_CARD` | German Personalausweis or Reisepass number: a letter and 8 characters from `CFGHJKLMNPRTVWXYZ0-9` with at least one digit, optionally followed by the check digit (`T220001293`). With a valid ICAO 9303 check digit it is matched anywhere; without it only after a keyword (`Personalausweis`, `Ausweis`, `Ausweis-Nr.`, `Reisepass`, `Passnummer`, `ID card`, `passport`) | pattern + check digit or keyword |
| `POSTAL_CODE` | Off by default (see below). DE 5-digit, AT/CH 4-digit codes followed by a town (`80331 München`) after a street and house number, at the start of a line or after a comma, or with a `D-`/`A-`/`CH-` prefix; NL `1015 CJ` followed by a town; UK postcodes (`SW1A 2AA`) at the end of an address line; any of these after `PLZ`, `Postleitzahl`, `postcode` or `zip` | pattern + address context |
| `NAME` | Person names | NER; a name dictionary when the model is not available |
| `ORGANIZATION` | Organization names | NER only |
| `LOCATION` | Places | NER only |
| `MISC` | Other named entities | NER only |

Values copied from PDFs, spreadsheets and web forms often separate digit groups with a no-break
space (U+00A0), a narrow no-break space (U+202F), a thin space (U+2009) or a figure space
(U+2007). The pattern types treat these and every other Unicode space separator like a space,
so `+49 30 12345678` or `DE89 3704 0044 …` written with no-break spaces is found. `start_pos`,
`end_pos` and `text` of a match refer to the input as it is, and masking replaces exactly those
bytes: the spaces around a match stay as they were. Validation functions, hashes and partial
masks read the separators as spaces too.

```sql
SELECT pii_mask('Rückruf: +49' || chr(160) || '30' || chr(160) || '12345678, Erstattung auf DE89' || chr(8239) || '3704'
                || chr(8239) || '0044' || chr(8239) || '0532' || chr(8239) || '0130' || chr(8239) || '00') AS masked;
```

```text
┌─────────────────────────────────────────┐
│                 masked                  │
│                 varchar                 │
├─────────────────────────────────────────┤
│ Rückruf: [PHONE], Erstattung auf [IBAN] │
└─────────────────────────────────────────┘
```

Mail clients and ticket forms wrap long lines, so an IBAN or a card number in a support ticket or
an exported e-mail can sit on two lines. `IBAN` and `CREDIT_CARD` allow one line break (LF, CRLF
or CR), with spaces or tabs around it, where a group separator goes: `DE89 3704` + line break +
`0044 0532 0130 00` and `4111 1111` + line break + `1111 1111` are each one match. The match
(`text`, `start_pos`, `end_pos`) includes the line break, so masking replaces it with the value;
hashes and partial masks read it as a space and equal those of the single-line form, and
`pii_is_valid_iban` / `pii_is_valid_credit_card` accept the wrapped value. The checksum (MOD-97,
Luhn) must hold across the line break and a match never spans two line breaks or a blank line,
so numbers on adjacent lines rarely join into a false match; a number found on one line keeps
its single-line match. Phone numbers and the other types are not joined across lines: without
a checksum, a phone number would join the figures of the next line.

```sql
SELECT replace(pii_mask('IBAN DE89 3704' || chr(10) || '0044 0532 0130 00, Karte 4111 1111' || chr(13) || chr(10)
                        || '1111 1111'), chr(10), '<LF>') AS masked,
       pii_mask_value('DE89 3704' || chr(10) || '0044 0532 0130 00', 'IBAN', 'hash')
           = pii_mask_value('DE89 3704 0044 0532 0130 00', 'IBAN', 'hash') AS same_hash;
```

```text
┌──────────────────────────────────┬───────────┐
│              masked              │ same_hash │
│             varchar              │  boolean  │
├──────────────────────────────────┼───────────┤
│ IBAN [IBAN], Karte [CREDIT_CARD] │ true      │
└──────────────────────────────────┴───────────┘
```

Special categories of personal data (GDPR Art. 9) are not detected: there is no type for health
data (diagnoses, treatments, medication), religious or philosophical beliefs, racial or ethnic
origin, political opinions, trade-union membership, sex life or sexual orientation, genetic or
biometric data. A note such as `Diagnose: Diabetes Typ 2, katholisch, Gewerkschaftsmitglied` is
not flagged as special-category data. Review free-text columns that can hold such data by other
means.

Not supported: national identifiers of other countries have no type, among them the Swiss AHV
number (`756.1234.5678.97`, `CH_AHV`) and the Austrian social insurance number
(`1234 010180`, `AT_SVNR`). They are not detected as such; mask columns that hold them with
[`pii_mask_value`](#pii_mask_value).

Detection skips a bare 9-digit number such as `123456789`. It is neither a `US_SSN` nor a
`US_PASSPORT`, because contract, order and claim numbers have the same shape.

The German types need context or a check digit, because claims notes and invoices are full of
dates, order numbers and amounts. Invoice and claim dates, amounts, quantities (`12345 Stück`)
and plain 5-digit numbers are not matched. A 9-character document number such as `T22000129`
is a `DE_ID_CARD` after an ID keyword and a `US_PASSPORT` (a letter and 8 digits) without one.

```sql
SET anofox_pii_enabled_types = 'DATE_OF_BIRTH,DE_SVNR,DE_KVNR,DE_ID_CARD';
SELECT pii_mask('VN geb. 12.03.1985, Ausweis-Nr. T220001293, SV-Nr. 65 170839 J 003, KVNR A123456780; Schaden vom 15.08.2024, Rechnung 4711081512') AS masked;
```

```text
┌──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│                                                              masked                                                              │
│                                                             varchar                                                              │
├──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┤
│ VN geb. [DATE_OF_BIRTH], Ausweis-Nr. [DE_ID_CARD], SV-Nr. [DE_SVNR], KVNR [DE_KVNR]; Schaden vom 15.08.2024, Rechnung 4711081512 │
└──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

```sql
SELECT pii_mask_column('VN geb. 12.03.1985', 'DATE_OF_BIRTH', 'partial') AS dob,
       pii_mask_column('SV-Nr. 65 170839 J 003', 'DE_SVNR', 'partial') AS svnr,
       pii_mask_column('Ausweis-Nr. T220001293', 'DE_ID_CARD', 'partial') AS id_card,
       pii_mask_column('KVNR A123456780', 'DE_KVNR', 'partial') AS kvnr;
```

```text
┌────────────────────┬────────────────────────┬────────────────────────┬─────────────────┐
│        dob         │          svnr          │        id_card         │      kvnr       │
│      varchar       │        varchar         │        varchar         │     varchar     │
├────────────────────┼────────────────────────┼────────────────────────┼─────────────────┤
│ VN geb. **.**.1985 │ SV-Nr. 65 ****** * *** │ Ausweis-Nr. T********* │ KVNR A********* │
└────────────────────┴────────────────────────┴────────────────────────┴─────────────────┘
```

```sql
RESET anofox_pii_enabled_types;
```

`POSTAL_CODE` is off by default: even with the address rules a postal code is rarely the PII
you need to find, and it is weak evidence on its own. It is detected only when you name it,
in `anofox_pii_enabled_types` or as the type argument of `pii_mask_column`. `DEFAULT` in
`anofox_pii_enabled_types` stands for all default types, so `'DEFAULT,POSTAL_CODE'` adds postal
codes to them:

```sql
SET anofox_pii_enabled_types = 'POSTAL_CODE';
SELECT a AS address, pii_mask(a) AS masked
FROM (VALUES ('Musterstraße 12, 80331 München'), ('Keizersgracht 123, 1015 CJ Amsterdam'),
             ('10 Downing Street, London SW1A 2AA'), ('Auftrag 12345 Stück, Vertragsnummer 80331')) t(a);
```

```text
┌───────────────────────────────────────────┬────────────────────────────────────────────┐
│                  address                  │                   masked                   │
│                  varchar                  │                  varchar                   │
├───────────────────────────────────────────┼────────────────────────────────────────────┤
│ Musterstraße 12, 80331 München            │ Musterstraße 12, [POSTAL_CODE] München     │
│ Keizersgracht 123, 1015 CJ Amsterdam      │ Keizersgracht 123, [POSTAL_CODE] Amsterdam │
│ 10 Downing Street, London SW1A 2AA        │ 10 Downing Street, London [POSTAL_CODE]    │
│ Auftrag 12345 Stück, Vertragsnummer 80331 │ Auftrag 12345 Stück, Vertragsnummer 80331  │
└───────────────────────────────────────────┴────────────────────────────────────────────┘
```

```sql
RESET anofox_pii_enabled_types;
```

## Masking strategies

The strategy argument is case-insensitive.

| Strategy | Effect |
|----------|--------|
| `redact` (default) | Replace each match with its type label, e.g. `[EMAIL]` |
| `partial` | Keep a few characters, e.g. `***-**-6789`; never more than half of the letters and digits (see [Partial masks](#partial-masks)) |
| `asterisk` | Replace every character with `*` |
| `hash` | Replace with a pseudonym: the first 16 hex characters of the SHA-256 of the normalised value (see [Hashing](#hashing)) |
| `none` | Leave the text unchanged |

`partial` and `asterisk` count characters, not bytes: `Müller` becomes six stars and a partial
mask never cuts a multi-byte UTF-8 character in half, so masked values can be stored in any
`VARCHAR` column.

### Partial masks

A partial mask keeps at most half of the letters and digits of a value and masks short values
completely. Each type has its own rule:

| Type | Rule | Example |
|------|------|---------|
| `EMAIL` | First character of the local part and the top-level domain; every other character becomes `*`, dots between domain labels stay. The domain is masked as well, because a company or personal domain identifies a person as well as the local part does | `jane.doe@acme-corp.com` → `j*******@*********.com`, `ab@cd.de` → `a*@**.de` |
| `PHONE` | `***-***-` and the last 4 digits (`+***-***-` with a leading `+`); never more than half of the digits, up to 4 digits are masked completely | `+49 151 12345678` → `+***-***-5678` |
| `CREDIT_CARD` | Last 4 digits; the first 4 too from 16 digits on | `4111 1111 1111 1111` → `4111********1111`, `3782 822463 10005` → `***********0005` |
| `US_SSN` | Last 4 digits | `123-45-6789` → `***-**-6789` |
| `IBAN` | Country code and check digits, plus up to 4 trailing characters while at most half stays readable | `DE89 3704 0044 0532 0130 00` → `DE89**************3000`, `NO9386011117947` → `NO93********947` |
| `DE_TAX_ID` | Last 3 digits | `86095742719` → `**-***-***-719` |
| `IP_ADDRESS` | First IPv4 octet or first IPv6 group | `192.168.1.100` → `192.***.***.**` |
| `URL` | Scheme and top-level domain; every other host label (and any userinfo) is masked and a path, query or fragment becomes `/***` | `https://crm.example.com/customers/4711` → `https://***.*******.com/***` |
| `MAC_ADDRESS` | Manufacturer part (first two octets, or first four hex digits) | `00:1A:2B:3C:4D:5E` → `00:1A:**:**:**:**` |
| `UK_NINO` | Prefix letters and suffix letter | `AB123456C` → `AB ** ** ** C` |
| `US_PASSPORT` | The leading letter | `A12345678` → `A********` |
| `API_KEY` | The vendor prefix (`AKIA`, `ghp_`, ...) or the first 4 characters | `AKIAIOSFODNN7EXAMPLE` → `AKIA****************` |
| `CRYPTO_ADDRESS` | First and last 4 characters | `bc1qar0s…5mdq` → `bc1q****…5mdq` |
| `NAME` | Per word: the first character; words of up to 4 characters are masked completely | `Anna Schmidt` → `**** S******`, `Li Na` → `** **` |
| `ORGANIZATION`, `MISC` | Per word: up to the first 3 characters, at most half of the word; words of up to 4 characters are masked completely | `Microsoft` → `Mic******`, `Deutsche Bank AG` → `Deu***** **** **` |
| `LOCATION` | The first word like `ORGANIZATION`, all further words masked | `Berlin` → `Ber***`, `Rome` → `****`, `Frankfurt am Main` → `Fra****** ** ****` |
| `DATE_OF_BIRTH` | The year; day and month are masked. The year stays readable on purpose (age bands stay usable); use `redact` or `asterisk` to hide it as well | `12.03.1985` → `**.**.1985`, `1985-03-12` → `1985-**-**`, `05.05.80` → `**.**.80` |
| `POSTAL_CODE` | The first 2 characters (the region) | `80331` → `80***`, `SW1A 2AA` → `SW** ***` |
| `DE_SVNR` | The area number (first 2 digits) | `65 170839 J 003` → `65 ****** * ***` |
| `DE_KVNR` | The leading letter | `A123456780` → `A*********` |
| `DE_ID_CARD` | The first character (part of the authority code) | `T220001293` → `T*********` |
| Any other type | The first and last character from 5 characters on, the first and last 2 from 8 characters on; up to 4 characters are masked completely | |

A partial mask reads Unicode space separators in a match as spaces, and so the line break in an
IBAN or card number wrapped over two lines; where a rule keeps separators, it writes ASCII spaces.

The half rule is checked for every match: a type-specific mask that would reveal more than half of
the letters and digits of the value (possible for unusual values passed to
[`pii_mask_value`](#pii_mask_value)) is replaced by one `*` per character.

`pii_mask(text)` without a strategy always redacts. The setting `anofox_pii_default_mask_strategy`
applies only to `pii_redact_column(value)` and `pii_audit_table`. A strategy argument that
is not one of these names is an error (`Invalid mask strategy: …`), in `pii_mask`,
`pii_mask_column`, `pii_redact_column` and in `SET anofox_pii_default_mask_strategy`. The
setting also rejects `none` (`anofox_pii_default_mask_strategy cannot be 'none'`), because a
default that turns masking off would expose raw PII; `none` stays valid as an explicit argument.

```sql
SELECT s AS strategy, pii_mask('SSN: 123-45-6789, mail a.b@example.com', s) AS masked
FROM (VALUES ('redact'), ('partial'), ('asterisk'), ('hash'), ('none')) t(s);
```

```text
┌──────────┬──────────────────────────────────────────────┐
│ strategy │                    masked                    │
│ varchar  │                   varchar                    │
├──────────┼──────────────────────────────────────────────┤
│ redact   │ SSN: [US_SSN], mail [EMAIL]                  │
│ partial  │ SSN: ***-**-6789, mail a**@*******.com       │
│ asterisk │ SSN: ***********, mail ***************       │
│ hash     │ SSN: 15e2b0d3c33891eb, mail a6f1bad172104d25 │
│ none     │ SSN: 123-45-6789, mail a.b@example.com       │
└──────────┴──────────────────────────────────────────────┘
```

### Hashing

`hash` replaces a match with the first 16 hex characters (64 bits) of the SHA-256 of the
normalised value. Normalising first makes differently formatted copies of one value hash alike,
so hashed columns can still be joined and counted:

| Type | Normalisation before hashing |
|------|------------------------------|
| `PHONE` | The E.164 form from the [phone module](03-phone.md) (`+49301234567`): a number with `+` or `00` and a country code for that country, a national number (`030 1234567`) for `anofox_tab_phonenumber_default_region`, which a statement reads once at its start like the PII settings (a `SET` takes effect with the next statement). A number the phone module does not accept as valid is hashed like a credit card number: separators removed, a leading `+` kept |
| `CREDIT_CARD`, `US_SSN`, `DE_TAX_ID` | Spaces, `-`, `.`, `/`, `(` and `)` removed (a leading `+` is kept) |
| `IBAN`, `UK_NINO`, `DE_SVNR`, `DE_KVNR`, `DE_ID_CARD` | Same separators removed, upper-cased |
| `EMAIL` | Lower-cased |
| all other types | None: the matched text is hashed as it is |

Unicode space separators (no-break space and the like) count as spaces before the normalisation,
so `DE89` + no-break space + `3704 …` hashes like `DE89 3704 …`; the line break of an IBAN or card
number wrapped over two lines is removed like a space.

```sql
SELECT pii_mask_column(card, 'CREDIT_CARD', 'hash') AS hashed,
       pii_mask_column(card, 'CREDIT_CARD', 'hash') = left(sha256('4111111111111111'), 16) AS same_as_sha256
FROM (VALUES ('4111 1111 1111 1111'), ('4111-1111-1111-1111')) t(card);
```

```text
┌──────────────────┬────────────────┐
│      hashed      │ same_as_sha256 │
│     varchar      │    boolean     │
├──────────────────┼────────────────┤
│ 9bbef19476623ca5 │ true           │
│ 9bbef19476623ca5 │ true           │
└──────────────────┴────────────────┘
```

With `SET anofox_tab_phonenumber_default_region = 'DE'`, the national, `+49`, `0049` and
`+49 (0)` forms of one Berlin number share one hash, the hash of `+49301234567`:

```sql
SET anofox_tab_phonenumber_default_region = 'DE';
SELECT phone, pii_mask_value(phone, 'PHONE', 'hash') AS hashed,
       pii_mask_value(phone, 'PHONE', 'hash') = left(sha256('+49301234567'), 16) AS same_as_e164
FROM (VALUES ('030 1234567'), ('+49 30 1234567'), ('0049 30 1234567'), ('+49 (0)30 1234567')) t(phone);
```

```text
┌───────────────────┬──────────────────┬──────────────┐
│       phone       │      hashed      │ same_as_e164 │
│      varchar      │     varchar      │   boolean    │
├───────────────────┼──────────────────┼──────────────┤
│ 030 1234567       │ 74bd805bcc47f860 │ true         │
│ +49 30 1234567    │ 74bd805bcc47f860 │ true         │
│ 0049 30 1234567   │ 74bd805bcc47f860 │ true         │
│ +49 (0)30 1234567 │ 74bd805bcc47f860 │ true         │
└───────────────────┴──────────────────┴──────────────┘
```

```sql
RESET anofox_tab_phonenumber_default_region;
```

The default region changes the hash of a national number: `030 1234567` hashes as
`+49301234567` with `DE` and falls back to `0301234567` with the default `US`. Set the region
before hashing national numbers, and keep it fixed while hashed values are joined.

By default (`anofox_pii_hash_key = ''`) the hash uses unkeyed SHA-256. That makes it a
pseudonym, not anonymisation: anyone with the hash can test candidate values, and small value
spaces can be enumerated and so reversed by brute force: phone numbers, SSNs, card numbers of a
known issuer, dates of birth (about 46,000 days since 1900), postal codes (about 8,200 German
codes) and health insurance numbers (`DE_KVNR`: 26 letters and 8 digits, under 3 billion
candidates). Set `SET anofox_pii_hash_key = '<secret>';` to switch `hash` masking to keyed
`HMAC-SHA-256` (truncated to 16 hex characters) so offline dictionary attacks require the secret
key; `pii_config()`, `current_setting('anofox_pii_hash_key')`, and `duckdb_settings()` redact
a non-empty key to `<redacted>`. Treat hashed data as personal data; use `redact` when the
values must not be recoverable.

## Match structure

The detection functions return a list of structs:

```text
STRUCT(type VARCHAR, text VARCHAR, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE)[]
```

| Field | Type | Description |
|-------|------|-------------|
| `type` | `VARCHAR` | The PII type, e.g. `EMAIL` |
| `text` | `VARCHAR` | The matched text |
| `start_pos` | `BIGINT` | Start offset in the input, 0-based, in UTF-8 bytes |
| `end_pos` | `BIGINT` | End offset in the input, exclusive, in UTF-8 bytes |
| `confidence` | `DOUBLE` | `1.0` for pattern matches; `0.6` for an IBAN or card number that fails its checksum (only with `anofox_pii_require_checksum = false`); `0.5` for a name-dictionary match; the model score for NER matches |

The offsets count bytes of the UTF-8 encoding, not characters, so after a non-ASCII character
they are larger than the character position that `substr` expects. For ASCII text the two are
the same. On DuckDB 2.0, `octet_length(VARCHAR)` is not available; slice by UTF-8 byte offset
with `encode`/`array_slice`/`decode` (1-based inclusive bounds):

```sql
SELECT s.text,
       decode(array_slice(encode(t.note), s.start_pos + 1, s.end_pos)) AS sliced
FROM (SELECT 'Café: a@b.com' AS note) t,
     (SELECT unnest(pii_detect('Café: a@b.com')) AS s);
```

---

## `pii_detect`

Canonical name: `anofox_tab_pii_detect`. Scalar function.

Returns every PII match in the text. Types disabled by `anofox_pii_enabled_types` are skipped.

```text
pii_detect(text VARCHAR) -> STRUCT(type VARCHAR, text VARCHAR, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE)[]
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `text` | `VARCHAR` | required | The text to scan |

```sql
SELECT m.type, m.text, m.start_pos, m.end_pos, m.confidence
FROM (SELECT unnest(pii_detect('Contact john.doe@example.com, SSN 123-45-6789')) AS m);
```

```text
┌─────────┬──────────────────────┬───────────┬─────────┬────────────┐
│  type   │         text         │ start_pos │ end_pos │ confidence │
│ varchar │       varchar        │   int64   │  int64  │   double   │
├─────────┼──────────────────────┼───────────┼─────────┼────────────┤
│ EMAIL   │ john.doe@example.com │         8 │      28 │        1.0 │
│ US_SSN  │ 123-45-6789          │        34 │      45 │        1.0 │
└─────────┴──────────────────────┴───────────┴─────────┴────────────┘
```

With the NER model available, names, organizations and places are found too. The confidence
of a NER match is the model score (from 0.7 up to just below `1.0`; rounded here):

```sql
SELECT m.type, m.text, round(m.confidence, 3) AS confidence
FROM (SELECT unnest(pii_detect('John Smith from Microsoft visited Paris')) AS m);
```

```text
┌──────────────┬────────────┬────────────┐
│     type     │    text    │ confidence │
│   varchar    │  varchar   │   double   │
├──────────────┼────────────┼────────────┤
│ NAME         │ John Smith │        1.0 │
│ ORGANIZATION │ Microsoft  │        1.0 │
│ LOCATION     │ Paris      │        1.0 │
└──────────────┴────────────┴────────────┘
```

---

## `pii_detect_batch`

Canonical name: `anofox_tab_pii_detect_batch`. Scalar function.

Runs `pii_detect` on every element of a list and returns one match list per element. A `NULL`
element gives `NULL`.

```text
pii_detect_batch(texts VARCHAR[]) -> STRUCT(type VARCHAR, text VARCHAR, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE)[][]
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `texts` | `VARCHAR[]` | required | The texts to scan |

```sql
SELECT len(r) AS elements, [len(x) FOR x IN r] AS matches_per_element
FROM (SELECT pii_detect_batch(['a@b.com', 'no pii here', 'SSN 123-45-6789 and c@d.org']) AS r);
```

```text
┌──────────┬─────────────────────┐
│ elements │ matches_per_element │
│  int64   │       int64[]       │
├──────────┼─────────────────────┤
│        3 │ [1, 0, 2]           │
└──────────┴─────────────────────┘
```

---

## Type-specific detection

Each function returns the matches of one type, with the same structure as `pii_detect`.

| Function | Canonical name | Type |
|----------|----------------|------|
| `pii_detect_emails` | `anofox_tab_pii_detect_emails` | `EMAIL` |
| `pii_detect_phones` | `anofox_tab_pii_detect_phones` | `PHONE` |
| `pii_detect_credit_cards` | `anofox_tab_pii_detect_credit_cards` | `CREDIT_CARD` |
| `pii_detect_ssns` | `anofox_tab_pii_detect_ssns` | `US_SSN` |
| `pii_detect_ibans` | `anofox_tab_pii_detect_ibans` | `IBAN` |
| `pii_detect_names` | `anofox_tab_pii_detect_names` | `NAME` (NER model, or the name dictionary without it) |

```text
pii_detect_<type>(text VARCHAR) -> STRUCT(type VARCHAR, text VARCHAR, start_pos BIGINT, end_pos BIGINT, confidence DOUBLE)[]
```

```sql
SELECT [m.text FOR m IN pii_detect_emails(t)]       AS emails,
       [m.text FOR m IN pii_detect_phones(t)]       AS phones,
       [m.text FOR m IN pii_detect_credit_cards(t)] AS cards,
       [m.text FOR m IN pii_detect_ssns(t)]         AS ssns,
       [m.text FOR m IN pii_detect_ibans(t)]        AS ibans
FROM (VALUES ('a@b.com, +1 (415) 555-1234, 4111 1111 1111 1111, 123-45-6789, DE89370400440532013000')) v(t);
```

```text
┌───────────┬───────────────────────┬───────────────────────┬───────────────┬──────────────────────────┐
│  emails   │        phones         │         cards         │     ssns      │          ibans           │
│ varchar[] │       varchar[]       │       varchar[]       │   varchar[]   │        varchar[]         │
├───────────┼───────────────────────┼───────────────────────┼───────────────┼──────────────────────────┤
│ [a@b.com] │ ['+1 (415) 555-1234'] │ [4111 1111 1111 1111] │ [123-45-6789] │ [DE89370400440532013000] │
└───────────┴───────────────────────┴───────────────────────┴───────────────┴──────────────────────────┘
```

With the NER model loaded both names are found. Without it (`anofox_ner_status()` reports
`NOT_DOWNLOADED`, or a platform without NER) the name dictionary finds only
`[Angela Merkel]`:

```sql
SELECT [m.text FOR m IN pii_detect_names('Angela Merkel met Barack Obama')] AS names;
```

```text
┌───────────────────────────────┐
│             names             │
│           varchar[]           │
├───────────────────────────────┤
│ [Angela Merkel, Barack Obama] │
└───────────────────────────────┘
```

---

## `pii_mask`

Canonical name: `anofox_tab_pii_mask`. Scalar function.

Replaces every PII match in the text according to the strategy.

```text
pii_mask(text VARCHAR [, strategy VARCHAR [, types VARCHAR[]]]) -> VARCHAR
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `text` | `VARCHAR` | required | The text to mask |
| `strategy` | `VARCHAR` | `redact` (the setting `anofox_pii_default_mask_strategy` does not apply) | See [Masking strategies](#masking-strategies). `NULL` returns `NULL`. |
| `types` | `VARCHAR[]` | all enabled types | Optional list of PII type names to mask (case-insensitive, e.g. `['EMAIL', 'PHONE']`, including opt-in types like `'POSTAL_CODE'`) without mutating `anofox_pii_enabled_types`. Empty lists, `NULL` elements, and unknown type names raise an error; `NULL` returns `NULL`. |

```sql
SELECT pii_mask('Email: test@example.com')            AS redacted,
       pii_mask('SSN: 123-45-6789', 'partial')        AS partial,
       pii_mask('Card: 4111111111111111', 'asterisk') AS asterisk,
       pii_mask('Mail a@b.de, call +49 171 1234567', 'redact', ['EMAIL']) AS email_only;
```

```text
┌────────────────┬──────────────────┬────────────────────────┬────────────────────────────────────┐
│    redacted    │     partial      │        asterisk        │             email_only             │
│    varchar     │     varchar      │        varchar         │              varchar               │
├────────────────┼──────────────────┼────────────────────────┼────────────────────────────────────┤
│ Email: [EMAIL] │ SSN: ***-**-6789 │ Card: **************** │ Mail [EMAIL], call +49 171 1234567 │
└────────────────┴──────────────────┴────────────────────────┴────────────────────────────────────┘
```

---

## `pii_mask_column`

Canonical name: `anofox_tab_pii_mask_column`. Scalar function.

Masks only the matches of one PII type. Other PII in the text stays as it is. An unknown type
raises an error.

```text
pii_mask_column(value VARCHAR, pii_type VARCHAR, strategy VARCHAR) -> VARCHAR
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `value` | `VARCHAR` | required | The text to mask |
| `pii_type` | `VARCHAR` | required | A type from [PII types](#pii-types), e.g. `US_SSN` |
| `strategy` | `VARCHAR` | required | See [Masking strategies](#masking-strategies) |

The type and strategy can differ from row to row, for example when they come from columns. A
`NULL` argument returns `NULL` for that row.

```sql
SELECT pii_mask_column('SSN 123-45-6789, mail a@b.com', 'US_SSN', 'partial') AS masked;
```

```text
┌───────────────────────────────┐
│            masked             │
│            varchar            │
├───────────────────────────────┤
│ SSN ***-**-6789, mail a@b.com │
└───────────────────────────────┘
```

---

## `pii_mask_value`

Canonical name: `anofox_tab_pii_mask_value`. Scalar function.

Masks the whole value as the given PII type, without running detection. Use it for columns that
are known to hold PII, where detection finds nothing in some cells: a two-letter first name such
as `Li`, a phone number without separators such as `01511234567`.

```text
pii_mask_value(value VARCHAR, pii_type VARCHAR, strategy VARCHAR) -> VARCHAR
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `value` | `VARCHAR` | required | The value to mask; all of it is treated as one match of `pii_type` |
| `pii_type` | `VARCHAR` | required | A type from [PII types](#pii-types), e.g. `NAME`; the aliases of `pii_mask_column` (`person`, `ssn`, ...) work too |
| `strategy` | `VARCHAR` | required | See [Masking strategies](#masking-strategies) |

What each strategy returns:

| Strategy | Result |
|----------|--------|
| `redact` | The type label, e.g. `[NAME]` |
| `asterisk` | One `*` per character |
| `partial` | The type's [partial mask](#partial-masks) |
| `hash` | The type's normalised hash, the same value `pii_mask` gives a detected match (see [Hashing](#hashing)) |
| `none` | The value unchanged |

A `NULL` argument returns `NULL` for that row; the type and strategy can differ from row to row.
An empty value stays empty. An unknown type (`Unknown PII type: …`) or strategy
(`Invalid mask strategy: …`) is an error.

```sql
SELECT pii_mask_value('Li', 'NAME', 'redact')                    AS first_name,
       pii_mask_value('01511234567', 'PHONE', 'partial')         AS phone,
       pii_mask_value('jane.doe@acme-corp.com', 'EMAIL', 'partial') AS email,
       pii_mask_value('Schmidt', 'NAME', 'asterisk')             AS last_name;
```

```text
┌────────────┬──────────────┬────────────────────────┬───────────┐
│ first_name │    phone     │         email          │ last_name │
│  varchar   │   varchar    │        varchar         │  varchar  │
├────────────┼──────────────┼────────────────────────┼───────────┤
│ [NAME]     │ ***-***-4567 │ j*******@*********.com │ *******   │
└────────────┴──────────────┴────────────────────────┴───────────┘
```

`pii_mask_column` only masks what detection finds, so `Li` and `01511234567` would stay as they
are:

```sql
SELECT pii_mask_column('Li', 'NAME', 'redact') AS first_name,
       pii_mask_column('01511234567', 'PHONE', 'redact') AS phone;
```

```text
┌────────────┬─────────────┐
│ first_name │    phone    │
│  varchar   │   varchar   │
├────────────┼─────────────┤
│ Li         │ 01511234567 │
└────────────┴─────────────┘
```

The same holds for surnames: `pii_mask_column(last_name, 'NAME', ...)` masks a surname only
where the NER model labels it `NAME`. A surname it reads as `ORGANIZATION` or `LOCATION`
(many surnames are also company or place names) stays in clear text. Mask a column that holds
names with `pii_mask_value(last_name, 'NAME', ...)`. For street addresses, split the column with
[`postal_parse_address`](02-postal.md#postal_parse_address) and mask the road and house number
with `pii_mask_value`; the [PII guide](../guides/04-pii.md#4-mask-the-data-for-an-export) has a
recipe.

---

## `pii_redact_column`

Canonical name: `anofox_tab_pii_redact_column`. Scalar function.

Masks all PII in the text, like `pii_mask`.

```text
pii_redact_column(value VARCHAR [, strategy VARCHAR]) -> VARCHAR
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `value` | `VARCHAR` | required | The text to mask |
| `strategy` | `VARCHAR` | `anofox_pii_default_mask_strategy` (`redact`) | See [Masking strategies](#masking-strategies). It can differ from row to row; `NULL` returns `NULL` |

```sql
SELECT pii_redact_column('SSN 123-45-6789, mail a@b.com')         AS redacted,
       pii_redact_column('SSN 123-45-6789, mail a@b.com', 'hash') AS hashed;
```

```text
┌────────────────────────────┬─────────────────────────────────────────────┐
│          redacted          │                   hashed                    │
│          varchar           │                   varchar                   │
├────────────────────────────┼─────────────────────────────────────────────┤
│ SSN [US_SSN], mail [EMAIL] │ SSN 15e2b0d3c33891eb, mail fb98d44ad7501a95 │
└────────────────────────────┴─────────────────────────────────────────────┘
```

---

## `pii_contains`

Canonical name: `anofox_tab_pii_contains`. Scalar function.

Returns `true` when the text contains at least one match.

```text
pii_contains(text VARCHAR) -> BOOLEAN
```

```sql
SELECT pii_contains('Contact us at support@company.com') AS with_email,
       pii_contains('Hello, world!') AS without;
```

```text
┌────────────┬─────────┐
│ with_email │ without │
│  boolean   │ boolean │
├────────────┼─────────┤
│ true       │ false   │
└────────────┴─────────┘
```

---

## `pii_count`

Canonical name: `anofox_tab_pii_count`. Scalar function.

Returns the number of matches in the text.

```text
pii_count(text VARCHAR) -> BIGINT
```

```sql
SELECT pii_count('Email: a@b.com, SSN: 123-45-6789, Card: 4111111111111111') AS matches;
```

```text
┌─────────┐
│ matches │
│  int64  │
├─────────┤
│       3 │
└─────────┘
```

---

## Validation functions

These functions check a single identifier, not free text. They return `true` when the value has
the right format and, where one exists, a valid checksum.

| Function | Canonical name | Checks |
|----------|----------------|--------|
| `pii_is_valid_ssn` | `anofox_tab_pii_is_valid_ssn` | US SSN format and area number |
| `pii_is_valid_iban` | `anofox_tab_pii_is_valid_iban` | IBAN: registered country code, that country's length and MOD-97 checksum |
| `pii_is_valid_credit_card` | `anofox_tab_pii_is_valid_credit_card` | Luhn checksum |
| `pii_is_valid_nino` | `anofox_tab_pii_is_valid_nino` | UK National Insurance Number format |
| `pii_is_valid_de_tax_id` | `anofox_tab_pii_is_valid_de_tax_id` | German tax ID: 11 digits and check digit |
| `pii_is_valid_crypto_address` | `anofox_tab_pii_is_valid_crypto_address` | Bitcoin (Base58 checksum for legacy and P2SH) or Ethereum (hex format) |

```text
pii_is_valid_ssn(ssn VARCHAR) -> BOOLEAN
pii_is_valid_iban(iban VARCHAR) -> BOOLEAN
pii_is_valid_credit_card(card_number VARCHAR) -> BOOLEAN
pii_is_valid_nino(nino VARCHAR) -> BOOLEAN
pii_is_valid_de_tax_id(tax_id VARCHAR) -> BOOLEAN
pii_is_valid_crypto_address(address VARCHAR) -> BOOLEAN
```

```sql
SELECT pii_is_valid_credit_card('4111111111111111') AS card_ok,
       pii_is_valid_credit_card('4111111111111112') AS card_bad,
       pii_is_valid_iban('DE89370400440532013000')  AS iban_ok,
       pii_is_valid_iban('DE89370400440532013001')  AS iban_bad,
       pii_is_valid_ssn('000-12-3456')              AS ssn_area_000;
```

```text
┌─────────┬──────────┬─────────┬──────────┬──────────────┐
│ card_ok │ card_bad │ iban_ok │ iban_bad │ ssn_area_000 │
│ boolean │ boolean  │ boolean │ boolean  │   boolean    │
├─────────┼──────────┼─────────┼──────────┼──────────────┤
│ true    │ false    │ true    │ false    │ false        │
└─────────┴──────────┴─────────┴──────────┴──────────────┘
```

```sql
SELECT pii_is_valid_nino('AB123456C')                                  AS nino,
       pii_is_valid_de_tax_id('65929970489')                           AS de_tax_id,
       pii_is_valid_crypto_address('1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa') AS bitcoin;
```

```text
┌─────────┬───────────┬─────────┐
│  nino   │ de_tax_id │ bitcoin │
│ boolean │  boolean  │ boolean │
├─────────┼───────────┼─────────┤
│ true    │ true      │ true    │
└─────────┴───────────┴─────────┘
```

---

## `pii_scan_table`

Canonical name: `anofox_tab_pii_scan_table`. Table function.

Scans the text columns of a table in a single pass and returns one row per column and PII type
found, plus one row for every column without a match, so the result accounts for every column:
an audit can show which columns were scanned and found clean, and which were not scanned at all.
It runs in the caller's own session and transaction via `bind_replace`, so regular tables,
views, `TEMP` tables, and uncommitted inserts/updates inside `BEGIN ... COMMIT` all work
directly. If a view or column fails to read (e.g., a cast error), the scan fails closed with
the underlying DuckDB error.

```text
pii_scan_table(table_name VARCHAR [, columns VARCHAR | VARCHAR[]] [, include_values := BOOLEAN]) -> TABLE(
    column_name    VARCHAR,
    pii_type       VARCHAR,
    match_count    BIGINT,
    sample_values  VARCHAR[],
    confidence     DOUBLE,
    values_scanned BIGINT,
    status         VARCHAR,
    checked_types  VARCHAR[],
    ner_model      VARCHAR
)
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `table_name` | `VARCHAR` | required | The table, view, or `TEMP` table to scan |
| `columns` | `VARCHAR` or `VARCHAR[]` | all columns that hold text: `VARCHAR` (`JSON` included) and nested types with a `VARCHAR` inside (`STRUCT`, `LIST`, `ARRAY`, `MAP`, `UNION`, in any combination), scanned as their `VARCHAR` rendering | Comma-separated column names (quote-aware for names containing commas) or a `VARCHAR[]` list, as the second argument or by name (`columns := 'email, note'` or `columns := ['email', 'note']`). Names match case-insensitively; an unknown name is an error. A named column of another type (`BIGINT`, `DATE`, `INTEGER[]`, ...) is cast to `VARCHAR` and scanned |
| `include_values` | `BOOLEAN`, named only | `true` | When `false`, replaces matched strings in `sample_values` with their redacted type label (`[EMAIL]`, `[US_SSN]`, ...) so raw PII does not leave the query. `NULL` is a binder error |

| Column | Type | Description |
|--------|------|-------------|
| `column_name` | `VARCHAR` | The column |
| `pii_type` | `VARCHAR` | The PII type found; `NULL` on a row without a match |
| `match_count` | `BIGINT` | Number of matches; `0` on a row without a match |
| `sample_values` | `VARCHAR[]` | Up to 5 matched values; empty on a row without a match |
| `confidence` | `DOUBLE` | Mean confidence of the matches: `1.0` for pattern types (lower when `anofox_pii_require_checksum = false` adds checksum failures at `0.6`), the mean model score for NER types; `NULL` on a row without a match |
| `values_scanned` | `BIGINT` | Number of non-`NULL` values of the column that were scanned; `0` for a skipped column |
| `status` | `VARCHAR` | `scanned`: the row reports a PII type found in the column. `no_match`: the column was scanned and nothing was found. `skipped (<type>)`, e.g. `skipped (DATE)`: the column was not scanned because it holds no text (numbers, dates, `BLOB`, or nested types of only those, such as `INTEGER[]`); name it in `columns` to scan it. `error (<message>)`: the column could not be read. `scanned (NER unavailable)` and `no_match (NER unavailable)`: as `scanned` and `no_match`, but the NER types (`NAME`, `ORGANIZATION`, `LOCATION`, `MISC`) are enabled and the model could not run (status `NOT_DOWNLOADED`, `FAILED` or `NOT_AVAILABLE` in [`anofox_ner_status`](#anofox_ner_status)): `NAME` was checked with the name dictionary only, and organizations, locations and other entities were not checked at all |
| `checked_types` | `VARCHAR[]` | The PII types applied to the column, sorted by name: the types of `anofox_pii_enabled_types` (all default types when it is empty), without `ORGANIZATION`, `LOCATION` and `MISC` when the NER model could not run. Empty for a skipped column and a column that could not be read |
| `ner_model` | `VARCHAR` | The NER model that ran on the column (`bert-multi`, see `anofox_ner_model`); `NULL` when no NER type was enabled, the model could not run, or the column was not scanned |

Rows come in table column order and, within a column, ordered by `pii_type`. Without `columns`
every column of the table appears; with `columns` exactly the named columns appear.
`WHERE pii_type IS NOT NULL` keeps only the PII findings.

A nested column is scanned as its `VARCHAR` rendering: a contact `STRUCT` as
`{'name': Lena Schmidt, 'email': lena.schmidt@example.de}`, a `VARCHAR[]` as
`[a@example.de, b@example.de]`, a `MAP` as `{kanal=newsletter, ansprechpartner=max@example.de}`.
`sample_values` holds the matched text inside it; in `pii_audit_table`, `original_value`,
`masked_value` and the positions refer to that rendering.

`no_match` means that detection found nothing among the types in `checked_types`, not that the
column holds no personal data: a type that was not enabled was not checked, and detection misses
values it cannot recognise, such as a two-letter first name or a name in lower case. Without the NER
model the status says `(NER unavailable)`, so a scan run offline is not mistaken for a full one. Mask columns known
to hold PII with [`pii_mask_value`](#pii_mask_value).

`sample_values` holds matched values as they are, that is raw PII, unless you pass
`include_values := false` (which redacts each sample to its `[TYPE]` label). Treat unredacted
scan results like the table itself, or pass `include_values := false` before sharing them.

The example tables of this page:

```sql
CREATE TABLE customers AS
SELECT * FROM (VALUES
    (101, 'anna@example.com', '123-45-6789', '4111 1111 1111 1111', 'Call me on +1 (415) 555-1234'),
    (102, 'bob@example.org',  NULL,          NULL,                  'No contact details here'),
    (103, 'not an email',     '987-65-4320', NULL,                  'Wire to DE89370400440532013000')
) t(customer_id, email, ssn, card, note);
```

```sql
SELECT column_name, pii_type, match_count, sample_values, values_scanned, status
FROM pii_scan_table('customers');
```

```text
┌─────────────┬─────────────┬─────────────┬─────────────────────────────────────┬────────────────┬───────────────────┐
│ column_name │  pii_type   │ match_count │            sample_values            │ values_scanned │      status       │
│   varchar   │   varchar   │    int64    │              varchar[]              │     int64      │      varchar      │
├─────────────┼─────────────┼─────────────┼─────────────────────────────────────┼────────────────┼───────────────────┤
│ customer_id │ NULL        │           0 │ []                                  │              0 │ skipped (INTEGER) │
│ email       │ EMAIL       │           2 │ [anna@example.com, bob@example.org] │              3 │ scanned           │
│ ssn         │ US_SSN      │           1 │ [123-45-6789]                       │              2 │ scanned           │
│ card        │ CREDIT_CARD │           1 │ [4111 1111 1111 1111]               │              1 │ scanned           │
│ note        │ IBAN        │           1 │ [DE89370400440532013000]            │              3 │ scanned           │
│ note        │ PHONE       │           1 │ ['+1 (415) 555-1234']               │              3 │ scanned           │
└─────────────┴─────────────┴─────────────┴─────────────────────────────────────┴────────────────┴───────────────────┘
```

Scan only some columns:

```sql
SELECT column_name, pii_type, match_count, status
FROM pii_scan_table('customers', 'email,note');
```

```text
┌─────────────┬──────────┬─────────────┬─────────┐
│ column_name │ pii_type │ match_count │ status  │
│   varchar   │ varchar  │    int64    │ varchar │
├─────────────┼──────────┼─────────────┼─────────┤
│ email       │ EMAIL    │           2 │ scanned │
│ note        │ IBAN     │           1 │ scanned │
│ note        │ PHONE    │           1 │ scanned │
└─────────────┴──────────┴─────────────┴─────────┘
```

`checked_types` records what a `no_match` covers. With only `EMAIL` enabled, the `note` column
holds a phone number and an IBAN but reports `no_match`, and the record shows that only
`EMAIL` was checked:

```sql
SET anofox_pii_enabled_types = 'EMAIL';
SELECT column_name, status, checked_types, ner_model
FROM pii_scan_table('customers', columns := 'email, note');
```

```text
┌─────────────┬──────────┬───────────────┬───────────┐
│ column_name │  status  │ checked_types │ ner_model │
│   varchar   │ varchar  │   varchar[]   │  varchar  │
├─────────────┼──────────┼───────────────┼───────────┤
│ email       │ scanned  │ [EMAIL]       │ NULL      │
│ note        │ no_match │ [EMAIL]       │ NULL      │
└─────────────┴──────────┴───────────────┴───────────┘
```

```sql
RESET anofox_pii_enabled_types;
```

---

## `pii_scan_query`

Canonical name: `anofox_tab_pii_scan_query`. Table function (`TABLE` input).

Single-pass PII scan directly over any subquery or CTE, returning the same 9-column schema as
[`pii_scan_table`](#pii_scan_table).

```text
pii_scan_query((SELECT ...) [, columns := VARCHAR | VARCHAR[]] [, include_values := BOOLEAN]) -> TABLE(...)
```

```sql
SET anofox_pii_enabled_types = 'EMAIL,PHONE';
SELECT column_name, pii_type, match_count
FROM pii_scan_query((SELECT email, note FROM customers WHERE customer_id <= 102),
                    columns := ['email', 'note'])
WHERE pii_type IS NOT NULL
ORDER BY column_name;
RESET anofox_pii_enabled_types;
```

---

## `pii_audit_table`

Canonical name: `anofox_tab_pii_audit_table`. Table function.

Returns one row per PII match in a single streaming pass, with the original and the masked value.
Like `pii_scan_table`, it executes in the caller's own session and transaction via `bind_replace`,
supporting regular tables, views, `TEMP` tables, and uncommitted transaction writes directly.
If any audited column fails to read (for example, a view with a failing cast), the query fails
closed with the underlying DuckDB error rather than skipping the column.

```text
pii_audit_table(table_name VARCHAR [, columns VARCHAR | VARCHAR[]]
                [, id_column := VARCHAR] [, include_values := BOOLEAN]) -> TABLE(
    row_id         BIGINT,
    [<id_column>,]
    column_name    VARCHAR,
    pii_type       VARCHAR,
    original_value VARCHAR,
    masked_value   VARCHAR,
    start_pos      BIGINT,
    end_pos        BIGINT,
    confidence     DOUBLE,
    matched_text   VARCHAR
)
```

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `table_name` | `VARCHAR` | required | The table, view, or `TEMP` table to audit |
| `columns` | `VARCHAR` or `VARCHAR[]` | all columns that hold text: `VARCHAR` (`JSON` included) and nested types with a `VARCHAR` inside (`STRUCT`, `LIST`, `ARRAY`, `MAP`, `UNION`, in any combination), scanned as their `VARCHAR` rendering | Comma-separated column names (quote-aware for names with commas) or a `VARCHAR[]` list, as the second argument or by name (`columns := 'email, note'` or `columns := ['email', 'note']`). Names match case-insensitively; an unknown name is an error. A named column of another type (`BIGINT`, `DATE`, `INTEGER[]`, ...) is cast to `VARCHAR` and scanned |
| `id_column` | `VARCHAR`, named only | none | A column whose value is added after `row_id`, under its own name and type |
| `include_values` | `BOOLEAN`, named only | `true` | When `false`, redacts detected PII in `original_value` and replaces `matched_text` with its `[TYPE]` label so matched raw PII is not emitted. `NULL` is a binder error |

| Column | Type | Description |
|--------|------|-------------|
| `row_id` | `BIGINT` | 1-based row number in the table |
| `<id_column>` | the column's type | Only with `id_column`: the row's identifier |
| `column_name` | `VARCHAR` | The column with the match |
| `pii_type` | `VARCHAR` | The PII type |
| `original_value` | `VARCHAR` | The full cell value, unmasked (raw PII) |
| `masked_value` | `VARCHAR` | The cell value masked with the default strategy |
| `start_pos`, `end_pos` | `BIGINT` | Position of the match in the cell, in UTF-8 bytes |
| `confidence` | `DOUBLE` | Match confidence |
| `matched_text` | `VARCHAR` | The detected text, the part of `original_value` between `start_pos` and `end_pos` (raw PII) |

`original_value` and `matched_text` are raw PII by default, so the audit result contains the PII
it reports unless you pass `include_values := false` (or select only `masked_value` when the
result leaves the trusted environment).

> **Residual risk:** `masked_value` is not proof that a cell is clean. It is the whole cell with
> only the *detected* PII masked: PII that detection misses stays in it, such as a compact phone
> number without a phone keyword (`01511234567`, a documented limit of `PHONE`). A second scan of
> the masked values cannot prove them clean either, as it misses the same values. For columns
> known to hold PII, mask the whole value with [`pii_mask_value`](#pii_mask_value), and review
> free-text columns before you export them.

```sql
SELECT row_id, column_name, pii_type, matched_text, masked_value, start_pos, end_pos
FROM pii_audit_table('customers', 'ssn, note')
ORDER BY row_id, column_name;
```

```text
┌────────┬─────────────┬──────────┬────────────────────────┬────────────────────┬───────────┬─────────┐
│ row_id │ column_name │ pii_type │      matched_text      │    masked_value    │ start_pos │ end_pos │
│ int64  │   varchar   │ varchar  │        varchar         │      varchar       │   int64   │  int64  │
├────────┼─────────────┼──────────┼────────────────────────┼────────────────────┼───────────┼─────────┤
│      1 │ note        │ PHONE    │ +1 (415) 555-1234      │ Call me on [PHONE] │        11 │      28 │
│      1 │ ssn         │ US_SSN   │ 123-45-6789            │ [US_SSN]           │         0 │      11 │
│      3 │ note        │ IBAN     │ DE89370400440532013000 │ Wire to [IBAN]     │         8 │      30 │
└────────┴─────────────┴──────────┴────────────────────────┴────────────────────┴───────────┴─────────┘
```

With `id_column`, every finding carries the customer key, so it joins back to the table:

```sql
SELECT customer_id, column_name, pii_type, masked_value
FROM pii_audit_table('customers', id_column := 'customer_id')
ORDER BY customer_id, column_name;
```

```text
┌─────────────┬─────────────┬─────────────┬────────────────────┐
│ customer_id │ column_name │  pii_type   │    masked_value    │
│    int32    │   varchar   │   varchar   │      varchar       │
├─────────────┼─────────────┼─────────────┼────────────────────┤
│         101 │ card        │ CREDIT_CARD │ [CREDIT_CARD]      │
│         101 │ email       │ EMAIL       │ [EMAIL]            │
│         101 │ note        │ PHONE       │ Call me on [PHONE] │
│         101 │ ssn         │ US_SSN      │ [US_SSN]           │
│         102 │ email       │ EMAIL       │ [EMAIL]            │
│         103 │ note        │ IBAN        │ Wire to [IBAN]     │
└─────────────┴─────────────┴─────────────┴────────────────────┘
```

---

## `pii_audit_query`

Canonical name: `anofox_tab_pii_audit_query`. Table function (`TABLE` input).

Single-pass streaming PII audit directly over any subquery or CTE, returning the same columns as
[`pii_audit_table`](#pii_audit_table) and accepting an optional `mask_strategy` override
(`'redact'`, `'partial'`, `'asterisk'`, `'hash'`, `'none'`).

```text
pii_audit_query((SELECT ...)
                [, columns := VARCHAR | VARCHAR[]]
                [, id_column := VARCHAR]
                [, include_values := BOOLEAN]
                [, mask_strategy := VARCHAR]) -> TABLE(...)
```

```sql
SET anofox_pii_enabled_types = 'EMAIL,PHONE';
SELECT customer_id, column_name, pii_type, masked_value
FROM pii_audit_query((SELECT customer_id, email, note FROM customers),
                     columns := ['email', 'note'],
                     id_column := 'customer_id',
                     mask_strategy := 'partial')
ORDER BY customer_id, column_name;
RESET anofox_pii_enabled_types;
```

---

## `pii_status`

Canonical name: `anofox_tab_pii_status`. Table function.

Lists the registered recognizers. `enabled` tells whether the type is detected under the
current `anofox_pii_enabled_types`; with the default (empty) setting every type except
`POSTAL_CODE` is enabled.

```text
pii_status() -> TABLE(pii_type VARCHAR, recognizer_name VARCHAR, enabled BOOLEAN, pattern_info VARCHAR)
```

```sql
SELECT pii_type, recognizer_name, pattern_info FROM pii_status() ORDER BY pii_type;
```

```text
┌────────────────┬────────────────────────────────┬────────────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│    pii_type    │        recognizer_name         │                                                  pattern_info                                                  │
│    varchar     │            varchar             │                                                    varchar                                                     │
├────────────────┼────────────────────────────────┼────────────────────────────────────────────────────────────────────────────────────────────────────────────────┤
│ API_KEY        │ API Key                        │ AWS/GitHub tokens and high-entropy strings                                                                     │
│ CREDIT_CARD    │ Credit Card                    │ Card brand prefixes (IIN) with Luhn validation                                                                 │
│ CRYPTO_ADDRESS │ Crypto Address                 │ Bitcoin (P2PKH/P2SH/SegWit) and Ethereum                                                                       │
│ DATE_OF_BIRTH  │ Date of Birth                  │ Date after a birth keyword (geb., Geburtsdatum, DOB, born on), real calendar date                              │
│ DE_ID_CARD     │ German ID Card / Passport      │ 9-character document number; check digit or keyword (Personalausweis, Reisepass) required                      │
│ DE_KVNR        │ German Health Insurance Number │ Krankenversichertennummer: letter + 9 digits with check digit, after a keyword (KVNR, Versichertennummer, eGK) │
│ DE_SVNR        │ German Social Insurance Number │ Rentenversicherungsnummer with check digit                                                                     │
│ DE_TAX_ID      │ German Tax ID                  │ 11-digit Steueridentifikationsnummer                                                                           │
│ EMAIL          │ Email                          │ RFC 5322 email pattern                                                                                         │
│ IBAN           │ IBAN                           │ ISO 13616: registered country, its length and MOD-97 checksum                                                  │
│ IP_ADDRESS     │ IP Address                     │ IPv4 and IPv6 formats                                                                                          │
| `LOCATION` | Location | ggml NER model (`anofox_tab_text_ner_model`), LOC entities (cities, countries, regions) |
│ MAC_ADDRESS    │ MAC Address                    │ Colon/hyphen/dot formats; bare hex needs letter+digit                                                          │
│ MISC           │ Miscellaneous Entity           │ ggml NER model distilbert-en only, MISC entities (events, nationalities, products)                         │
| `NAME` | Person Name | ggml NER model (`anofox_tab_text_ner_model`), PER entities; name dictionary fallback |
| `ORGANIZATION` | Organization Name | ggml NER model (`anofox_tab_text_ner_model`), ORG entities (companies, institutions) |
│ PHONE          │ Phone                          │ International (+XX, 00XX) and national (0XX) formats; compact numbers after a phone keyword                    │
│ POSTAL_CODE    │ Postal Code                    │ DE/AT/CH, NL and UK postcodes next to an address (off by default)                                              │
│ UK_NINO        │ UK NINO                        │ UK National Insurance Number format                                                                            │
│ URL            │ URL                            │ HTTP, HTTPS, FTP and FTPS URLs                                                                                 │
│ US_PASSPORT    │ US Passport                    │ Letter + 8 digits                                                                                              │
│ US_SSN         │ US SSN                         │ XXX-XX-XXXX format with area validation                                                                        │
└────────────────┴────────────────────────────────┴────────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
  22 rows                                                                                                                                                3 columns
```

---

## `pii_config`

Canonical name: `anofox_tab_pii_config`. Table function.

Shows the current values of the PII settings. `option_value` is the value exactly as
`current_setting()` and `duckdb_settings()` show it: the mask strategy by its lower-case name
(`SET anofox_pii_default_mask_strategy = 'HASH'` shows `hash`), the confidence as a `DOUBLE`
prints. An empty `anofox_pii_enabled_types` is the default set, all types except `POSTAL_CODE`;
the `description` column says so.

```text
pii_config() -> TABLE(option_name VARCHAR, option_value VARCHAR, description VARCHAR)
```

```sql
SELECT option_name, option_value FROM pii_config();
```

```text
┌──────────────────────────────────┬──────────────┐
│           option_name            │ option_value │
│             varchar              │   varchar    │
├──────────────────────────────────┼──────────────┤
│ anofox_pii_min_confidence        │ 0.5          │
│ anofox_pii_default_mask_strategy │ redact       │
│ anofox_pii_enabled_types         │              │
│ anofox_pii_deep_validation       │ false        │
│ anofox_pii_require_checksum      │ true         │
│ anofox_pii_hash_key              │              │
└──────────────────────────────────┴──────────────┘
```

When `anofox_pii_hash_key` is set to a non-empty secret, `pii_config()` displays `<redacted>`.

---

## `anofox_ner_status`

Canonical name: `anofox_ner_status`. Table function. It has no short alias.

Shows whether the NER model is available and loaded.

```text
anofox_ner_status() -> TABLE(
    onnx_available BOOLEAN,
    model_status   VARCHAR,
    model_path     VARCHAR,
    model_size_mb  DOUBLE,
    status_message VARCHAR,
    backend        VARCHAR,
    max_batch_size UBIGINT,
    ner_available  BOOLEAN
)
```

| Column | Type | Description |
|--------|------|-------------|
| `onnx_available` | `BOOLEAN` | Deprecated alias of `ner_available` (kept at column 0 for backward compatibility) |
| `model_status` | `VARCHAR` | See the status table below |
| `model_path` | `VARCHAR` | Path of the model file |
| `model_size_mb` | `DOUBLE` | Size of the model file |
| `status_message` | `VARCHAR` | A readable description of the state, including unsupported CPU reasons |
| `backend` | `VARCHAR` | `ggml` |
| `max_batch_size` | `UBIGINT` | Largest successfully executed native ggml batch in this process, in windows (0 before inference, at most 32). Cache hits do not increase it. |
| `ner_available` | `BOOLEAN` | `true` when the build includes ggml NER (preferred over `onnx_available`) |

| `model_status` | Meaning |
|----------------|---------|
| `NOT_LOADED` | The model is not loaded yet; the first detection that needs it loads it (and downloads it first when it is not on disk) |
| `DOWNLOADING` | The model is being downloaded |
| `LOADED` | The model is loaded and NER detection runs |
| `FAILED` | Download or loading failed; `status_message` says why |
| `NOT_DOWNLOADED` | The model is not on disk and `anofox_ner_auto_download` is false, so NER detection is skipped. Reported right away, before any detection runs |
| `NOT_AVAILABLE` | The CPU cannot run this ggml build, or NER was not compiled in |

```sql no-run
-- The result depends on the build and on whether the model was downloaded.
SELECT onnx_available, model_status, status_message FROM anofox_ner_status();
```

On a build with ggml, after the model has been loaded, it reports `true`, `LOADED` and
`Model loaded successfully (bert-multi, device: CPU)`.

## NER model

The settings `anofox_ner_model`, `anofox_ner_model_base_url`, `anofox_ner_auto_download`
and `anofox_ner_cache_size` below are deprecated aliases of `anofox_tab_text_ner_model`,
`anofox_tab_text_model_base_url`, `anofox_tab_text_auto_download` and
`anofox_tab_text_cache_size`. Setting an alias warns and synchronizes the replacement;
NER predictions, default model, cache capacity and cache paths are preserved; the
base URL default is now empty, resolving to the same pinned family mirror. Prefer the replacement
names in new queries. `anofox_ner_device` and `anofox_ner_required` remain NER-specific.
If DuckDB promotes warnings to errors, deprecated settings fail before changing NER state.
Use [text model management](12-text.md) to inspect every model or explicitly download one
with automatic downloads disabled. The existing `anofox_ner_status()` schema is unchanged.

`NAME`, `ORGANIZATION`, `LOCATION` and `MISC` are found by a NER model that runs on the ggml CPU backend.
`anofox_tab_text_ner_model` selects it:

| Model | Languages | Entity types | Download | Licence | Hugging Face repository |
|-------|-----------|--------------|----------|---------|-------------------------|
| `bert-multi` (default) | German, English, French, Spanish, Italian, Dutch, Portuguese, Latvian, Arabic, Chinese | PER, ORG, LOC | 161 MiB | AFL-3.0 | `Davlan/bert-base-multilingual-cased-ner-hrl` |
| `distilbert-en` | English | PER, ORG, LOC, MISC | 62 MiB | Apache-2.0 | `elastic/distilbert-base-cased-finetuned-conll03-english` |
| `distilbert-multi` | as `bert-multi` | PER, ORG, LOC | 118 MiB | AFL-3.0 | `Davlan/distilbert-base-multilingual-cased-ner-hrl` |

The multilingual models are the ONNX exports of Davlan's `*-multilingual-cased-ner-hrl` models.
They tag no `MISC` entities, so `MISC` is found only with `distilbert-en`; they also tag dates,
which are not reported (dates of birth are the pattern type `DATE_OF_BIRTH`).

The models are cased: they rely on capital letters to find names. A name written in lower case
(`klaus fischer`, common in form input and chat messages) is not detected as `NAME`, and places
and organizations in lower case are found less reliably. A `no_match` on such a column does not
mean it holds no names.

```sql no-run
-- uses the ggml CPU backend; the default model bert-multi is downloaded on first use
SELECT pii_mask('Mit freundlichen Grüßen Jürgen Schäfer, Allianz Versicherungs-AG, München');
-- Mit freundlichen Grüßen [NAME], [ORGANIZATION], [LOCATION]

-- English-only model (62 MiB, also tags MISC): select it for this connection
SET anofox_tab_text_ner_model = 'distilbert-en';
```

File mirrors must have an empty host or `localhost`; remote hosts and UNC paths
(including encoded leading separators) are rejected at SET and transfer time.
Query interruption also cancels waits for another connection to load or download
the same model. Downloads fail closed if curl cannot enforce the security limits.

- **Language.** `bert-multi` covers German and the other languages of the table. The English
  `distilbert-en` finds names and places in other languages only partly: on German free text it
  takes capitalised nouns for entities and misses German names and companies. On the benchmark in `test/ner_eval` (42 hand-annotated tickets and
  letters, 24 of them German) `bert-multi` finds 93% of the person names at a precision of
  0.94, `distilbert-en` 65% at 0.55; on the German texts alone 87% at 1.00 against 55% at 0.38.
  Review NER results anyway, and do not rely on them alone.
- **Choosing the model.** `anofox_tab_text_ner_model` selects the caller's model.
  Different connections may use different models simultaneously. Switching selection
  takes effect next statement; immutable resources are cached by model ID and revision.
- **Runtime.** A bounded ggml executor pool runs length-bucketed batches of up to 32
  windows (at most 256 tokens each). Total native execution threads are capped by
  the first loading caller's `threads` setting and available physical cores;
  `SET threads=1` before that first load means one
  native thread. Large caller batches split across idle executors; concurrent
  callers can combine partial batches. At most 1024 padded token slots are assigned
  across executors at once. Packed q8_0 projections and q6_K word embeddings share
  one prepared copy backed by mapped safetensors; each executor owns its activation
  arena. Graphs and tensor maps are embedded. Compiled graphs cache by shape and
  bind the current token IDs and masks for every call. The pool budget stays fixed after loading; later thread-setting changes do not
  rebuild it.
  Benchmark results for the previous OpenVINO backend remain in `bench/ner/results/` and are
  not measurements of this backend. The [benchmark runner](../../bench/ner/README.md#windows-and-macos)
  collects ggml candidates on Linux x64, macOS arm64 and Windows x64 in the same JSON schema.
- **Download.** The first detection that needs a model downloads `model.q8_0.safetensors`,
  `vocab.txt` and `config.json` into `~/.duckdb/extensions/anofox/ner/<model>/2/`. Every file is
  checked against the registry size and SHA-256 before atomic rename; corrupt files are repaired in the same download call.
  `anofox_tab_text_model_base_url` defaults to empty (per-family), resolving for NER to
  `https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/`, a pinned commit of
  [datazoo/anofox-ner-models](https://huggingface.co/datazoo/anofox-ner-models). A mirror or
  `file:///absolute/path/to/anofox-ner-models/` with the same layout works too. Legacy ONNX folders are ignored and left untouched.
- **Throughput on bulk scans.** Default all-types `pii_detect` runs NER on every unique
  free-text value (~4.7 ms/row, ~210 rows/s in local benchmarks) vs pattern-only detection
  (~0.6 µs/row, ~8,000× faster). For bulk scans over large unique text columns, restrict
  `anofox_pii_enabled_types` to pattern types (for example `'EMAIL,PHONE,IBAN,CREDIT_CARD'`)
  so no NER inference runs.
- **Access and inspection.** Both download paths require `enable_external_access=true`.
  Cached verified models remain usable when it is false. Transfers permit HTTPS/file,
  at most five HTTPS redirects and 1.2× the registry size; interruption cancels them.
  `text_model_status()` checks existence and exact sizes only. Loading and downloading
  verify SHA-256, so same-size corruption can report ready but fail loading.
- **Offline use.** `SET anofox_tab_text_auto_download = false` turns the download off. NER detection
  is then skipped, the status becomes `NOT_DOWNLOADED`, `NAME` falls back to the name dictionary,
  and the pattern-based types keep working. `pii_scan_table` then reports
  `scanned (NER unavailable)` or `no_match (NER unavailable)` (see [`pii_scan_table`](#pii_scan_table)). To install the model by hand, place
  `model.q8_0.safetensors`, `vocab.txt` and `config.json` in the version-2 model directory;
  the registry hashes must match.
- **Required model.** Without the model, detection goes on silently: `NAME` uses the name
  dictionary, and `ORGANIZATION`, `LOCATION` and `MISC` are not found. Where that is not
  acceptable (a masking job before an export, say), `SET anofox_ner_required = true`: a detection
  that needs the model then raises an error such as `anofox_ner_required is true but the NER
  model is not available (status NOT_DOWNLOADED: ...)`, which names the status and the fix.
  Detections of pattern-based types only are not affected.
- **Device and retries.** `anofox_ner_device` retains its existing SET-time validation (`AUTO` by default; see
  [Configuration: NER](../reference/configuration.md#ner)). A load that fails, for example
  `SET anofox_ner_device = 'GPU'` on ggml, leaves the status `FAILED` with
  `ggml backend: device 'GPU' is not supported; use AUTO or CPU`, and
  detection falls back as above. `SET anofox_ner_device` or `SET anofox_tab_text_ner_model` afterwards
  clears the failure, so the next detection loads the model again:

  ```sql no-run
  SET anofox_ner_device = 'GPU';
  SELECT pii_mask('Customer John Smith called');  -- load fails: dictionary fallback, status FAILED
  SET anofox_ner_device = 'CPU';                  -- status NOT_LOADED again
  SELECT pii_mask('Customer John Smith called');  -- loads the model on the CPU
  ```

  Once the model is loaded it stays loaded: a new device takes effect only in a new process.
- **Platforms.** ggml NER is compiled wherever this extension builds (WebAssembly is excluded),
  including Linux x64, macOS arm64 and Windows x64. `onnx_available` stays true; `backend` is
  `ggml`. CPUs unsupported by the compiled kernels report `NOT_AVAILABLE` with the adapter's
  reason in `status_message`. Both `AUTO` and `CPU` use the CPU.
- **Whole words and priority.** A NER match always covers whole words: a span that the model ends
  inside a word is widened to the word, so masking never leaves part of a word in clear text.
  Where a NER match overlaps a pattern-based match (an IBAN, a card number, an email address, ...),
  the pattern-based match wins, so a guess like `IBAN DE` cannot leave the account number
  unmasked.
- **Codes.** A NER match that is only an ISO 3166-1 country code or ISO 4217 currency code in
  capitals (`DE`, `GB`, `EUR`, `USD`) is dropped: the model tags such codes in master data as
  organizations, and on their own they identify nobody.
- **Confidence.** NER matches below 0.7 are never reported. `anofox_pii_min_confidence`
  (default 0.5) filters on top of that.
- **Long texts.** The model accepts at most 512 tokens, and it misses entities at late
  positions well before that limit. A value longer than 256 tokens (roughly 1,200 characters of
  English text) is therefore split into windows of 256 tokens that overlap by 64 tokens, and the
  entities of all windows are combined, so a name in the signature of a long ticket is found like
  one in its first line. The cost grows linearly with the length: each further 190 tokens
  (roughly 900 characters) is one more model run.
- **Values without words.** NER skips a value that contains no word, where a word is a run of at
  least two letters between spaces or ASCII punctuation, with no digit in it (non-ASCII letters
  such as `ü` count as letters). Hex digests, UUIDs, numbers, amounts and codes such as `A-12`
  are therefore not sent through the model; `Li`, `Müller` and `J. Smith` are.
- **Words and punctuation.** The tokenizer splits words like the reference BERT tokenizer: at
  spaces (also no-break spaces), at ASCII and Unicode punctuation (`„“`, `«»`, `–`, `…`, `¿`)
  and around CJK characters. Quotes and brackets around a name are not part of the match:
  `„Sabine Weiß“` is masked as `„[NAME]“`.
- **Limits.** All-caps text can give fragmented or no results.
- **Name dictionary.** Without the model, and for a text in which the model finds no person,
  `NAME` uses a dictionary of common given names (English and Western European, and several
  hundred German, Austrian and Swiss names). A capitalised given name from the dictionary, plus up
  to two following capitalised words (`Sabine Weiß`, `Klaus-Peter Öztürk`, `Ursula von der Leyen`
  with name particles), is a match with confidence 0.5. Matching is on whole words and handles
  umlauts and accents; a surname alone (`Müller`) or a given name missing from the dictionary is
  not found.

## Throughput

Pattern-based detection is fast: plain regular expressions and checksums. NER is not: each
distinct text runs through the model, which takes in the order of tens of milliseconds per row on
a CPU, so a scan of a million free-text rows takes hours. Results are cached per distinct text
(`anofox_tab_text_cache_size`), which helps only for repeated values. Values without any word (ids,
hashes, numbers) skip the model, and so do values whose letters all lie inside pattern matches
(an email or phone column): the model could only tag text inside those matches, and pattern
matches win over NER spans anyway. Texts longer than 256 tokens take one model run per window.
When `pii_scan_table` runs the NER types over more than 100,000 values, it logs a warning once
with this hint.

To keep large scans fast, leave the NER types out: set `anofox_pii_enabled_types` to the
pattern-based types you need (no `NAME`, `ORGANIZATION`, `LOCATION`, `MISC`), or pass the type to
`pii_mask_column`. Then no model inference runs at all. Use NER on the free-text columns that
need it, or on a sample first.

## Settings

| Setting | Purpose |
|---------|---------|
| `anofox_pii_enabled_types` | Comma-separated list of types to detect; empty means all types except `POSTAL_CODE`. `DEFAULT` stands for that default set (`'DEFAULT,POSTAL_CODE'`). An unknown type is an error. |
| `anofox_pii_require_checksum` | `true` (default): an IBAN or card number must pass its checksum. `false`: values of the right shape that fail it are reported too, at confidence `0.6`, so mistyped account and card numbers are masked as well |
| `anofox_pii_default_mask_strategy` | The strategy of `pii_redact_column(value)` and of `masked_value` in `pii_audit_table`; `none` is rejected |
| `anofox_pii_min_confidence` | Minimum confidence of a match; dictionary name matches have 0.5, pattern matches 1.0 |
| `anofox_pii_deep_validation` | Validate detected phone numbers with the built-in phone module. A match is dropped only when the module can judge the number and finds its length impossible: a number with `+CC` (or the default region's international prefix) for that country, a national number for `anofox_tab_phonenumber_default_region`. A national number in another country's format, such as `0171 1234567` with the default region `US`, cannot be judged and stays a match. A US number without `+` (`212-555-0123`, `1 (212) 555-0123`) is judged as the `+1` number it is, whatever the default region. |
| `anofox_tab_text_auto_download` | Download the NER model on first use |
| `anofox_tab_text_model_base_url` | Verified artifact source, including `file://` mirrors; see [NER configuration](../reference/configuration.md#ner) |
| `anofox_tab_text_ner_model` | The NER model: `distilbert-en`, `distilbert-multi` or `bert-multi` (see [NER model](#ner-model)); set it before the model is loaded |
| `anofox_ner_device` | `AUTO`/`CPU` run on CPU; legacy device values remain accepted at SET but fail at load; setting it retries a failed load |
| `anofox_tab_text_cache_size` | LRU cache size for NER results; 0 disables it |
| `anofox_ner_required` | `true`: a detection that needs the NER model raises an error when the model is not available, instead of falling back to the name dictionary (see [NER model](#ner-model)) |

Types, defaults and details are in [Configuration: PII](../reference/configuration.md#pii).

```sql
SET anofox_pii_enabled_types = 'EMAIL,US_SSN';
SELECT pii_mask('anna@example.com, 123-45-6789, +1 (415) 555-1234') AS masked;
```

```text
┌──────────────────────────────────────┐
│                masked                │
│               varchar                │
├──────────────────────────────────────┤
│ [EMAIL], [US_SSN], +1 (415) 555-1234 │
└──────────────────────────────────────┘
```

```sql
RESET anofox_pii_enabled_types;
```

A mistyped IBAN (last digit wrong) or card number fails its checksum and is left in clear text.
For masking before an export, turn the checksum requirement off. An IBAN must then still have
the length registered for its country, which also decides where it ends; the validation
functions (`pii_is_valid_iban`, ...) stay strict:

```sql
SET anofox_pii_enabled_types = 'IBAN,CREDIT_CARD';
SET anofox_pii_require_checksum = false;
SELECT m.type, m.text, m.confidence
FROM (SELECT unnest(pii_detect('Erstattung auf DE89 3704 0044 0532 0130 01, Karte 4111 1111 1111 1112')) AS m);
```

```text
┌─────────────┬─────────────────────────────┬────────────┐
│    type     │            text             │ confidence │
│   varchar   │           varchar           │   double   │
├─────────────┼─────────────────────────────┼────────────┤
│ IBAN        │ DE89 3704 0044 0532 0130 01 │        0.6 │
│ CREDIT_CARD │ 4111 1111 1111 1112         │        0.6 │
└─────────────┴─────────────────────────────┴────────────┘
```

```sql
RESET anofox_pii_require_checksum;
RESET anofox_pii_enabled_types;
```

The checksum requirement is on by default on purpose: for discovery (`pii_scan_table`, audits)
it keeps random digit runs such as order or invoice numbers from being reported as IBANs or card
numbers. Turn it off only for a masking run, where a false positive costs a masked digit run and
a miss leaks an account number. [Configuration](../reference/configuration.md#an-export-preset)
has a preset for such a run and a query that records the effective settings next to the result.
The same residual risk applies to masking with these settings: a value that is not detected
stays in clear text, so mask columns known to hold PII with
[`pii_mask_value`](#pii_mask_value).

## See also

- [Guide: find and mask PII](../guides/04-pii.md)
- [Architecture: PII detection and local NER engine](../architecture/03-pii-and-ner-engine.md)
- [Configuration: PII](../reference/configuration.md#pii)
- [Network and privacy](../reference/network-and-privacy.md)
- [Conventions](00-conventions.md)
