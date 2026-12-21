> **Architecture (Track 2)** · [Previous: Ch. 01 Extension Architecture](01-extension-architecture.md) · [Architecture Hub](README.md) · [Next: Ch. 03 PII & NER Engine](03-pii-and-ner-engine.md)

# Chapter 02 — Master Data Validation & Parsing

> **What this chapter covers:** How the five master-data modules—Email, Phone, Postal, VAT, and Money—deal with real-world dirty inputs, network uncertainty, C-library thread-safety limits, regional numbering rules, and exact decimal arithmetic without hiding failure modes behind false booleans or floating-point rounding.

---

## 1. The Engineering Problem

Customer and supplier master tables look structured on paper, yet their columns routinely violate textbook assumptions:

- Values copied from Excel, Word, web forms, or East Asian input methods arrive padded with Unicode no-break spaces (`U+00A0`, `U+2007`, `U+202F`), ideographic spaces (`U+3000`), and full-width ASCII forms (`U+FF01..U+FF5E`).
- Network-backed email checks encounter DNS timeouts, greylisting (`4xx`), and hostile mail servers that stream unbounded banners—none of which mean an address is invalid.
- Linking heavy upstream C++ libraries (`libphonenumber` + ICU + protobuf) inflates binary size and breaks cross-platform packaging, while wrapping a C library with global mutable state (`libpostal`) inside DuckDB's multi-threaded executor risks heap corruption unless access is serialized.
- Binary `DOUBLE` arithmetic cannot represent `0.10` or `19.99` exactly and loses unit precision above $2^{53}$, yet financial columns span 0-, 2-, and 3-decimal currencies.

To handle input hygiene consistently before module-specific parsing, `src/include/anofox_text_fold.hpp` provides two zero-dependency primitives shared across modules: `TrimUnicodeSpaces` (strips ASCII whitespace plus `U+00A0`, `U+2007`, `U+202F`) and `FoldFullWidthForms` (folds `U+FF01..U+FF5E` to ASCII and `U+3000` plus no-break spaces to `' '`, with an ASCII fast path that copies directly when all bytes are `< 0x80`).

---

## 2. Email Validation: Three-Stage Funnel & Tri-State Semantics

Implemented in `src/anofox_email.cpp`, `src/anofox_email_dns.cpp`, and `src/anofox_email_smtp.cpp`.

### Conceptual Model

Email deliverability is not a boolean regex question; it is a three-stage funnel of increasing cost and decreasing certainty:

```text
raw email ─▶ TrimUnicodeSpaces ─▶ Stage 1: RE2 Regex + RFC 5321 lengths
                                      │ (valid & mode in {'dns', 'smtp'})
                                      ▼
                                  Stage 2: Reserved-domain gate -> DnsResultCache (300s / 10k)
                                           -> c-ares parallel MX + A/AAAA over poll()/WSAPoll()
                                      │ (valid & mode == 'smtp')
                                      ▼
                                  Stage 3: Non-blocking TCP SMTP state machine (EHLO/MAIL FROM/RCPT TO/QUIT)
                                           clamped to overall deadline + SmtpResponseBudget
```

Configuration is snapshotted once per statement via `StatementSettings<EmailSettingsSnapshot>` (`src/include/anofox_statement_settings.hpp`), and a constant `mode` argument (`'regex'`, `'dns'`, `'smtp'`, or alias `'full'`) is normalized once per chunk (`ValidationModeArgument`). An unknown mode string throws `InvalidInputException` immediately rather than silently marking every row invalid.

### Stage 1: Linear-Time Syntax (`ValidateRegex`)

- **Length caps before regex:** RFC 5321 bounds (`EMAIL_MAX_LENGTH = 254` total, `EMAIL_MAX_LOCAL_LENGTH = 64` local part) are checked in C++ *before* any regex executes—even when the user supplies a custom `anofox_tab_email_regex_pattern`.
- **RE2 instead of `std::regex`:** Every pattern (default or custom) is compiled with `duckdb_re2::RE2` at `SET` time into an immutable `std::shared_ptr<const CompiledEmailPattern>`. Because RE2 guarantees linear-time matching, pathological patterns like `^(a+)+$` cannot stall the DuckDB process. Backreferences and lookaheads are rejected at `SET` time while keeping the previous pattern active.
- **No all-digit TLD:** Because RE2 has no lookahead, `LastLabelIsNumeric` explicitly rejects IP-like domains (`max@10.0.0.1`) in C++ whenever the built-in default pattern is active.

### Stage 2: Async `c-ares` DNS & Positive/Negative Caching (`DnsResolver`)

- **Reserved-domain fast path (`IsReservedMailDomain`):** Before opening a socket, domains matching `localhost`, `example`, `invalid`, `test`, `local` or any subdomain thereof (RFC 6761, RFC 2606, RFC 6762) fail fast with `dns_reserved_domain`. This prevents `user@localhost` from resolving to `127.0.0.1` and passing DNS checks.
- **Process-wide TTL cache (`DnsResultCache`):** Keyed by lower-cased domain with `DNS_CACHE_TTL_SECONDS = 300` and `DNS_CACHE_MAX_ENTRIES = 10000`. At capacity, expired entries are purged first, then the entry closest to expiry is evicted.
  - **Caching invariant (`IsCacheableDnsResult`):** Only *definitive* outcomes are cached—successful resolutions and authoritative negatives (`dns_domain_not_found`, `dns_no_records`, `dns_null_mx`). Transient failures (`dns_timeout`, `dns_server_unreachable`, local socket errors) are **never** cached.
- **Parallel MX + A/AAAA over `poll()`/`WSAPoll()`:** On a cache miss, `ResolveUncached` creates a `c-ares` channel owned by `UniqueHandle` and fires *both* `ares_query_dnsrec(..., ARES_REC_TYPE_MX)` and `ares_getaddrinfo(..., AF_UNSPEC, SOCK_STREAM)` concurrently on the same event loop. The loop uses `poll()` / `WSAPoll()` rather than `select()` to avoid `FD_SETSIZE` descriptor limits when DuckDB has many files open. Total wait time is bounded by `min(timeout_ms * tries, MAX_TIMEOUT_MS = 5000)` (defaults: `timeout_ms = 1000`, `tries = 1`, ranges `[1..5000]` and `[1..10]`).
- **RFC 7505 Null MX handling (`SelectMxHosts`):** MX records are sorted by `(preference, exchange)`. If a domain publishes a Null MX record (`exchange == "."` or empty) and no valid MX host, `ResolveUncached` returns `dns_null_mx` and **refuses** to fall back to A/AAAA addresses. A/AAAA fallback occurs only when MX records are genuinely absent.
- **No raw-domain SMTP fallback:** If DNS resolution fails, both `dns` and `smtp` modes stop at Stage 2 (`stage = 'dns'`); SMTP never probes the raw domain string or loopback addresses directly.

### Stage 3: Non-Blocking SMTP State Machine (`SmtpClient`)

- **Nested deadline clamping:** `SmtpClient::Verify` sets an absolute `overall_deadline = now + min(connect_timeout_ms + read_timeout_ms, MAX_TOTAL_TIMEOUT_MS = 10000)` (defaults: `port = 25`, `connect_timeout_ms = 5000`, `read_timeout_ms = 5000`, `helo_domain = 'duckdb.local'`, `mail_from = 'validator@duckdb.local'`). Every socket operation (`connect`, `send`, `recv`) runs on a non-blocking socket managed by `SocketGuard` (`UniqueHandle`) and waits through `ClampToDeadline(op_timeout, now, overall_deadline)` so a tarpitting MX host cannot exceed the total row budget.
- **Hostile-peer response limits (`SmtpResponseBudget`):** Multi-line SMTP responses (`250-...`) are bounded to `MAX_LINE_BYTES = 8192`, `MAX_RESPONSE_BYTES = 65536`, and `MAX_RESPONSE_LINES = 64`. Exceeding any bound aborts with `smtp_response_too_large` before memory grows unboundedly.
- **Probe sequence without sending mail (plaintext TCP):** Connects to each MX host in preference order over plaintext TCP (default port `25`; **no `STARTTLS` upgrade**) and runs: `2xx` greeting → `EHLO <helo_domain>` → `MAIL FROM:<mail_from>` → `RCPT TO:<email>` → `QUIT`. It never sends `DATA`, though the target email address itself traverses the network unencrypted in `RCPT TO:<email>`.
- **`5xx` short-circuit vs. `4xx` deferral:** A permanent `5xx` refusal on `RCPT TO` returns `smtp_recipient_rejected` and stops querying backup MX hosts immediately (the mailbox does not exist). A temporary `4xx` refusal (`smtp_recipient_deferred`, e.g., greylisting or rate limiting) records an inconclusive outcome.

### Tri-State Outcome Classification (`ClassifyEmailFailure`)

SQL has three-valued logic (`TRUE`, `FALSE`, `NULL`), and `anofox-tabular` uses it deliberately instead of conflating network outages with invalid addresses:

| SQL `valid` | Meaning | `reason` examples |
|---|---|---|
| `TRUE` | Passed all requested stages | `NULL` |
| `FALSE` | **Definite** property of the address (`EmailFailureKind::DEFINITE`) | `empty`, `invalid_format`, `invalid_length`, `dns_reserved_domain`, `dns_domain_not_found`, `dns_no_records`, `dns_null_mx`, `smtp_no_hosts`, `smtp_recipient_rejected` |
| `NULL` | **Inconclusive** lookup (`EmailFailureKind::UNKNOWN`) | `dns_timeout`, `dns_server_unreachable`, `smtp_connect_timeout`, `smtp_read_timeout`, `smtp_overall_timeout`, `smtp_recipient_deferred`, `smtp_response_too_large` |

In `email_validate`, `valid` is `NULL` on inconclusive outcomes while `stage`, `reason`, `mx_hosts`, and `smtp_debug.transcript` remain populated for diagnostics.

---

## 3. Phone Numbers: Clean-Room `libphonenumber` Port

Implemented in `src/anofox_phonenumber.cpp`, `src/anofox_phonenumber_metadata.cpp`, and the generated table `src/anofox_phonenumber_metadata_data.inc`.

### Why Not Link Google's `libphonenumber`?

Google's C++ `libphonenumber` pulls in ICU, Protocol Buffers, and Abseil—multi-megabyte transitive dependencies that frequently clash with DuckDB's own build environment across Linux musl/glibc, macOS arm64, and Windows MSVC. Instead, `anofox-tabular` implements the parsing, validation, matching, and formatting state machines directly in ~1,500 lines of C++17 using DuckDB's bundled RE2 engine, fed by static metadata generated offline from the Python `phonenumbers` package (`scripts/generate_phone_metadata.py`).

### Generated Metadata & Lock-Free Lazy Compilation

`src/anofox_phonenumber_metadata_data.inc` (generated from `phonenumbers` `9.0.43`) embeds plain constant data:

- **`245` geographic regions** (`REGION_COUNT`) + **`9` non-geographic entities** (`NONGEO_COUNT`, region code `NON_GEO_REGION = "001"` for `+800`, `+882`, etc.) in `REGION_METADATA_TABLE`, sorted for `std::lower_bound` lookup.
- **`215` country calling codes** (`COUNTRY_CODE_COUNT`) in `COUNTRY_CODE_TABLE`, each listing its regions with the **main region first** (e.g., `COUNTRY_CODE_REGIONS_1 = {"US", "AG", ..., "CA", ...}` across 25 NANP territories; `COUNTRY_CODE_REGIONS_7 = {"RU", "KZ"}`).
- Each `NumberDesc` stores a 32-bit `LengthMask` (`possible_lengths` and `local_only_lengths`) alongside its RE2 pattern string, allowing O(1) bitmask rejection before running any regex.
- Regexes are **not** compiled at extension load time. `GetCompiledPatterns` maintains one `CompiledSlot` (`std::once_flag` + `std::unique_ptr<CompiledRegionPatterns>`) per region: the first call touching a region compiles its RE2 patterns thread-safely, and every subsequent read is lock-free.

### Parsing Pipeline & NANP Trunk Rules

`PhoneNumberManager::Parse` executes seven deterministic steps:

1. **Unicode folding & blank check:** `FoldFullWidthForms` converts full-width digits/signs and NBSPs to ASCII; blank inputs fail with `EMPTY`.
2. **Label & extension extraction (`SplitPhoneInput`):** Drops leading field labels (`telephone`, `telefon`, `phone`, `mobile`, `mobil`, `cell`, `tel`, `fax`—longest first, also handling RFC 3966 `tel:+1-...`) and splits trailing extension markers (`extension`, `durchwahl`, `ext`, `dw`, `x`, `;ext=`). Rejects any remaining ASCII letters (`INVALID_CHARACTERS`—vanity numbers like `1-800-FLOWERS` are rejected as typos/notes rather than silently mapped to digits) and caps input at `MAX_INPUT_DIGITS = 32` to keep junk columns cheap.
3. **Region hint & default snapshotting:** `NormalizeRegionCode` trims Unicode spaces, upper-cases, and maps `'UK'` → `'GB'`. Every SQL call snapshots `anofox_tab_phonenumber_default_region` (default `'US'`) at bind time into `PhoneBindData` so concurrent `SET` calls cannot change results mid-query.
4. **International vs. national resolution:**
   - Explicit `'+'` numbers ignore `region_hint` and split the 1–3 digit prefix-free calling code (`ExtractCountryCode`, rejecting `+0...` as `INVALID_COUNTRY_CODE`).
   - Numbers without `'+'` check the hint region's IDD prefix (`InternationalPrefixLength`, e.g., `00` in DE, `011` in US) to rewrite `0049...` → `+49...`, or check whether the caller omitted `'+'` before the hint region's own country code (`49 30 1234567` in `DE`).
5. **National (trunk) prefix stripping (`MaybeStripNationalPrefix`):** Matches `national_prefix_for_parsing` at the start of the NSN and drops it (or expands `national_prefix_transform_rule` such as Argentina's `9$1`) *unless* the original matched the general pattern and the stripped candidate does not—and `Parse` rolls back the strip if the stripped length becomes `TOO_SHORT`, `IS_POSSIBLE_LOCAL_ONLY`, or `INVALID_LENGTH`.
   - **NANP (`+1`) trunk rule:** In `REGION_METADATA_TABLE`, `"US"` defines `national_prefix = "1"` and `national_prefix_for_parsing = "1"` with `possible_lengths = 0x00000400` (10 digits) and `local_only_lengths = 0x00000080` (7 digits). Thus `"1-212-555-0123"` strips the leading trunk `1` to the 10-digit NSN `2125550123`, while an 11-digit number starting with `1` is never misread as invalid length.
6. **Multi-region resolution (`ResolveRegionForCountryCode`):** For shared calling codes (`+1`, `+7`, `+44`), checks regions in main-region-first order using `leading_digits` (e.g., KZ `33|7`) or `NumberTypeOf` until a region claims the number.
7. **Possible vs. valid separation:** `TestNumberLength` checks against the calling code's main region (`MIN_NSN_LENGTH = 2`, `MAX_NSN_LENGTH = 17` → `phonenumber_is_possible`); `NumberTypeOf` checks specific range patterns (`PREMIUM_RATE`, `TOLL_FREE`, …, `FIXED_LINE`, `MOBILE` → `phonenumber_is_valid`). Formatting (`E164`, `INTERNATIONAL`, `NATIONAL`, `RFC3966` with `;ext=`) uses the country code's main-region layout rules and refuses invalid numbers (`IsValidNumber()` required).

### Why Unknown Regions Return `NULL`

`PhoneNumberManager::IsValid`, `IsPossible`, and `IsValidForRegion` return `std::optional<bool>`. Whenever `parts.CannotJudge()` is true—meaning `reason` is `UNSUPPORTED_REGION` (e.g., passing `'XX'` as `region_hint`) or `UNSUPPORTED_COUNTRY_CODE` (an unassigned calling code)—the SQL function emits **`NULL`**, not `FALSE`. Returning `FALSE` when the extension lacks metadata would silently mislabel valid foreign numbers or typoed region codes as malformed phone numbers. Likewise, when a national number fails in the implicit default region because no region hint was supplied, `ReportedReason()` reports `REGION_MISSING` to guide the caller.

---

## 4. Postal Addresses: `libpostal` Serialization & Bundle Lifecycle

Implemented in `src/anofox_postal.cpp` and `src/include/anofox_postal_path.hpp`.

### Thread-Safety Trade-Off: Global Mutex Serialization

`libpostal` is a C library backed by global CRF parser and language-classifier state initialized via `libpostal_setup*()` and queried via `libpostal_parse_address()` / `libpostal_expand_address()`. Its runtime state is not safe for concurrent multi-threaded execution from DuckDB worker threads.

`PostalManager` enforces thread safety with two mutexes in a strict lock hierarchy:

1. **`init_lock`** serializes data downloads, directory changes (`SetDataDirectory` rejects changes after initialization), status queries, and lazy setup.
2. **`postal_lock`** serializes every `libpostal_parse_address`, `libpostal_expand_address`, setup, and teardown call.

**Lock-ordering invariant:** `Initialize` acquires `init_lock` first, then `postal_lock`; `ParseAddress` and `ExpandAddress` acquire *only* `postal_lock` and never `init_lock`. Deadlocks are impossible, and `UniqueHandle` / `ExpansionArrayGuard` ensure `libpostal_address_parser_response_destroy` and `libpostal_expansion_array_destroy` run even if string allocation throws.

**Trade-off:** Multi-threaded DuckDB scans calling `postal_parse_address` serialize through `postal_lock`. We deliberately accept single-threaded throughput inside `libpostal` rather than risking data races or allocating per-thread ~3 GB RSS model replicas.

### Lazy ~500 MB Bundle Lifecycle & Safe Extraction

- **Directory resolution (`ResolvePostalDataDirectory`):** Defaults to `~/.duckdb/extensions/libpostal` (`DEFAULT_POSTAL_DIR`) so every working directory shares one ~500 MB copy. While the setting remains at its default, an existing complete copy in the legacy working-directory path `.duckdb/extensions/libpostal` is still honored without re-downloading. Completeness is defined by the presence of both `language_classifier/language_classifier.dat` and `address_parser/address_parser_phrases.dat`.
- **Lazy non-NULL trigger:** `PostalParseAddressFunction` and `PostalExpandAddressFunction` check `EnsureInitialized` only on the first **non-NULL** row in a chunk, so queries over NULL-only columns never download data. When `anofox_tab_postal_auto_download` is `false` (default `true`), missing data raises an actionable `IOException` unless `postal_load_data()` was called explicitly. Internal callers like `text_match_records` use `TryParseAvailable`, which abstains cleanly (`return false`) when data is absent instead of triggering a download.
- **Download & shell-free extraction:** `LoadDataInternal` downloads three archives (`language_classifier.tar.gz`, `libpostal_data.tar.gz`, `parser.tar.gz`) from S3 via `libcurl` with `5` attempts, exponential backoff (`2s, 4s, 8s, 16s`), 10s connect / 300s total timeouts, strict TLS peer/host verification, and OS CA bundle resolution (`src/anofox_curl_ca.cpp`). Unlike the text/NER model runtime (`src/anofox_text_runtime.cpp`), postal downloads rely on HTTPS TLS certificate/hostname verification only—they perform **no SHA-256 artifact digest check** and do **not** check DuckDB's `enable_external_access` setting (use `SET anofox_tab_postal_auto_download = false` and pre-provision `anofox_tab_postal_data_path` for air-gapped environments). Extraction spawns `tar -xzf <archive> -C <dir>` directly through `posix_spawnp` (no shell!) after `ValidateExtractionPath` rejects control characters and quotes.
- **Staged setup rollback:** `Initialize` tracks three stage booleans (`core_ready`, `parser_ready`, `classifier_ready`). If any of the three `libpostal_setup*` stages fails, `TeardownInitializedStages()` tears down exactly the completed stages so a later retry starts from a clean state.
- **Repeated label preservation:** `libpostal` can emit the same label twice (e.g., two `road` segments in Dutch addresses). `PostalParseAddressFunction` joins repeated components for the 6 output struct fields (`house_number`, `road`, `city`, `state`, `postcode`, `country`) with `' '` in emission order rather than letting the last segment overwrite earlier ones.

### Non-Windows Build Constraint

`libpostal` does not build cleanly on Windows MSVC (and is skipped in CI jobs setting `ANOFOX_TABULAR_NO_LIBPOSTAL=1`). `CMakeLists.txt` sets `HAVE_LIBPOSTAL=0`, conditionally excluding `RegisterPostalOptions` and `RegisterPostalFunctions` from `LoadInternal` so no broken stub functions appear in the catalog.

---

## 5. VAT Validation: 28 Countries, 16 Check-Digit Algorithms

Implemented in `src/anofox_vat.cpp`, `src/anofox_vat_country.cpp`, and `src/anofox_vat_checksum.cpp`.

### Prefix Normalization & EU vs. UK Split

`VATRegistry` covers **28 countries** across **29 prefix entries**—all 27 EU member states plus the United Kingdom under two separate prefixes: `GB` (Great Britain) and `XI` (Northern Ireland, own prefix since 2021, `is_eu_member = false`). Two subtle mapping invariants live in `VATRegistry`:

- **Greece (`EL` ↔ `GR`):** `ConvertVATToISO` maps VAT prefix `EL` to ISO code `GR`, and `vat_format(..., 'iso')` converts `GR` back to `EL`.
- **`GB` and `XI` are never aliased:** Mapping `GB` and `XI` onto a single ISO entry would corrupt `vat_format('GB...', 'iso')` into `'XI...'`, so both exist as independent entries in `countries_`.

Inputs pass through `FoldFullWidthForms` first (so East Asian full-width Latin/digit input isn't stripped as non-ASCII), then strip all non-alphanumeric characters and upper-case (`NormalizeVAT`). Anchored `std::regex` syntax patterns are precompiled once in the `VATRegistry` constructor.

### Honest Check-Digit Coverage & Fail-Closed Design

Rather than shipping unverified checksum formulas copied from stale blog posts, `src/anofox_vat_checksum.cpp` implements **16 verified check-digit algorithms** and sets `has_checksum = true` *only* for those 16 countries:

| Country | Algorithm Implemented (`src/anofox_vat_checksum.cpp`) |
|---|---|
| **AT** | `'U'` + 8 digits; weights `1,2,1,2,1,2,1` with doubled digit-sums; `(96 - total) mod 10` |
| **BE** | 10 digits; `last_2 == 97 - (first_8 mod 97)` |
| **DE** | 9 digits; ISO 7064 MOD 11,10 |
| **DK** | 8 digits; weights `2,7,6,5,4,3,2,1`; `total mod 11 == 0` |
| **ES** | Personal NIF (`number mod 23` letter table), NIE (`X/Y/Z` → `0/1/2` + NIF), CIF (Luhn-style over 7 middle digits) |
| **FI** | 8 digits; weights `7,9,10,5,8,4,2`; `(11 - total mod 11) mod 11`, remainder `1` invalid |
| **FR** | 2-char key + 9-digit SIREN; numeric keys checked via `(12 + 3 * (SIREN mod 97)) mod 97`; alphanumeric keys accepted by syntax |
| **GR** | 9 digits; weights `256,128,64,32,16,8,4,2`; `total mod 11 mod 10` |
| **IE** | Old-style, new-style 8-char, and 9-char (`+ 9 * extra`) weighted mod-23 alphabet `WABCDEFGHIJKLMNOPQRSTUV` |
| **IT** | 11 digits; Luhn-style (odd 0-based positions doubled) |
| **LU** | 8 digits; `last_2 == first_6 mod 89` |
| **NL** | 9 digits + `'B'` + 2 digits; accepts legacy BSN mod-11 OR post-2020 ISO 7064 MOD 97-10 over `"NL" + digits` |
| **PL** | 10 digits; weights `6,5,7,2,3,4,5,6,7`; `total mod 11` |
| **PT** | 9 digits; weights `9..2`; `(11 - total mod 11) mod 11 mod 10` |
| **SE** | 12 digits ending in `01`; Luhn over first 10 digits |
| **SI** | 8 digits; weights `8..2`; `(11 - total mod 11) mod 11 mod 10` |

The remaining 13 prefixes (`BG`, `CY`, `CZ`, `EE`, `GB`, `XI`, `HR`, `HU`, `LT`, `LV`, `MT`, `RO`, `SK`) explicitly set `has_checksum = false` and are validated by syntax only. As a defense-in-depth invariant, if any country ever sets `has_checksum = true` without a matching branch in `IsValidChecksum`, the function **fails closed** (`return false`). `vat_validate` exposes exact rejection causes: `empty`, `missing_prefix`, `unsupported_country`, `invalid_format`, and `checksum_mismatch`.

---

## 6. Money: Exact `DECIMAL(18,3)` Currency-Tagged Arithmetic

Implemented in `src/anofox_money.cpp`, `src/anofox_money_currency.cpp`, and `src/include/anofox_money.hpp`.

### Representation & Why Floating Point Fails

Representing monetary amounts as IEEE 754 `DOUBLE` fails on three axes: decimal fractions like `0.10` incur binary representation error, `NaN`/`±Inf` can silently enter sums, and integers above $2^{53}$ ($\approx 9 \times 10^{15}$) lose low digits.

`anofox-tabular` represents money as `STRUCT(amount DECIMAL(18,3), currency VARCHAR)`:

- **Physical layout:** DuckDB stores `DECIMAL(18,3)` as a signed `int64_t` scaled by `MONEY_SCALE_FACTOR = 1000` (`MONEY_WIDTH = 18`, `MONEY_SCALE = 3`, `MONEY_MAX_SCALED = 999999999999999999LL`). Every valid money amount is an exact integer count of milli-units, so `NaN` and `±Inf` are unrepresentable by construction.
- **Currency coverage:** `CurrencyRegistry` (immutable C++11 magic-static singleton in `src/anofox_money_currency.cpp`) registers **38 ISO 4217 currencies** covering 0-decimal (`JPY`, `ISK`, `KRW`), 2-decimal (`USD`, `EUR`, `GBP`, `CHF`, etc.), and 3-decimal (`KWD`, `BHD`) minor units. Every currency's `subunit_to_unit` (`1`, `100`, or `1000`) divides `1000` evenly.

### Arithmetic, Conversion & Vectorization Invariants

- **Exact overload precedence:** `money(amount, currency)` registers two overloads: `(DECIMAL(18,3), VARCHAR)` and `(DOUBLE, VARCHAR)`. SQL decimal literals like `money(19.99, 'USD')` bind straight to `AnofoxMoneyDecimalFunction` without ever passing through `DOUBLE`.
- **Split-part `DOUBLE` conversion (`ScaledFromDouble`):** When a `DOUBLE` arrives, multiplying `amount * 1000.0` directly corrupts low digits above $2^{53}$ (`123456789012345` became `...344.992`). `ScaledFromDouble` rejects non-finite values, splits `integer_part = std::trunc(amount)` and `fraction = amount - integer_part` (both exact in IEEE 754), scales them separately, rounds the fractional part half away from zero (`std::llround`), and verifies bounds against `±MONEY_MAX_SCALED`.
- **Overflow-checked integer math:** `CheckedAddScaled`, `CheckedSubtractScaled`, and `ScaledFromCents` use DuckDB's `TryAddOperator` / `TrySubtractOperator` / `TryMultiplyOperator` plus `CheckScaledRange`, throwing `OutOfRangeException` instead of wrapping. `CheckedMultiplyFactor` multiplies in `long double`, bounds-checks against `±MONEY_MAX_SCALED`, and rounds half away from zero via `llroundl`.
- **Strict currency safety:** Binary operations (`money_add`, `money_subtract`) enforce `CurrencyCIEquals` in `IterateBinaryMoneyOp` and throw `InvalidInputException` on mismatched currencies (`USD` + `EUR`). Codes are canonicalized to uppercase ISO on construction, while comparisons remain case-insensitive so manually constructed structs behave consistently.
- **NULL propagation & dictionary vectors (`ExtractMoneyStruct`):** A money struct with a NULL `amount` or NULL `currency` child is treated as NULL (`RowIsValid`). If the incoming `STRUCT` vector is a `DICTIONARY_VECTOR` (common after a filter or inside `TRY()`), `ExtractMoneyStruct` flattens it before reading child vectors so a dictionary index `>= count` never indexes past a unified constant child.
- **Formatting (`FormatMoneyAmount`):** Rounds half away from zero to the currency's ISO minor-unit decimals (`0`, `2`, or `3`). Styles are case-insensitive `'symbol'` (localized separators + sign before leading symbol: `-$42.50`), `'long'` (localized amount + full English name), and `'code'` (canonical dot decimal, no grouping + ISO code); unknown styles throw `InvalidInputException`.

---

## 7. Source Map

| File | Key Symbols & Role |
|---|---|
| `src/include/anofox_text_fold.hpp` | `TrimUnicodeSpaces`, `FoldFullWidthForms`, `NoBreakSpaceLength` |
| `src/anofox_email.cpp` | `ValidateRegex`, `LastLabelIsNumeric`, `ClassifyEmailFailure`, `EmailConfig`, `StatementEmailSettings`, `RegisterEmailOptions` |
| `src/anofox_email_dns.cpp`, `src/include/anofox_email_dns.hpp` | `DnsResolver`, `DnsResultCache`, `IsReservedMailDomain`, `SelectMxHosts`, `IsCacheableDnsResult`, `c-ares` `poll()` loop |
| `src/anofox_email_smtp.cpp`, `src/include/anofox_email_smtp.hpp` | `SmtpClient`, `SmtpResponseBudget`, `ClampToDeadline`, `AttemptHost`, non-blocking TCP state machine |
| `src/anofox_phonenumber.cpp` | `PhoneNumberManager`, `SplitPhoneInput`, `MaybeStripNationalPrefix`, `ResolveRegionForCountryCode`, `NumberTypeOf`, `PhoneBindData` |
| `src/anofox_phonenumber_metadata.cpp`, `src/anofox_phonenumber_metadata_data.inc` | `CountryMetadata`, `GetCompiledPatterns` (`std::call_once`), generated `phonenumbers 9.0.43` tables (`245` regions, `9` non-geo, `215` calling codes) |
| `src/anofox_postal.cpp`, `src/include/anofox_postal_path.hpp` | `PostalManager` (`init_lock` / `postal_lock`), `LoadDataInternal`, `ExtractTarball` (`posix_spawnp`), `ResolvePostalDataDirectory`, `TryParseAvailable` |
| `src/anofox_vat.cpp`, `src/anofox_vat_country.cpp`, `src/anofox_vat_checksum.cpp` | `VATRegistry`, `NormalizeVAT`, `SplitVAT`, `EL↔GR` & `GB`/`XI` handling, 16 check-digit algorithms |
| `src/anofox_money.cpp`, `src/anofox_money_currency.cpp`, `src/include/anofox_money.hpp` | `CurrencyRegistry` (38 ISO 4217 currencies), `ScaledFromDouble`, `ScaledFromCents`, `CheckedAddScaled`, `CheckedMultiplyFactor`, `ExtractMoneyStruct`, `FormatMoneyAmount` |

> **See in practice**
> - **Track 1 Guide:** [07 Clean a Customer Master](../guides/07-customer-master-data.md)
> - **API Pages:** [01 Email](../api/01-email.md) · [02 Postal](../api/02-postal.md) · [03 Phone](../api/03-phone.md) · [04 Money](../api/04-money.md) · [05 VAT](../api/05-vat.md)
> - **Tests:** [anofox_email_network_safety.test](../../test/sql/anofox_email_network_safety.test) · [anofox_email_unknown_outcome.test](../../test/sql/anofox_email_unknown_outcome.test) · [test_email_internal.cpp](../../test/cpp/test_email_internal.cpp) · [test_phone_parity.py](../../python/tests/test_phone_parity.py) · [test_postal_path.cpp](../../test/cpp/test_postal_path.cpp) · [anofox_vat_checksum.test](../../test/sql/anofox_vat_checksum.test) · [anofox_money_decimal.test](../../test/sql/anofox_money_decimal.test)
