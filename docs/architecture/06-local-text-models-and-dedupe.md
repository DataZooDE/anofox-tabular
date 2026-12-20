> **Architecture (Track 2)** · [Previous: Ch. 05 Anomaly Detection, Diffing & Profiling](05-anomaly-detection-and-diffing.md) · [Architecture Hub](README.md) · [Next: Ch. 07 DuckDB Compatibility & PEG Dialect](07-duckdb-compat-and-peg-dialect.md)

# Chapter 06 — Local Text Models, Hybrid Search & Tiered ANN Deduplication

> **What this chapter covers:** Data cleansing frequently crosses the boundary where regexes and checksums run out: multilingual material descriptions, unstructured order notes, messy supplier records, and near-duplicate entity tables. `anofox-tabular` runs local transformer inference completely inside DuckDB's process via `ggml` — no Python runtime, no sidecar daemon, and no network calls after provisioning unless you explicitly opt into a remote `anofox-decide` model via `use_decide := true, allow_remote := true` (see [Network & Privacy](../reference/network-and-privacy.md)). This chapter documents the shared runtime, SentencePiece-Unigram tokenizer, dense embeddings, hybrid catalogue mapping, typed record matching, zero-shot GLiNER2 extraction, and tiered ANN record deduplication (including honest blind-benchmark results).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../assets/text-dedupe-and-catalogue-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="../assets/text-dedupe-and-catalogue-light.svg">
  <img alt="Local text ML runtime, catalogue mapping, typed matching, span extraction, and tiered ANN deduplication architecture" src="../assets/text-dedupe-and-catalogue-light.svg" width="880">
</picture>

---

## 1. Shared Local Runtime (`src/anofox_text_runtime.cpp`, `src/anofox_text.cpp`)

### The problem & conceptual model

Embedding neural models inside a SQL engine creates four hazards that standalone ML scripts rarely face:

1. **Supply-chain & partial-write corruption:** Concurrent DuckDB queries or crashed downloads must never leave half-written weights on disk or silently load unverified artifacts.
2. **Thread oversubscription:** DuckDB already parallelizes queries across `threads` workers; spawning unbounded OpenMP/ggml threads inside every SQL operator causes severe contention and violates DuckDB's thread budget.
3. **Memory duplication:** Mapping gigabyte-scale weight files per query or retaining unbounded activation arenas blows past container memory limits.
4. **Query cancellation:** A user pressing Ctrl-C during a long table scan must abort downloads, lock waits, and queued inference cleanly without dangling `ClientContext` pointers in worker threads.

`src/anofox_text_runtime.cpp` centralizes all four concerns into one shared runtime (`TextGgmlModel`, `DownloadTextModel`, `VerifyArtifact`, `TextInterruptScope`) consumed by NER, embeddings, catalogue mapping, typed matching, span extraction, and deduplication.

### Immutable manifest pinning, atomic downloads & offline mirrors

Every shipped model is compiled into three generated immutable metadata tables (registry integer `size_mb` values are truncated `MiB`):
- `src/anofox_text_registry.inc` (`distilbert-en` 63 MiB, `distilbert-multi` 118 MiB, `bert-multi` 161 MiB — NER `q8_0`)
- `src/anofox_text_embed_registry.inc` (`granite-embedding-278m-multilingual` 1,067 MiB fp32; `multilingual-e5-small` 465 MiB fp32)
- `src/anofox_text_extract_registry.inc` (`gliner2-multi-v1` 367 MiB `q8_0`)

Each `TextArtifact` pins exact filename, byte `size`, and `sha256`. Provisioning (`DownloadTextModel` → `DownloadToFileAtomic`) enforces a strict sequence:

1. **URL & access validation (`IsTextModelURL`, `RequireTextExternalAccess`):** Permits only `https://` or local `file://` (empty host or `localhost`, plus Windows drive-letter paths `file://C:/...`); explicitly rejects hostless UNC paths (`file:////...`, `%2f`, `%5c`) that could trigger SMB traffic on Windows. Checks DuckDB's `enable_external_access` setting before touching network or mirror repair paths.
2. **Bounded streaming transfer:** Configures libcurl with `CURLOPT_PROTOCOLS_STR = "https,file"`, `CURLOPT_REDIR_PROTOCOLS_STR = "https"`, `CURLOPT_MAXREDIRS = 5`, TLS peer & host verification (`1` / `2`), 30 s connect / 600 s total timeout, and a hard size cap of `artifact.size + artifact.size / 5`. `TransferProgress` polls `TextInterruptScope::IsInterrupted()` so Ctrl-C aborts downloads mid-flight.
3. **Verify-then-publish:** Writes to `<dest>.tmp.<rand>.<steady_clock>`, flushes and `fsync`s (`_commit` on Windows), verifies exact file size and streaming 64 KiB OpenSSL EVP SHA-256 (`VerifyArtifact`), and publishes via atomic `std::filesystem::rename` into `~/.duckdb/extensions/anofox/{ner|text}/<model>/<format>/`. A RAII `Cleanup` guard removes the temporary file on any error.
4. **Two-phase offline air-gapped operation:** Provisioning via `text_download_model(...)` or `anofox_tab_text_model_base_url = 'file:///path/to/mirror/'` still requires `enable_external_access = true` because `RequireTextExternalAccess` guards all transfer/mirror paths (`src/anofox_text_runtime.cpp:135-142`). For locked-down production runs, separate provisioning from execution: first provision from a `file://` mirror (or pre-populate verified files into `~/.duckdb/extensions/anofox/{ner|text}/...`), then run production queries with both `anofox_tab_text_auto_download = false` and `enable_external_access = false` — verified pre-populated caches load without triggering external access. Provisioning is serialized by a download-only mutex acquired via `LockInterruptibly` (10 ms poll against `TextInterruptScope::Check()`), never blocking inference.

### Memory-mapped `safetensors`, executor pool & batch coalescing

`TextGgmlModel::Impl` maps weights read-only via `MappedFile` (`mmap(PROT_READ, MAP_PRIVATE)` on POSIX, `CreateFileMappingW` on Windows) and validates the binary contract **before** any executor reads a byte:
- Little-endian host check, header length `<= 100 MiB`, `__metadata__.format == "anofox-ner-weights-v2"`, tensor map `format_version == 2`, exact initializer count match, sorted non-overlapping byte intervals, `alignof(float)` alignment for `f32`, and exact packed block counts for `q8_0` (32 weights → 34 bytes) and `q6_K` (256 weights → 210 bytes).
- For fp32 models (`quantize_f32_weights == false`), `PrepareTextWeightLayouts` packs shared fp32 layouts once and invokes `MappedFile::ReleasePages` (`madvise(MADV_DONTNEED)` strictly on full interior OS pages, never boundary pages) to drop duplicate clean file cache pages from RSS.

A single `weightsOwner` (`threads = 1`, never executes) preloads shared weights; `InitializePool` forks `slots` worker `GgmlExecutor` instances pinned once at model load to `TextInterruptScope::ThreadBudget() = min(PhysicalCpuCores(), max(1, TaskScheduler::NumberOfThreads()))`:

| Workload | `TextModelResources` flags | Executors (`slots`) | Threads per executor (`intraThreads`) | Graph cache (`cache_entries`) | Rationale |
|---|---|---|---|---|---|
| **fp32 Embeddings** (`granite`, `e5-small`) | `quantize_f32_weights = false`, `single_executor = false` | `min(budget, 8)` | `1` | `8` | Short rows scale across independent single-thread executors without intra-op barrier overhead |
| **Quantized NER** (`bert-multi`, `distilbert-*`) | `quantize_f32_weights = true`, `single_executor = false` | `min(budget / intra, 4)` | `2` if `budget >= 8` else `1` | `8` | Larger quantized token-classification windows amortize 2 threads per executor |
| **Zero-Shot Extraction** (`gliner2-multi-v1`) | `quantize_f32_weights = true`, `quantize_gather_weights = true`, `single_executor = true` | `1` | `budget` | `1` | Single-window graph with `INT64` inputs folded into compile signature; `cache_entries = 1` bounds activation arena |

For tensor-batch forwards (`RunBatch`), `BatchLimit(tokens) = max(1, min(32 / slots, 1024 / slots / tokens))` bounds activation memory. When `coalesce = true` and `slots > 1`, a worker waits up to **500 µs** to coalesce compatible partial batches from concurrent callers into one forward. Callers needing strict cross-thread bit invariance (`text_map_to_catalogue`, `text_dedupe_clusters`) pass `coalesce = false` with singleton forwards. Pool workers **never** retain a `ClientContext *`; callers drain all submitted futures before returning or propagating exceptions.

### Multi-scope caching & setting alias synchronization

Caching is deliberately separated by lifetime and determinism requirements:

- **Process-wide immutable model handles (`NERLoadedEntry`, `AcquireEmbedder`, `AcquireExtractor`):** Keyed by `(name, revision, format)`. Only successfully loaded immutable weights and tokenizers are published process-wide; failed or cancelled loads are never cached and remain retryable.
- **Per-connection LRU result caches (`LRUCache` in `src/include/anofox_ner.hpp`, default `10,000` entries via `anofox_tab_text_cache_size`, `0` disables):** Both NER (`ClientContextState` `NERCallerModels` → per-connection `NERModelManager::result_cache_` in `src/anofox_ner.cpp`, falling back to a process-wide static instance only when evaluated without a `ClientContext`, i.e. `TextInterruptScope::Context() == nullptr`) and `text_extract` (`ClientContextState` `ExtractCallerCache`) isolate cached results per connection so session settings and failures never bleed across connections. Capacity `0` is re-checked under the mutex inside `Put()` to prevent races when settings shrink concurrently.
- **Execution-local caches:** `text_map_to_catalogue` maintains a per-execution `std::map` capped at `budget / 32`; `text_dedupe_clusters` uses `EmbeddingCache` (`src/include/anofox_text_dedupe_cache.hpp`, `src/anofox_text_dedupe_execution.cpp`), reserved against DuckDB's `BufferManager` with budget `min(min(32768, anofox_tab_text_cache_size) * 4096, memory_limit / 16)` (`0` when `anofox_tab_text_cache_size = 0`; `~39.1 MiB` at default `10,000`, reaching its `128 MiB` ceiling at `>= 32,768`) and **deterministic key-order eviction** (`entries.begin()`) so timing and lookup order never pick different victims.
- **Deprecated alias sync (`src/include/anofox_text_settings.hpp`):** `RegisterTextAliasPair` keeps canonical `anofox_tab_text_*` and legacy `anofox_ner_*` settings synchronized using `TextAliasWriteState` (serializing `GLOBAL` writes until `QueryEnd`/`StatementEnd` because DuckDB writes the originating index *after* `OnSet` returns) and SFINAE `AliasInfo` for DuckDB 2.0 `RESET` semantics.

---

## 2. Tokenizers: SentencePiece-Unigram Viterbi vs. WordPiece (`src/anofox_tokenizer_unigram.cpp`)

### The problem & conceptual model

Granite, E5, and GLiNER2 (mDeBERTa-v3) all use SentencePiece **Unigram** vocabularies serialized in Hugging Face `tokenizer.json`, whereas legacy NER models use BERT **WordPiece**. Linking `libsentencepiece` or Rust's `tokenizers` crate would add heavy cross-platform build dependencies; conversely, approximating SentencePiece's `Precompiled` normalizer with generic Unicode NFKC silently shifts token boundaries and byte offsets on real multilingual data.

`UnigramTokenizer` (`src/anofox_tokenizer_unigram.cpp`, `docs/dev/tokenizers.md`) implements the exact HF `tokenizers==0.22.1` Unigram pipeline in pure C++17 (using DuckDB's bundled `utf8proc`, `yyjson`, and `re2`) with atomic immutable `std::shared_ptr<const Impl>` snapshot swaps on reload.

### Normalization, Darts charsmap & Viterbi decoding

1. **Added-token extraction & normalization pipeline:** Raw added tokens split first (matching word boundaries against `HF_WORD_RANGES`, generated from Rust regex Unicode `\w` pinned to HF 0.22.1); remaining spans run through `Normalizer` (`Sequence`, `Precompiled`, `Strip`, `Replace`, `Lowercase` including Turkish dotted `İ` → `i\u0307`) before matching normalized added tokens.
2. **Darts double-array trie (`CharsMap`):** Decodes SentencePiece's base64-encoded `precompiled_charsmap`, validates every reachable automaton transition and NUL-terminated replacement boundary at `Load()` time, and mirrors HF `precompiled.rs` exact `< 6`-byte grapheme-first probing and offset-delta alignment. `Replace` permits literal strings and strictly the audited regex ` {2,}` — rejecting RE2 ASCII `\w`/`\s` shorthands at load rather than silently diverging from HF Unicode rules.
3. **Pre-tokenization & flattened byte trie:** Applies `WhitespaceSplit` / `Metaspace` (`U+2581` `▁`, `prepend_scheme ∈ {'always', 'first', 'never'}`). Vocabulary pieces live in a flattened CSR `Trie` (`nodes` + sorted byte `edges`, binary-searched via `std::lower_bound`) with zero per-token heap allocations during encoding.
4. **Viterbi DP (`Impl::Segment`):** For each UTF-8 code-point boundary $b$, advances through the byte trie updating `best[e] = max(best[e], best[b] + score[id])`. If no single-character piece matches, injects `unknown_score = min_score - 10.0` (SentencePiece `K_UNK_PENALTY`). Backtracking fuses adjacent unknowns, re-probes the trie on the fused string, and (when `byte_fallback = true`) emits `<0xXX>` byte tokens all carrying the fused span's half-open **original UTF-8 byte offset** `(start, end)`.
5. **Template processing & truncation:** Applies `TemplateProcessing` (`single`/`pair`), setting template special-token offsets to `(0, 0)`. Positive `max_length` applies HF `longest_first` right truncation (including odd-budget tie rules).

### Hardened limits & WordPiece contrast

| Dimension | `UnigramTokenizer` (Embeddings, GLiNER2) | Legacy WordPiece (NER) |
|---|---|---|
| **Segmentation algorithm** | Scored Viterbi DP over flattened byte trie | Greedy longest-match subword splitting |
| **Normalization** | HF `Precompiled` Darts charsmap, `Replace`, `Strip`, `Lowercase` | Basic accent/case normalization per model config |
| **Outputs populated** | `ids`, half-open UTF-8 `offsets`, `type_ids` (all 0 for XLM-R; 0/1 for DeBERTa pairs) | `ids`, `offsets` (`type_ids` left empty) |
| **Pair & bounded encoding** | Supported (`EncodePair`, `longest_first` truncation) | Unsupported (explicit error) |
| **Hardened resource limits** | 64 MiB JSON asset; depth `<= 8` / nodes `<= 128`; input `<= 64 KiB`; normalized runes `<= min(262,144, 32 * bytes + 1,024)`; piece `<= 1,024 B`; ID `< 2^31`; adapters enforce `MaxTokenId() < embedding_rows` | Fixed NER window helpers |
| **Measured parity & speed** | **121,488** encodings verified exact against HF `tokenizers==0.22.1`; **1.24M–1.41M tok/s** single-thread (**1.92×–6.39×** HF Rust Python bindings on Linux release build) | Verified against NER goldens |

---

## 3. Dense Multilingual Embeddings (`src/anofox_text_embed.cpp`, `src/anofox_text_embed_sql.cpp`)

### Shipped models & bind-time return-type specialization

`text_embed(text, kind := 'passage', model := NULL, truncate := true)` supports two pinned fp32 models:

| Model | Dimension (`ReturnType`) | Vocab rows | Pooling | `query:` / `passage:` prefix | Size | License |
|---|---:|---:|---|---|---:|---|
| **`granite-embedding-278m-multilingual`** (default) | `FLOAT[768]` | `250,002` | **CLS** (`ClsPool`, token 0) | No (`uses_prefix = false`) | 1,067 MiB | Apache-2.0 |
| `multilingual-e5-small` | `FLOAT[384]` | `250,037` | **Attention-mask mean** (`MeanPool`, `double` sums) | Yes (`uses_prefix = true`) | 465 MiB | MIT |

The catalog registers `anofox_tab_text_embed` with nominal type `FLOAT[768]`, and `BindImpl` overrides the bound return type to `FLOAT[384]` whenever `multilingual-e5-small` is chosen (via session setting `anofox_tab_text_embed_model` or constant `model` argument). On DuckDB 2.0, `ResolveTypes` validates option types before implicit coercion; on DuckDB 1.5.6, `BindImpl` recovers named scalar arguments from expression aliases.

### Length-bucketed batching, host normalization & determinism

1. **UTF-8-safe bounding (`BoundedPrefix`, `Tokenize`):** Caps input bytes at `MAX_INPUT_BYTES = 65,536` backing off any UTF-8 continuation byte (`(b & 0xC0) == 0x80`). Tokenizes with sentinel limit `MAX_TOKENS + 1 = 513`: if length exceeds `512` and `truncate = false`, throws; if `truncate = true`, resizes to `512` and overwrites index `511` with `SequenceEndTokenId()`.
2. **Length bucketing (`Buckets`):** Groups non-NULL rows in each DuckDB chunk into fixed widths `{16, 32, 64, 128, 256, 512}`, slicing each bucket into batches of at most `min(32, 1024 / width)` rows right-padded with `PaddingTokenId()` and zero `token_type_ids`.
3. **Host pooling & L2 normalization:** Pools `[B, T, D]` hidden states on the host (rejecting any non-finite value) and L2-normalizes in `double` (`Normalize`, rejecting zero vectors). Because output vectors are unit-length `FLOAT[D]` arrays, they compose directly with DuckDB's native `array_cosine_similarity` and `array_cosine_distance`.
4. **Determinism gate:** `TextModelResources::exact_batch_invariance = true` pins deterministic ggml batch execution. Quality gates in `bench/text/gates.json` require `fp32_cosine_min >= 0.999` against Hugging Face and **`batch_cosine_min >= 0.99999`** between padded buckets and unpadded singletons.

---

## 4. Hybrid Catalogue Mapping (`src/anofox_text_catalogue.cpp`, `src/anofox_text_numbers.cpp`)

### The problem & conceptual model

Dense embeddings excel at cross-lingual semantics (*Drehstrommotor* ↔ *Induction motor*) but routinely confuse specifications that differ by one number (*DN50 PN16* vs. *DN80 PN16*). Pure token matching handles specifications accurately but fails across languages and unit systems (*2,50 kW* vs. *2500 W*, *NPS 2"* vs. *DN50*). `text_map_to_catalogue` combines exact cosine similarity with a normalized technical-number Tversky score, and enforces an explicit memory budget so large catalogues spill cleanly instead of OOM-killing DuckDB.

### Hybrid scoring & exact technical number extraction

For every query $q$ and catalogue description $d$ (with `numbers := true`, default):

$$\text{score}(q, d) = \text{clip}(\langle e_q, e_d \rangle,\; -1, 1) + 0.75 \cdot \frac{|T(q) \cap T(d)|}{|T(q)| + 0.25 \cdot (|T(d)| - |T(q) \cap T(d)|)}$$

The asymmetric Tversky index ($\alpha = 1.0, \beta = 0.25$) demands that specifications stated in the request appear in the catalogue item while charging only a `0.25` penalty for extra attributes present in a fuller catalogue record. `TopTwo` (`src/include/anofox_text_catalogue_partition.hpp`) tracks the best and runner-up **distinct catalogue keys**, breaking ties deterministically by `(score DESC, key_id ASC, description_order ASC)`. Leaving `min_score := NULL` performs **no rejection** — the extension deliberately refuses to invent an uncalibrated universal cutoff.

`text_numbers::Tokens` (`src/anofox_text_numbers.cpp`) caps input at 64 KiB on a UTF-8 boundary, folds `×` → `x`, masks non-ASCII Unicode letters/digits as `_` (so RE2's ASCII `\b` never fires inside a Unicode word), and runs **9 ordered non-overlapping RE2 rules**:

1. **NPS → DN** via a fixed 24-entry nominal table (`1/8` → `dn:6` through `24` → `dn:600`).
2. **DN** (`dn:<num>`).
3. **PN** (`pressure:<num>`).
4. **2–4D ordered dimensions** (`tuple:length:<d1>,<d2>,...` scaled to `mm`; ordered so `2x3 cm` → `tuple:length:20,30` never matches independent scalars).
5. **Standards** (`DIN|ISO|EN` → `standard:<org>:<code>`).
6. **Hyphenated alphanumeric codes** (`3+` digits + `-` + alphanum containing a letter → `code:<val>`).
7. **10 physical units** (`mm/cm/m` → `length`, `w/kw` → `power`, `v/kv` → `voltage`, `bar/kpa/mpa` → `pressure`).
8. **Poles** (`pole|polig|poles` → `poles:<n>`).
9. **Compact letter-number codes** (1–3 letters + decimal → `code:<letters>:<num>`, e.g. `B3` → `code:b:3`).

All unit scaling uses **exact string decimal-point shifting** (`Number(value, exponent)`): zero floating-point rounding, zero integer overflow, and zero locale dependence (`2,50 kW` and `2500 W` both normalize identically to `power:2500`).

### Resident vs. spilled block memory budgeting (`src/anofox_text_catalogue_storage.inc`)

`text_map_to_catalogue` lowers via `bind_replace` into `__anofox_text_catalogue_collect` (behind a `max(handle)` pipeline barrier with deterministic `dense_rank()` key IDs and `row_number()` description tie-breakers in binary collation) feeding `__anofox_text_catalogue_scan` — keeping both source and catalogue reads inside the caller's transaction.

One execution-wide budget (`anofox_tab_text_catalogue_memory`, default **`25%` of DuckDB `memory_limit`**) is partitioned cleanly into three disjoint regions (`BuildCatalogue`), guarded by a single `WorkspaceGuard` mutex so total reserved memory never multiplies by thread count:

- **`workspace_budget = budget / 2`:** Request text staging, decoded request tiles (`QUERY_TILE_ROWS = 16`), per-worker overlap scratch, and bounded query embedding cache (`<= budget / 32`).
- **`block_budget = budget / 4`:** Single active block construction or reload buffer (`block_rows = min(STANDARD_VECTOR_SIZE, block_budget / (D * 4 + 256))`).
- **Resident block retention (`<= budget / 4`):** Each immutable `catalogue::Block` holds 64-byte-aligned embeddings plus a CSR inverted index over numeric tokens (`PrepareOverlap` computes query/block overlaps once per block rather than per cache tile).
  - **Resident path:** If all catalogue blocks fit within `budget / 4`, the raw `ColumnDataCollection` of vectors is dropped and workers split blocks in parallel (`ScoreResident`), merging `TopTwo` in fixed worker order.
  - **Spill path:** The instant adding a block would exceed `budget / 4`, `cat->spill` flips to `true`, resident heap blocks are freed, embedded requests buffer into a DuckDB buffer-managed `ColumnDataCollection`, and `FinishScan` streams each block once per decoded request batch (`VisitBlocks`), tiling dot products to L1 cache (`ScoringRows() = max(1, 24 KiB / (D * 4))`). `DrainRequests` flushes buffered requests before advancing each source batch so parallel inserts on DuckDB v1.5.6 never alias terminal batch indexes.

`CatalogueDotScore` (`src/include/anofox_text_catalogue_score.hpp`) accumulates products in **8 fixed `double` lanes** (using AVX 2×128-bit float multiplies widened to `double`, or identical scalar lane order, with FP contraction disabled), ensuring bit-identical scores across tile shapes and thread counts.

---

## 5. Typed Field & Record Matching (`src/anofox_text_match.cpp`, `src/anofox_text_match_records.cpp`)

### Strict vs. soft field routing & type inference

`text_match_score` routes values across **13 concrete kinds** (plus `auto` and record-level categorical `kind`):

- **8 strict kinds (`email`, `phone`, `vat`, `iban`, `number`, `date`, `money`, `identifier`):** Validated and canonicalized deterministically (`Normalize`: lowercase email domain, E.164 + extension for phone, checksum-verified VAT/IBAN, exact decimal string stripping, ISO date, `CUR amount` `DECIMAL(18,3)`, NFC + lowercase UUID for identifier), returning exact `1.0` or `0.0` without touching any neural model. `identifier` also reports `hamming` distance as a diagnostic component.
- **5 fuzzy kinds (`person_name`, `company_name`, `address`, `material_text`, `free_text`):** Use pinned `granite-embedding-278m-multilingual` passage embeddings plus frozen classical lexical/rule components.

In `text_match_records` and `text_match_types`, column kinds resolve once over the source (`BindPlan`) in strict precedence: explicit `kinds` override → DuckDB native type (`DATE`, integer/`DECIMAL`, `money` struct; contradicting overrides fail at bind time) → column header hint (`HeaderHint`) → deterministic distinct sampling (`sample_size ∈ [20, 10000]`, default `200`, requiring `>= 0.80` share for strict kinds, `>= 0.90` + `>= 0.10` runner-up margin for fuzzy kinds, or 100% unanimous when `< 20` samples) → optional guarded `anofox-decide` fallback (`use_decide := true`, requiring `vote_share >= 0.80` and `confidence >= 0.80`).

### Exact frozen fuzzy formulas & conflict vetoes

Let $C = \text{clip}(\langle e_a, e_b \rangle, 0, 1)$, $J =$ host DuckDB `jaro_winkler_similarity`, and $M =$ symmetric token Monge–Elkan (bidirectional mean of per-token best host `jaro_winkler_similarity`):

| Kind | Formula (`src/anofox_text_match.cpp`, `anofox_text_match_rules.hpp`) | Hard veto (`score -> 0.0`) | Soft penalty / special rules |
|---|---|---|---|
| `person_name` | $0.70\,C + 0.30\,M$ | None | Unicode punctuation stripped; classic lexical work bounded at `512` code points |
| `company_name` | $\text{clip}\!\left(0.10\,C + 0.85\max(M_{\text{core}}, I_{\text{init}}) + 0.05\,\text{Jaccard}_{\text{legal}} - \min(0.60,\; 0.10\,U_{\text{dist}})\right)$ | None | Expands & extracts position-independent legal forms (`ExpandLegal`, `LegalTokens`); $\text{Jaccard}_{\text{legal}} = |L_a \cap L_b| / |L_a \cup L_b|$ is the Jaccard similarity of extracted legal-form token sets (`0.5` when either side lacks a legal form; differing forms emit `legal_conflict`). Exact initialism ($I_{\text{init}} = 1$, with or without `CompanyGenericTokens`) sets core score to `1.0` and zeroes $U_{\text{dist}}$. Each non-generic token with best opposite JW `< 0.90` adds `0.10` penalty (cap `0.60`) |
| `material_text` (v3) | $\max\!\left(0,\; 0.60\,C + 0.10\,J + 0.30\,M - P_{\text{code}}\right)$ | Any `MaterialConflicts` across 13 extracted attribute classes (`dn`, `pn`, `mm`, `diameter`, `dimensions`, `inch`, `grade`, `rubber`, `hardness`, `kw`, `blades`, `efficiency`, `poles`) stated unambiguously on both sides | Input normalized through `material_v3::Measures(ReferenceFold(x))` (17 ISO 1629/ASTM D1418 elastomer aliases + single `mm` normalization) for both embeddings and classical scores. **`CodeConflict` penalty:** `P_code = 0.10` (`material_code_conflict` evidence, not a veto) when both sides contain nonempty disjoint model-code sets after masking dimensions/grades/elastomers |
| `address` | $C$ | Any `address_conflict:<part>` across jointly present GB/DE explicit parts (`house_number`, `postcode`, `entrance`, `staircase`, or `unit`/`level` when `CorroboratedUnit` confirms identical `_street`, `house_number`, `postcode`) | Requires libpostal (`AddressParts`); returns `status = 'unavailable'` without downloading if absent. First use loads libpostal (`~3 GB` RSS) |
| `free_text` | $C$ | None | Diagnostic `jaro_winkler`, `character_jaccard` |

Record aggregation (`RecordWeight`) weights `person_name` and `material_text` at `0.50`, `company_name` at `0.30`, categorical `kind` at `0` (constraint only: mismatch zeroes `record_score` with `kind_conflict`), and all other kinds at `0.10`. A record pair requires at least **`2` usable ordinary fields** (`usable >= 2`); otherwise `record_status = 'insufficient'` and `record_score = NULL`. Classic lexical work is bounded by `MAX_CLASSIC_WORK = 262,144` code-point products (`unitsA * unitsB`), and cells `> 65,536` bytes or invalid UTF-8 receive status `'too_long'`/`'invalid'` without touching the tokenizer.

### Cross-line host Jaro–Winkler note

`FormulaHost` binds and executes the host DuckDB's own `jaro_winkler_similarity`, `jaro_similarity`, `levenshtein`, `damerau_levenshtein`, `hamming`, `lower`, and `nfc_normalize` functions directly (`HostCall`). Because DuckDB v1.5.6 and v2.0.1 differ subtly in how `jaro_winkler_similarity` handles non-ASCII strings, scores on non-ASCII pairs can differ slightly across DuckDB lines while normalization and weights stay identical. Phase X measurements over 16,023 pairs (`docs/api/12-text.md`, `bench/text/match-v3/host-score-differences.json`) recorded `0` delta on `address`, max `0.0170` on `material_text` (mean `7.3e-5`), max `0.0507` on `person_name` (mean `6.2e-4`), and max `0.0741` on `company_name` (mean `3.2e-4`).

---

## 6. Zero-Shot Span Extraction (`src/anofox_text_extract.cpp`, `src/anofox_text_extract_sql.cpp`)

### GLiNER2 `q8_0` architecture & 512-token overlapping windows

`text_extract(text, labels, threshold := 0.5, model := NULL)` runs `gliner2-multi-v1` (mDeBERTa-v3 backbone, quantized `q8_0`, 367 MiB, Apache-2.0) to extract arbitrary user-supplied entity labels (`MAX_LABELS = 32`, `MAX_WIDTH = 8` words, max text `16 MiB`).

1. **Word splitting & schema prompt (`Split`, `Prompt`):** Reproduces GLiNER2 2.2.0's Unicode word splitter (URLs, emails, mentions, hyphenated word runs, punctuation) with exact Python Unicode 15 lowercasing (`anofox_text_extract_unicode.inc`, including Turkish dotted `İ` and contextual Greek final sigma `ς`) while keeping half-open **original UTF-8 byte offsets**. Appends a synthetic terminal period (zero-width source range) unless the input ends in `.`, `!`, or `?`, and builds the prompt `( [P] entities ( [E] label_1 ... ) ) [SEP_TEXT] <word subwords>`.
2. **Overlapping 512-token windows (`Windows`):** Reserves schema tokens plus the terminal period's subword cost (`2` tokens). When a text exceeds the remaining budget, cuts strictly on whole-word boundaries with overlap retaining **both `>= 64` subwords and `>= MAX_WIDTH - 1 = 7` words** — guaranteeing that every representable 8-word span crossing a window cut appears intact in the following window.
3. **Decoding & merging (`RunIntBatch`, `Decode`, `Merge`):** Executes 5 `INT64` input tensors (`input_ids`, `attention_mask`, `word_indices`, `schema_indices`, `span_indices`) on a single full-budget executor (`single_executor = true`, `cache_entries = 1`). If the `counts` head argmax is class `0`, the window abstains. Otherwise, sigmoid span probabilities `>= threshold` are shifted by `w.byte_offset` and merged globally across all windows via per-label confidence-first greedy non-overlapping selection (different labels may overlap; ties break by ascending `(start, end, label)`).
4. **Per-connection pre-threshold cache (`ExtractCallerCache`):** When `anofox_tab_text_cache_size > 0` and `threshold >= CACHE_MIN_THRESHOLD (0.01f)`, runs `ExtractAll` at `0.01f` and caches merged postprocessed spans keyed by `(model, revision, format, text, labels)` so varying SQL thresholds reuse one forward pass.

### Duden D2 trailing period attachment (`Postprocess`)

Applied **once** after window merging against the full original text (so window boundaries are never mistaken for sentence ends): for any span with exact label `"unit"` whose Unicode case-folded text matches one of 17 reviewed EN/DE commerce abbreviations (`stck`, `stk`, `st`, `pck`, `pkt`, `ktn`, `kart`, `fl`, `rl`, `btl`, `gb`, `pcs`, `pc`, `pkg`, `ctn`, `ea`, `qty` — deliberately excluding SI symbols like `kg`, `mm`), if `text[span.end] == '.'`, `span.end` advances by `1` byte. The pass never inserts punctuation, runs no sentence-boundary heuristic (owner's Duden D2 rule), re-runs `Merge` to preserve per-label non-overlap, and is idempotent.

### When to use `text_extract` vs. `postal_parse_address`

- Use **`text_extract`** to *find* spans embedded in free-form prose (order notes, emails, support tickets — e.g. locating a street address, product name, quantity, and delivery date inside a paragraph).
- Use **`postal_parse_address`** (libpostal, see [Chapter 02](02-master-data-and-parsing.md)) once an address string is isolated and needs structured normalization into `road`, `house_number`, `postcode`, `city`, and `country` components.

---

## 7. Tiered ANN Record Deduplication (`src/anofox_text_dedupe*.cpp`)

### The problem & conceptual model

Naive pairwise record deduplication requires $\binom{n}{2}$ comparisons — 5 billion pairs and a 37 GiB similarity matrix for 100,000 rows. At the same time, deduplicating real enterprise records requires typed domain rules (a matching VAT/email should propose a candidate even when free-text descriptions differ, while a conflicting IBAN or `kind` must veto merging even if names are nearly identical) and reproducible clustering across thread counts and input orderings.

`text_dedupe_clusters` solves this by combining **source-wide typed preparation**, **dual blocking (exact strict keys + tiered Granite kNN/ANN)**, **symmetric C++ pair scoring**, and **buffer-managed Union-Find clustering** — with zero `O(n²)` matrices and zero cross-encoder or ad-hoc weights.

### Four-stage execution pipeline (`BindDedupe`, `BindSQLPlan`)

```mermaid
flowchart LR
    S["1. Source & Type Plan\nValidate unique binary IDs\nInfer kinds once source-wide"] --> P["2. __anofox_text_dedupe_prepare\nSort by (block, id) -> dense ordinals\nSingleton Granite embeddings\nSpillable PreparedRows + EmbeddingCache"]
    P --> K["3a. __anofox_text_dedupe_knn\n<= 2048: Exact AVX2\n> 2048 (2.0+): duckir -> vss -> Exact"]
    P --> ST["3b. __anofox_text_dedupe_strict\nWithin-block email/vat/iban/identifier\nSkip groups > max_strict_group (1000)"]
    K & ST --> U["External SQL UNION + GROUP BY\nCanonical pairs a < b"]
    U --> SC["4. __anofox_text_dedupe_score\nBoth orientations (a->b, b->a)\nVeto on strict_conflict / kind_conflict\nManagedComponents Union-Find (min ID root)"]
```

1. **Source validation & type plan (`src/anofox_text_dedupe_plan.cpp`):** Executes via `bind_replace` in the caller's transaction (`TEMP` tables and views supported). Validates that `id_column` and `block_by` columns have orderable scalar types (integer, decimal, date/time, UUID, or `VARCHAR <= 1 MiB` compared in binary collation), rejects `NULL` or duplicate IDs before inference, requires `>= 2` non-`kind` columns, and reuses `BuildDedupeTypePlan` to infer column kinds *once* over the full source (never on candidate pairs). `block_by` groups rows with `IS NOT DISTINCT FROM` semantics (`NULL` matches `NULL`).
2. **Prepared spillable storage (`src/include/anofox_text_dedupe_prepare.hpp`, `anofox_text_dedupe_rows.hpp`):** Rows arrive ordered by `(block_tuple, id)` and receive dense `0..n-1` ordinals. Each row's fields are prepared once via `RecordFormulaEvaluator::PrepareView`. Fuzzy fields (`person_name`, `company_name`, `address`, `material_text`, `free_text`) concatenate in column order with `" | "` (skipping `invalid` UTF-8 and `> 65,536`-byte cells while preserving their scorer statuses) to form the retrieval text. Granite embeddings are computed as **concurrent singleton uncoalesced forwards** (`coalesce = false`, `min(8, threads)` executors) so every vector is bit-identical across thread counts and row orders. Prepared rows live in `<= 1 MiB` `ColumnDataCollection` parts; 768-float retrieval and field vectors live in spillable `ManagedAppendArray`s backed by DuckDB's `BufferManager`; deduplicated texts hit `EmbeddingCache` (budget `min(min(32768, anofox_tab_text_cache_size) * 4096, memory_limit / 16)`, `0` when `cache_size = 0`, ceiling `128 MiB`, deterministic key-order eviction).
3. **Dual candidate generation (`src/anofox_text_dedupe_execution.cpp`, `src/include/anofox_text_dedupe_candidates.hpp`):**
   - **Strict exact blocking (`__anofox_text_dedupe_strict`):** Emits within-block pairs sharing a valid normalized `email`, `vat`, `iban`, or `identifier` in the **same** column. Because `identifier` accepts placeholders like `'0'` or `'N/A'` without a blacklist, any strict group larger than `max_strict_group` (default and ceiling `1000`) is **skipped completely** (neither truncated nor failing), logging a `Warn` trace and incrementing per-row `strict_groups_skipped_count`. Strict candidates still require `>= 2` usable ordinary fields to form an edge.
   - **Tiered kNN / ANN retrieval (`BlockCandidates`, `ANN_BLOCK_THRESHOLD = 2048`, `retrieval ∈ {'auto', 'exact', 'duckir', 'vss'}`):**
     - **Exact AVX2 (`ForEachExactCandidate` in `src/include/anofox_text_dedupe_kernel.hpp`):** Always used for `retrieval = 'exact'`, DuckDB `< 2.0` (`!IS_DUCKDB_2_OR_LATER`), and blocks `<= 2048` rows under `'auto'`. Tiles up to `1,024` query vectors against `4,096` candidate vectors in flat contiguous arrays (`queries_flat`, `candidates_flat`) inside `min(256 MiB, memory_limit / 8)` scratch (shrinking gracefully down to one-query/one-peer tiles on pressure). Computes dot products via 8-lane `CatalogueDotScore` and maintains per-query top-`k` min-heaps storing `{-dot, peer}` so score ties break deterministically toward the smallest peer ordinal.
     - **Tiered local-only ANN on DuckDB 2.0+ (`size > 2048` under `'auto'`):** Probes locally installed extensions on a sibling connection via `duckdb_extensions()` (`installed = true`) before `LOAD` — guaranteeing **zero network `INSTALL`** and never mutating global settings:
       1. Tries **`duckir`** (`CREATE INDEX ... USING DUCKIR_VSS (v) WITH (metric = 'cosine')` on a private `temp.main.__anofox_dedupe_vecs` table — safe on `READ_ONLY` main databases). **Zero-variance guard:** `RunIndexJoinCandidates` checks whether all valid vectors in the block are identical before indexing (avoiding upstream `duckir` `skmeans` segfaults): `'auto'` falls through to `vss` → Exact AVX2, while explicit `retrieval := 'duckir'` raises `InvalidInputException`.
       2. On unavailability or non-interruption failure, tries **`vss`** (`USING HNSW (v) WITH (metric = 'cosine')`).
       3. Falls back to **Exact AVX2** if neither ANN extension is installed locally.
       4. Queries via `LATERAL (SELECT oid FROM temp.main.__anofox_dedupe_vecs ORDER BY array_cosine_distance(v, q.v) LIMIT k + 1) n WHERE q.oid != n.oid` (keeping `!=` outside `LATERAL` to preserve index-join pushdown). Cancellation (`InterruptException`) propagates immediately and never triggers fallback across backends.
     - Directed pairs from both sources are canonicalized `a < b` and externally deduplicated via SQL `GROUP BY`.
4. **Symmetric C++ pair scoring & deterministic Union-Find (`src/anofox_text_dedupe.cpp`, `src/include/anofox_text_dedupe_storage.hpp`):**
   - Workers (up to `8`, bounded by one `<= 256 MiB` `BudgetReservation`, each holding one warmed-up `RecordFormulaEvaluator` and a lock-free 4-slot `PreparedRows::Reader`) score contiguous `a`-runs in parallel and emit results in exact input order (`ScoreOrderedRunsWithWorker`).
   - **Symmetric orientation rule (`ScorePair`):** Evaluates **both** `(a -> b)` and `(b -> a)` serially in column `ord` order. Picks `max(score(a,b), score(b,a))` when both statuses are `'ok'` (ties choose `a_to_b`); if either orientation abstains, retains the abstention (`NULL` score, no edge).
   - **Edge & veto predicate:** An edge forms iff both orientations are `'ok'`, `score >= threshold` (finite), and **neither** orientation reports a `strict_conflict` or `kind_conflict`. Even `threshold := 0.0` cannot bypass a veto.
   - **Union-Find (`ManagedComponents`):** Buffer-managed spillable `ManagedArray<ComponentRow>` with path compression. Unions always attach the larger ordinal root under the smaller (`if (x > y) swap(x, y)`), guaranteeing `cluster_id` is the **smallest binary/typed ID** in the component regardless of pair arrival order. `best_match_id` tracks the highest-scored incident accepted edge (ties broken by smallest peer ID). Components exceeding `50` rows emit a `Warn` trace noting single-link transitive chaining risk (endpoints of a chain can disagree despite valid intermediate edges).

### Frozen defaults & honest benchmark record (Selection v2 vs. blind `heldout9`)

The defaults **`block_k = 20`**, **`threshold = 0.93`**, **`retrieval = 'auto'`**, **`ANN_BLOCK_THRESHOLD = 2048`**, **`max_strict_group = 1000`** were frozen via **Selection v2** on the spent `heldout7` grid (`bench/text/dedupe/selection/REPORT.md`, `bench/text/gates.json`):

- Selection v1 (`block_k = 50, threshold = 0.89`) had failed `heldout8` materials (`P = 0.699` EN / `0.724` DE).
- Selection v2 required `P >= 0.95` and `R >= 0.85` across overall, EN, DE, and all six core cohorts (`customers`/`vendors`/`materials` × `EN`/`DE`), maximizing normalized worst-floor margin (`0.001` band favoring smaller `block_k`). On `heldout7`, 12 of 204 grid points passed; `(20, 0.93)` achieved overall `P = 0.9785 / R = 0.9702` with all six cohorts passing (`worst_floor_margin = 0.2943`), and explicit `duckir` and `vss` runs matched Exact `TP`/`FP`/`FN` identically.

On the **single blind `heldout9` confirmation run** (`4,140` core rows across 6 cohorts, zero overlap across 20 audited identity buckets, run once with zero retuning — `bench/text/dedupe/heldout9/REPORT.md`, `bench/text/gates.json`), results split sharply by domain:

| Cohort (blind `heldout9`, `k=20, t=0.93`) | TP | FP | FN | Precision | Recall | Gate (`P >= 0.95`, `R >= 0.85`) |
|---|---:|---:|---:|---:|---:|---|
| `customers_EN` | 914 | 0 | 96 | **1.0000** | **0.9050** | **PASS** |
| `vendors_EN` | 959 | 0 | 51 | **1.0000** | **0.9495** | **PASS** |
| `vendors_DE` | 982 | 0 | 28 | **1.0000** | **0.9723** | **PASS** |
| `customers_DE` | 696 | 0 | 314 | **1.0000** | **0.6891** | **FAIL** (`R < 0.85`; `2,634` abstained candidates) |
| `materials_EN` | 1,010 | 1,310 | 0 | **0.4353** | **1.0000** | **FAIL** (`P < 0.95`) |
| `materials_DE` | 1,010 | 1,117 | 0 | **0.4748** | **1.0000** | **FAIL** (`P < 0.95`) |
| **Overall** | 5,571 | 2,427 | 489 | **0.6965** | **0.9193** | **FAIL** |

Two concrete architectural failure modes drove the blind-gate miss and remain open engineering lessons:
1. **Multi-column `material_text` score dilution (`materials_EN`/`materials_DE`):** When `family` and `series` are mapped as separate `material_text` columns alongside `description`, items sharing `family` + `series` score near `1.0` on two of the three `0.50`-weighted fields; if a differing technical specification (`DN`, `PN`, `L`, grade, seal, voltage) in `description` does not trigger a strict `MaterialConflicts` veto, the weighted mean still clears `0.93`, merging distinct SKUs into components up to 35 rows. (Series siblings and spare-vs-finished hard negatives still scored `P = 1.0000`.)
2. **German customer abstention (`customers_DE`):** Zero false positives (`P = 1.0000`), but `2,634` candidate pairs abstained (`abstained = 0` in all other five core runs), splitting 102 of 180 non-singleton entities across `AT`/`CH`/`DE` when a strict field (such as a phone number under one region or unparseable contact field) turned pair status to `'invalid'`/`'ambiguous'` rather than passing through.

Resource budgets recorded in `bench/text/gates.json` target 100k single-block runs within `14 GiB` peak RSS (`15,032,385,536` bytes), `<= 600 s` wall time under `duckir`/`vss` (`<= 1800 s` exact), `<= 2 GiB` temp disk, and `<= 5.0 s` p99 cancellation latency.

### Division of labor with `anofox-similarity`

| Capability | Owner | Boundary & interop |
|---|---|---|
| Local neural embeddings (`text_embed`), hybrid catalogue mapping, typed field/record scoring, GLiNER2 span extraction, self-contained `text_dedupe_clusters` | **`anofox-tabular`** | Self-contained typed record matching and clustering; makes no schema-compatibility promise with `cluster_matches` |
| MinHash / LSH blocking, Weisfeiler–Lehman graph kernels, generic `cluster_matches`, threshold/score calibration, `parse_quantity` unit normalization | **`anofox-similarity`** | Complementary community extension: pair `text_extract` quantity/unit spans with `parse_quantity`, or feed `output := 'pairs'` scores into `anofox-similarity` for task-specific threshold calibration |

---

## Source Map

| File | Responsibility |
|---|---|
| `src/anofox_text_runtime.cpp` · `src/include/anofox_text_runtime.hpp` | `DownloadToFileAtomic`, `VerifyArtifact`, `IsTextModelURL`, `MappedFile` + `ReleasePages`, `TextGgmlModel` executor pool, `TextInterruptScope`, `BatchLimit` coalescing |
| `src/anofox_text.cpp` · `src/include/anofox_text_settings.hpp` · `src/anofox_text_*registry.inc` | `text_model_status`, `text_download_model`, pinned SHA-256 model registries, `RegisterTextAliasPair` + `TextAliasWriteState` |
| `src/anofox_tokenizer_unigram.cpp` · `src/include/anofox_tokenizer_unigram.hpp` | SentencePiece-Unigram Viterbi decoder, Darts `CharsMap`, flattened CSR byte `Trie`, UTF-8 byte offsets, resource caps |
| `src/anofox_text_embed.cpp` · `src/anofox_text_embed_sql.cpp` | `granite-embedding-278m-multilingual` (768-d CLS) & `multilingual-e5-small` (384-d mean), length buckets, host L2 normalization, `AcquireEmbedder` |
| `src/anofox_text_catalogue.cpp` · `src/anofox_text_catalogue_storage.inc` · `src/include/anofox_text_catalogue_*.hpp` | `text_map_to_catalogue`: `bind_replace` collector barrier, resident vs. spill budget (`25%` `memory_limit`), 64B-aligned CSR blocks, L1 tiling, 8-lane `CatalogueDotScore` |
| `src/anofox_text_numbers.cpp` · `src/include/anofox_text_numbers.hpp` | 9-rule technical number extractor (`NPS->DN`, `DN`, `PN`, tuples, standards, units, codes), exact string decimal shifting, asymmetric `Tversky` (`0.25`) |
| `src/anofox_text_match.cpp` · `src/anofox_text_match_records.cpp` · `src/include/anofox_text_match_*.hpp` | `text_match_score`, `text_match_records`, `text_match_types`, `RecordFormulaEvaluator`, `FormulaHost` Jaro–Winkler delegation, company/address/material v3 rules & `CodeConflict` |
| `src/anofox_text_extract.cpp` · `src/anofox_text_extract_sql.cpp` · `src/include/anofox_text_extract.hpp` | `text_extract`: GLiNER2 `q8_0`, 512-token overlapping windows (`>= 64` subwords & `>= 7` words), count gate, `Merge`, Duden D2 `Postprocess`, `ExtractCallerCache` |
| `src/anofox_text_dedupe.cpp` · `src/anofox_text_dedupe_plan.cpp` · `src/anofox_text_dedupe_execution.cpp` · `src/include/anofox_text_dedupe_*.hpp` | `text_dedupe_clusters`: source-wide type plan, spillable `PreparedRows`, `EmbeddingCache`, `BlockCandidates` (`Exact` / `duckir` / `vss`), `ForEachExactCandidate`, `ScorePair`, `ManagedComponents` Union-Find |

> **See in practice:**
> - **Guides (Track 1):** [Text Cleansing Workflows](../guides/text-cleansing.md)
> - **API & Configuration:** [12 — Local Text Models](../api/12-text.md) · [Configuration: Text Models](../reference/configuration.md#text-models) · [Network & Privacy](../reference/network-and-privacy.md)
> - **Design & Benchmarks:** [Tokenizers](../dev/tokenizers.md) · [GLiNER2 Extraction](../dev/text-extract.md) · [Dedupe Design](../dev/text-dedupe-design.md) · [gates.json](../../bench/text/gates.json) · [Selection v2 Report](../../bench/text/dedupe/selection/REPORT.md) · [Blind heldout9 Report](../../bench/text/dedupe/heldout9/REPORT.md)
> - **Tests:** [anofox_text_embed_granite.test](../../test/sql/anofox_text_embed_granite.test) · [anofox_text_catalogue_budget.test](../../test/sql/anofox_text_catalogue_budget.test) · [anofox_text_match_material_v3.test](../../test/sql/anofox_text_match_material_v3.test) · [anofox_text_extract_models.test](../../test/sql/anofox_text_extract_models.test) · [anofox_text_dedupe_retrieval_ann.test](../../test/sql/anofox_text_dedupe_retrieval_ann.test) · [text_e2e_dedupe.test](../../test/sql/text_e2e_dedupe.test) · C++ tests: [test_text_runtime.cpp](../../test/cpp/test_text_runtime.cpp) · [test_tokenizer_unigram.cpp](../../test/cpp/test_tokenizer_unigram.cpp) · [test_text_dedupe_kernel.cpp](../../test/cpp/test_text_dedupe_kernel.cpp)
