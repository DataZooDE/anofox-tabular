> **Architecture (Track 2)** · [Previous: Ch. 02 Master Data & Parsing](02-master-data-and-parsing.md) · [Architecture Hub](README.md) · [Next: Ch. 04 Data Quality & Integration Contract](04-data-quality-and-contract.md)

# Chapter 03 — PII Detection, Normalization & Local NER Engine

> **What this chapter covers:** How `anofox-tabular` finds and masks personal data inside unstructured UTF-8 text without corrupting multi-byte offsets, why deterministic recognizers use strict checksum and context gates, how local CPU transformer inference (`ggml`) shares weights and pins its thread budget without starving DuckDB workers, and what guarantees govern overlap resolution and masking.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../assets/pii-pipeline-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="../assets/pii-pipeline-light.svg">
  <img alt="Multi-stage PII pipeline: UTF-8 offset-preserving normalization, pattern-first deterministic recognizers with short-circuit to optional local ggml NER pool, two-pass overlap resolution, and masking strategies" src="../assets/pii-pipeline-light.svg" width="880">
</picture>

---

## 1. The Engineering Problem

Detecting PII inside free-text columns—support tickets, insurance claim notes, email threads, CRM comments—fails in two symmetric ways if built naively:

- **False negatives from dirty typography:** PDFs, Word documents, and spreadsheets separate digit groups with Unicode no-break spaces (`U+00A0`), figure spaces (`U+2007`), thin spaces (`U+2009`), or narrow no-break spaces (`U+202F`). Mail clients hard-wrap a 22-character German IBAN across two lines. Plain ASCII regexes miss all of them—yet normalizing text by mutating the string breaks every downstream `[start_pos, end_pos)` slice in UTF-8!
- **False positives from lookalikes:** Claims notes are packed with invoice dates, 9-digit order numbers, 10-character article codes, URL query strings, and hexadecimal hashes. Flagging bare dates or bare 9-digit integers turns masking into data destruction.
- **Unbounded ML overhead inside a SQL engine:** Running a transformer model on every cell of a table—including pure email columns, UUID columns, and 4 KB ticket bodies—both kills throughput and degrades recall at late token positions unless deterministic recognizers short-circuit NER and long inputs are windowed.

`anofox-tabular` solves this with a two-phase pipeline (`src/anofox_pii.cpp`, `src/anofox_pii_recognizers_extra.cpp`, `src/anofox_ner.cpp`, `src/anofox_ner_ggml.cpp`, `src/anofox_text_runtime.cpp`): offset-preserving normalization, pattern-first deterministic detection with checksum/context gates, optional bounded CPU NER inference, two-pass $O(n \log n)$ overlap resolution, and invariant-checked masking.

---

## 2. Offset-Preserving Normalization (`SpaceFoldedText`)

Every match in `PIIMatch` carries exact UTF-8 byte offsets `[start_pos, end_pos)` into the **original** input string so `pii_detect` reports accurate spans and `pii_mask` splices replacements cleanly in one linear pass.

### Unicode Space Folding Without Shifting Offsets

`SpaceFoldedText` (`src/anofox_pii.cpp`) scans the input once for non-ASCII Unicode space separators (Unicode category `Zs` via `UnicodeSpaceLengthAt`):

- 2-byte UTF-8: `U+00A0` (NO-BREAK SPACE)
- 3-byte UTF-8: `U+1680`, `U+2000`–`U+200A` (including `U+2007` FIGURE SPACE and `U+2009` THIN SPACE), `U+202F` (NARROW NO-BREAK SPACE), `U+205F`, and `U+3000` (IDEOGRAPHIC SPACE)

When no separator needs folding, `offsets_` remains empty and `Text()` returns a zero-copy reference to `original_`. When folding occurs, each 2- or 3-byte separator collapses to a single ASCII `' '` (`0x20`) in `folded_`, while `offsets_[i]` stores the exact byte offset in `original_` for every byte `i` of `folded_` (plus a trailing `original_.size()` sentinel). After any deterministic recognizer runs on `folded.Text()`, `folded.MapToOriginal(match)` remaps:

```cpp
match.start_pos = offsets_[match.start_pos];
match.end_pos   = offsets_[match.end_pos];
match.matched_text = original_.substr(match.start_pos, match.end_pos - match.start_pos);
```

### Single-Linebreak Wrapped IBAN & Credit Card Reconstruction

When the input contains `\r` or `\n`, `DetectPatterns` constructs a second `SpaceFoldedText(text, /*fold_line_breaks=*/true)`. Each single line break (`\n`, `\r\n`, or `\r`) together with adjacent spaces/tabs collapses into one `' '`, and its position in `folded_` is recorded in `line_breaks_`. **Blank lines (two consecutive line breaks) are preserved as paragraph boundaries and never folded.**

Line-wrap reconstruction (`AddWrappedMatches`) obeys three strict anti-false-positive invariants:

1. **Checksum-backed types only (`JoinsWrappedLines`):** Enabled *only* for `IBAN` (MOD-97 + country length) and `CREDIT_CARD` (Luhn + IIN brand prefix). Phone numbers lack a checksum and are never joined across lines.
2. **Exactly one line break:** `wrapped.LineBreaksIn(match.start_pos, match.end_pos)` must equal `1` (checked via binary search over `line_breaks_`), and the remapped span must not overlap any single-line match.
3. **Never combined with relaxed checksums:** `AddWrappedMatches` runs only validated `FindMatches`, never `FindChecksumFailures`. Without a valid checksum, two unrelated numbers on adjacent lines would merge into false positives.

---

## 3. Deterministic Recognizers & Anti-False-Positive Gates

`PIIEngine` registers **22 `PIIType` categories** (18 deterministic pattern types + 4 NER types: `NAME`, `ORGANIZATION`, `LOCATION`, `MISC`). Every type except `POSTAL_CODE` (`IsOptInPIIType`) runs by default unless restricted via `anofox_pii_enabled_types` or a per-call type filter.

### Checksum-Gated Financial Identifiers

- **Credit cards (`CreditCardRecognizer`):** Instead of a loose 13–19 digit regex, `ScanCardChains` tokenizes digit groups separated by uniform separators (`' '`, `'-'`, `'.'`). For `'-'` and `'.'`, only the *whole* chain is tested so dotted version numbers or hyphenated IDs don't emit sub-slices. Separated chains must match realistic card groupings (4-digit first group, 3–6 digits in middle groups, 1–6 in the last). Every candidate must pass **both** `HasCardBrandPrefix` (exact IIN ranges and brand-specific issued lengths for Visa, Mastercard `51-55`/`2221-2720`, Amex `34`/`37` length 15, Discover, Maestro, JCB, Diners Club, UnionPay) **and** `LuhnCheck`.
- **IBAN (`IBANRecognizer`):** Every candidate must match **both** the exact country length in `IBANRecognizer::RegisteredLength` (**88 countries** from the SWIFT IBAN registry in `src/anofox_pii_recognizers_extra.cpp`) **and** ISO 7064 **MOD-97** (`Mod97Check`). If a greedy regex captures trailing numbers after a spaced IBAN, `FindMatches` trims trailing separator groups until a valid registered-length MOD-97 IBAN emerges.
- **Relaxed checksum mode (`anofox_pii_require_checksum = false`):** For auditing mistyped account or card numbers, `CreditCardRecognizer::FindChecksumFailures` and `IBANRecognizer::FindChecksumFailures` still require the brand prefix/length or SWIFT registered country length, reporting checksum failures at lowered confidence `CHECKSUM_FAILURE_CONFIDENCE = 0.6`.

### Bare 9-Digit Exclusion (`USSSNRecognizer`)

`USSSNRecognizer` matches only `XXX-XX-XXXX` or `XXX XX XXXX` (requiring matching `-` or `' '` separators) and rejects invalid area numbers (`000`, `666`, `900–999`), group `00`, and serial `0000`. **Bare 9-digit integers are intentionally excluded** because contract numbers, policy numbers, order IDs, and claim numbers share the exact same 9-digit shape.

### German Context-Gated & Checksummed Recognizers (`src/anofox_pii_recognizers_extra.cpp`)

Built for European enterprise and insurance text, four recognizers combine structure, check digits, and a bounded context gate (`KeywordPrecedes`: scans up to `KEYWORD_WINDOW = 80` bytes before the candidate, checks whole-word boundaries so `"Gebühr"` never triggers `"geb"`, bounds filler words and byte gaps, and forbids intervening digits or clause delimiters):

| Type | Structure & Validation | Context Gate |
|---|---|---|
| **`DATE_OF_BIRTH`** | `DD.MM.YYYY`, `DD.MM.YY` (century rule via `TwoDigitBirthYear`), `YYYY-MM-DD`, `DD/MM/YYYY`, or German/English month names (`12. März 1985`, `March 12, 1985`); real calendar date in `[1900-01-01, today]` | **Mandatory:** birth keyword (`geb.`, `Geburtsdatum`, `geboren`, `DOB`, `born`, …) within 3 words / 40 bytes, no `.,;!?\n\r` or digit in between. Plain invoice dates never match. |
| **`DE_SVNR`** | German pension number: 2-digit area (`!= 00`), `DDMMYY` (`DD 1..31`, `MM 1..12`), uppercase birth-name initial (`A=01..Z=26`), 2-digit serial, check digit via weights `2,1,2,5,7,1,2,1,2,1,2,1` digit-sum mod 10 | None (12-char structure + date + weighted check digit is sufficiently specific) |
| **`DE_KVNR`** | German health insurance number: `[A-Z][0-9]{9}`, letter expanded to `01..26` + 8 digits weighted alternately `1, 2`, digit-sum mod 10 check digit | **Mandatory:** keyword (`KVNR`, `Krankenversichertennummer`, `Versichertennummer`, `eGK`, `health insurance number`, …) within 3 words / 40 bytes—because 1 in 10 article/order numbers pass a mod-10 digit by chance. |
| **`DE_ID_CARD`** | German Personalausweis / Reisepass: restricted 27-char alphabet (`CFGHJKLMNPRTVWXYZ0-9` — no vowels, no `B, D, Q, S`), leading letter, at least one digit; 10-char form checks ICAO 9303 weights `7,3,1` mod 10 | **Conditional:** 10-char checked form needs no keyword; 9-char form *without* check digit requires an ID/passport keyword (`Personalausweis`, `Ausweis`, `Reisepass`, `Passport`, …) within 3 words / 30 bytes. |
| **`POSTAL_CODE`** *(opt-in)* | DE (5-digit), AT/CH (4-digit), NL (`1234 AB` excluding `SA`/`SD`/`SS`), UK outward/inward | Requires address context (keyword `PLZ`/`ZIP`, street suffix + house number, or capitalized town name filtered against `IsQuantityWord` like `"Stück"`, `"Euro"`). |

`DETaxIDRecognizer` (11-digit *Steueridentifikationsnummer*) uses Germany's official ISO-style digit-frequency and check-digit rule; `PhoneRecognizer` supports optional `anofox_pii_deep_validation = true`, delegating to `PhoneNumberManager` to reject impossible lengths while remaining permissive when a region cannot be judged.

### Email Performance & URL Userinfo vs. Query-Email Precedence

- **Linear-time `@`-anchored email scanning (`EmailRecognizer::FindMatches`):** Running `std::regex` across raw text scales quadratically on long base64 attachments. `EmailRecognizer` jumps directly to each `'@'`, scans backward over valid local-part bytes, and runs `match_continuous` within `EMAIL_DOMAIN_MAX_BYTES = 3 * 253` bytes. Crucially, `IsEmailLocalByte` **stops at URL delimiters** (`/`, `?`, `#`, `&`, `=`) even though RFC 5322 permits some of them—so `?email=max@web.de&id=7` extracts `max@web.de`, not `email=max@web.de`.
- **URL vs. embedded email precedence (`ResolveOverlaps`):** When both `URL` and `EMAIL` are enabled:
  - A URL carrying an email in its path or query (`https://shop.example.com/unsubscribe?email=max@web.de`) **yields to the `EMAIL` match**, so the address is reported, hashed, and masked consistently with standalone CRM emails while preserving the URL host/path structure.
  - **Security override for URL userinfo:** If the URL *authority* (between `://` and the first `/`, `?`, or `#`) contains `'@'` (`https://user:password@host/path`), the URL **never yields**. The entire URL remains one `URL` match so embedded credentials are masked as a unit and neither username nor password leaks—even if the query string also contains an email address.

### Explicit Non-Goals: GDPR Article 9 Special Categories

Deterministic patterns and CoNLL/WikiNER-style token classifiers intentionally do **not** detect GDPR Article 9 special categories of personal data (health conditions/diagnoses, religious or philosophical beliefs, political opinions, racial or ethnic origin, trade-union membership, sexual orientation, genetic or biometric narratives). Those categories are contextual and semantic rather than lexical spans; workflows requiring Art. 9 screening should layer domain classifiers or `semantic_check` backed by a **local** `anofox-decide` model (note that `semantic_check` has no `allow_remote` guard and transmits all non-NULL values to whichever model `anofox_decide_model` is configured to—never point it at a hosted third-party API when screening Art. 9 data without a DPA).

---

## 4. Local NER Engine (`ggml` CPU Pool & Windowing)

Implemented in `src/anofox_ner.cpp`, `src/anofox_ner_ggml.cpp`, `src/anofox_text_registry.inc`, and the shared runtime `src/anofox_text_runtime.cpp`.

### Shipped Quantized Models & Label Policy

`src/anofox_text_registry.inc` pins three `q8_0` safetensors models with exact byte sizes and SHA-256 digests:

| Model (`anofox_tab_text_ner_model`) | Languages | Weights Size | Licence | `token_type_ids` | Reported Labels |
|---|---|---|---|---|---|
| `bert-multi` *(default)* | `ar, de, en, es, fr, it, lv, nl, pt, zh` | 161 MB | AFL-3.0 | `true` | `PER`, `ORG`, `LOC` |
| `distilbert-multi` | `ar, de, en, es, fr, it, lv, nl, pt, zh` | 118 MB | AFL-3.0 | `false` | `PER`, `ORG`, `LOC` |
| `distilbert-en` | `en` | 63 MB | Apache-2.0 | `false` | `PER`, `ORG`, `LOC`, `MISC` |

Although the two multilingual models emit `B-DATE`/`I-DATE` logits, `IsReportedNEREntityType` (`src/include/anofox_ner.hpp`) intentionally maps them to `O`: birth dates are handled deterministically by `DateOfBirthRecognizer` so ordinary calendar dates in prose do not trigger false redactions.

### Two Pre-Inference Short-Circuits

Running transformer inference costs milliseconds per row; skipping non-linguistic inputs saves orders of magnitude:

1. **Pattern-coverage skip (`DetectPatterns` → `HasLetterOutside`):** Phase 1 runs all deterministic recognizers first. Because Phase 2 drops any NER match overlapping a pattern match, if no alphabetic/ideographic character exists *outside* the already-matched pattern spans (e.g., `"max.mustermann@example.com"` or `"+49 30 12345678"`), `run_ner` is set to `false` and the NER model is never invoked.
2. **Natural-language word gate (`HasNaturalLanguageWord`):** Even when `run_ner` is true, `ExtractEntities` requires at least one maximal separator-delimited run of $\ge 2$ pure letters (no digits). UUIDs, hex digests, numeric IDs, and alphanumeric codes (`"A-12"`) skip inference immediately, while short names (`"Li"`, `"Wu"`, `"J. Smith"`, `"Müller"`) pass.

### Stateless WordPiece & Overlapping 256-Token Windows

- **WordPiece (`WordPieceTokenizer`):** `Encode()` is `const` and returns `TokenizedInput` (`ids`, `offsets`) by value so concurrent DuckDB worker threads share the immutable vocabulary without locking. `BasicWordSplit` follows BERT's pre-tokenizer across Unicode `Zs`/`Cf` spaces, European/CJK punctuation (so German quotes `„Sabine Weiß“` do not glue onto names), and CJK ideographs. Words longer than `max_input_chars_per_word_ = 100` collapse into a single `[UNK]` token—preventing cubic longest-match blowup on base64 attachments.
- **Why `NER_WINDOW_TOKENS = 256` instead of `512`:** Although BERT/DistilBERT architectures accept `NER_MAX_SEQ_LENGTH = 512`, models trained on short CoNLL sentences lose recall at late token positions (in testing, a name in the signature of a 4 KB ticket was missed behind ~450 tokens of context but found with ~250). `PlanNERWindows` splits longer inputs into overlapping windows of `NER_WINDOW_TOKENS = 256` tokens (`254` content tokens + `[CLS]`/`[SEP]`) with `NER_WINDOW_OVERLAP = 64` tokens. Each window owns the midpoint half of its overlap, `SliceTokenizedWindow` retains original UTF-8 byte offsets, `CombineWindowEntities` reconciles boundary entities, and `MergeConsecutiveSameTypeEntities` repairs subword `B-` fragmentation (e.g., `"Don|au|wo|ert|h"` → `"Donauwoerth"`).

### Shared `ggml` CPU Executor Pool & Thread-Budget Pinning

Model weights (`model.q8_0.safetensors`) are memory-mapped once via `MappedFile` (`src/anofox_text_runtime.cpp`), validated against embedded ONNX graph initializers and non-overlapping byte offsets, and held by one `weightsOwner` executor inside a process-wide `NERLoadedEntry` keyed by `model@revision`. Before publishing `NERStatus::LOADED`, `ProbeInference` runs two dynamic-length German/English probes to verify graph lowering end-to-end.

To avoid oversubscribing CPU cores when DuckDB schedules many worker threads against one shared model, `TextGgmlModel::Impl::InitializePool` **pins the native thread budget once on first model load**:

```cpp
// TextInterruptScope::ThreadBudget() (src/anofox_text_runtime.cpp):
budget = min(PhysicalCpuCores(), max(1, TaskScheduler::GetScheduler(ctx).NumberOfThreads()));

// TextPoolIntraThreads / TextPoolSlots (src/include/anofox_text_runtime.hpp):
// For quantized NER (parallelRows = false):
intraThreads = (budget >= 8) ? 2 : 1;
slots        = min(budget / intraThreads, 4);
// Total native execution threads = slots * intraThreads <= budget
```

Each slot is created via `weightsOwner->Fork(intraThreads)`—sharing the immutable resident weights while keeping a bounded compiled-graph/activation cache (`cache_entries = 8` per executor). Incoming requests are queued and coalesced across callers with identical `(tokens, output, tokenTypes)` up to `BatchLimit(tokens) = max(1, min(32 / slots, 1024 / slots / tokens))` using a bounded `500 µs` dwell window (`queueChanged.wait_until`), bounding activation memory while keeping throughput high under concurrent queries.

- **Per-connection isolation & caching:** Settings, failure status, and the thread-safe `LRUCache` (`DEFAULT_CACHE_SIZE = 10000`, `0` disables cleanly under lock) live per connection (`NERCallerModels` on `ClientContext::registered_state`), while the loaded `NERGgmlModel` + `WordPieceTokenizer` are shared immutably process-wide (`NERLoadedEntry`). During batch execution (`DetectBatch`), a thread-local `NERResultScope` hands the batch's computed entities directly to `NameRecognizer` / `OrganizationRecognizer` / `LocationRecognizer` / `MiscRecognizer` so even with `anofox_tab_text_cache_size = 0` inference never runs twice for the same row.
- **Dictionary fallback vs. fail-closed (`anofox_ner_required`):** `NameRecognizer::FindMatches` (`src/anofox_pii.cpp`) falls back to `NameRecognizer::ExtractWithDictionary` (`CommonGivenNames()` in `src/anofox_pii_names.cpp`: curated US/UK/FR/IT/ES/DE/AT/CH given names plus up to two following capitalized words at confidence `0.5`) under two conditions: (1) when the NER model is unavailable or not downloaded (with `anofox_ner_required = false`), **and** (2) even when the NER model *is* loaded, whenever it returns zero `PER` matches for that input (`ORGANIZATION`/`LOCATION`/`MISC` have no dictionary fallback). Setting `anofox_ner_required = true` fails closed via `NERModelManager::RequireModel()` when the model cannot load instead of silently degrading to dictionary-only detection. When `enable_external_access = false` blocks an uncached auto-download, `LoadModel` rethrows a `PermissionException` immediately rather than falling back silently.

---

## 5. Overlap Resolution & Masking Strategies

### Two-Pass $O(n \log n)$ Overlap Resolution (`PIIEngine::ResolveOverlaps`)

After URL-vs-EMAIL precedence runs and NER candidates pass post-filters (`WidenToWords`, `ContainsLetter`, `IsFieldLabel`, `IsCountryOrCurrencyCode`), all matches are sorted deterministically by:

1. Earlier `start_pos` (ascending)
2. Longer span `end_pos - start_pos` (descending)
3. Higher `confidence` (descending)
4. Lower `PIIType` enum ordinal (ascending — more specific, checksummed types appear first)

`ResolveOverlaps` then executes **two greedy passes** backed by `std::map<size_t, size_t> kept_spans` (`start -> end`, giving $O(\log n)$ overlap checks via `lower_bound(match.end_pos)` so inputs with 100,000 matches stay $O(n \log n)$):

- **Pass 1 (deterministic patterns):** Places non-overlapping pattern matches.
- **Pass 2 (NER spans):** Keeps a NER match *only* if it overlaps zero kept pattern matches. Invariant: a partial NER span such as `"IBAN DE"` can never preempt a validated 22-character `IBAN` match and leave account digits unmasked.

### Masking Strategies & Hard Invariants (`PIIEngine::ApplyMask`)

Because `Detect()` returns disjoint spans sorted by `start_pos`, `PIIEngine::Mask` builds the output string front-to-back in a single linear pass:

| Strategy | Behavior (`ApplyMask`) | Key Invariants & Caveats |
|---|---|---|
| **`redact`** *(default)* | Replaces span with `[<TYPE>]` (e.g., `[EMAIL]`, `[DE_KVNR]`) | Length-independent; reveals entity category only. |
| **`asterisk`** | `Utf8Stars`: one `'*'` per **UTF-8 code point** (never per byte) | `"Jörg"` (5 bytes, 4 code points) becomes `"****"`, not `"*****"`. |
| **`partial`** | Runs `recognizer->GetPartialMask(FoldSeparators(...))` (e.g., email keeps first local char + TLD, masking domain labels too; card keeps last 4 + first 4 if $\ge 16$ digits; DOB keeps year) | Centrally enforced **two-part safety net**: `ApplyMask` verifies `IsValidUtf8(masked)` AND the **half rule** (`CountLettersAndDigits(masked) <= CountLettersAndDigits(original) / 2`; words $\le 4$ chars mask completely). Any violation falls back to `Utf8Stars`. |
| **`hash`** | First **16 hex characters (64 bits)** of unsalted OpenSSL `SHA256` over `NormalizeForHash(type, FoldSeparators(...))` | Canonicalizes formats before hashing: `PHONE` → E.164 via `PhoneNumberManager` using the statement's default region; numeric IDs strip separators; `IBAN`/`UK_NINO`/`DE_*` upper-case; `EMAIL` lower-cases. **Security boundary:** deterministic pseudonymization for joins, *not* anonymization (small spaces like phone or card numbers are brute-forceable). |
| **`none`** | Returns original matched text unchanged | Useful for pass-through testing; rejected as `anofox_pii_default_mask_strategy`. |

### Per-Call Type Filtering: 3-Arg `pii_mask`

`pii_mask(text, strategy, types)` (`PIIMaskWithTypesFunction` in `src/anofox_pii.cpp`) accepts a `VARCHAR[]` list overriding `anofox_pii_enabled_types` for that expression—including the `'DEFAULT'` shorthand (expands to all non-opt-in types) and opt-in types like `'POSTAL_CODE'`. Empty lists, `NULL` list elements, empty strings, and unknown type names raise `InvalidInputException`. Because `PIIMaskWithTypesFunction` still reads `StatementPIIConfig(StatementContext(state))`, `min_confidence`, `require_checksum`, `deep_validation`, `ner_required`, and `phone_default_region` remain statement-snapshotted.

For whole-column known-type masking without detection, `pii_mask_value(value, pii_type, strategy)` invokes `ApplyMask` directly (preserving empty strings as empty). For table-wide discovery (`pii_scan_table`, `pii_audit_table`), the engine opens a sibling connection (see [Ch. 01](01-extension-architecture.md#model-b-native-c-scans-via-sibling-connections)), skips non-text columns automatically unless explicitly listed, and feeds batches into `DetectBatch`.

---

## 6. Source Map

| File | Key Symbols & Role |
|---|---|
| `src/anofox_pii.cpp`, `src/include/anofox_pii.hpp` | `SpaceFoldedText`, `JoinsWrappedLines`, `AddWrappedMatches`, `CreditCardRecognizer`, `USSSNRecognizer`, `IBANRecognizer`, `DETaxIDRecognizer`, `URLRecognizer`, `EmailRecognizer`, `PIIEngine::DetectPatterns`, `ResolveOverlaps`, `ApplyMask`, `PIIMaskWithTypesFunction`, `pii_scan_table`, `pii_audit_table` |
| `src/anofox_pii_recognizers_extra.cpp` | `IBANRecognizer::RegisteredLength` (88 SWIFT countries), `FindChecksumFailures`, `KeywordPrecedes`, `DateOfBirthRecognizer`, `DESVNRRecognizer`, `DEKVNRRecognizer`, `DEIDCardRecognizer`, `PostalCodeRecognizer` |
| `src/anofox_pii_names.cpp`, `src/include/anofox_pii_names.hpp` | `CommonGivenNames()` dictionary for `NameRecognizer::ExtractWithDictionary` fallback |
| `src/anofox_ner.cpp`, `src/include/anofox_ner.hpp` | `WordPieceTokenizer`, `BasicWordSplit`, `PlanNERWindows`, `CombineWindowEntities`, `MergeConsecutiveSameTypeEntities`, `HasNaturalLanguageWord`, `NERModelManager`, `LRUCache`, `NERResultScope` |
| `src/anofox_ner_ggml.cpp`, `src/include/anofox_ner_ggml.hpp` | `NERGgmlModel` adapter binding embedded ONNX graph & tensor map v2 |
| `src/anofox_text_runtime.cpp`, `src/include/anofox_text_runtime.hpp` | `TextGgmlModel`, `MappedFile`, `VerifyArtifact`, `DownloadToFileAtomic`, `TextInterruptScope::ThreadBudget`, `TextPoolIntraThreads`, `TextPoolSlots`, `BatchLimit` |
| `src/anofox_text_registry.inc` | Pinned SHA-256 registry for `bert-multi`, `distilbert-multi`, `distilbert-en` |

> **See in practice**
> - **Track 1 Guide:** [04 Find and Mask PII](../guides/04-pii.md)
> - **API & Reference:** [06 PII API](../api/06-pii.md) · [Configuration](../reference/configuration.md) · [Network & Privacy](../reference/network-and-privacy.md)
> - **Tests:** [anofox_pii.test](../../test/sql/anofox_pii.test) · [anofox_ner_batch_semantics.test](../../test/sql/anofox_ner_batch_semantics.test) · [test_ner_input_bounding.cpp](../../test/cpp/test_ner_input_bounding.cpp) · [test_ner_lru_cache.cpp](../../test/cpp/test_ner_lru_cache.cpp) · [test_pii_name_dictionary.cpp](../../test/cpp/test_pii_name_dictionary.cpp)
