# Tokenizers

`UnigramTokenizer` (`src/include/anofox_tokenizer_unigram.hpp`) reads an HF
`tokenizer.json` and implements `ITokenizer`. Loading is explicit and local; this
class makes no network requests. There is no new SQL API or NER model selection.

```cpp
UnigramTokenizer tokenizer;
if (!tokenizer.Load("tokenizer.json")) { /* error details are in AnofoxTrace */ }
auto single = tokenizer.Encode("Müller GmbH", 512);
auto pair = tokenizer.EncodePair("Müller", "Mueller GmbH", 512);
// single.ids, single.type_ids, single.offsets
```

Offsets are half-open **original UTF-8 byte ranges**. Pair offsets are relative
to the corresponding input, and template special tokens have `(0, 0)`. Type IDs
come from the template (XLM-R uses zero throughout; DeBERTa gives B type one).
Do not infer sequence identity from XLM-R type IDs. Added tokens appearing in the
input keep their input offsets, even when they are special tokens.

The supported pipeline is Sequence/Precompiled/Strip/Replace/Lowercase normalization,
Sequence/WhitespaceSplit/Metaspace pre-tokenization, scored Unigram Viterbi,
unknown fusion and optional byte fallback, added tokens, and TemplateProcessing.
Precompiled parses SentencePiece's base64 Darts charsmap, including its rewrite
strings. It follows HF's grapheme and alignment behavior rather than substituting
Unicode NFKC. Replace supports literal strings and the audited regex ` {2,}`.
Other regexes, including RE2's ASCII `\w`, `\s`, `\d`, boundary shorthands and
POSIX classes, fail load rather than silently differ from HF. Unsupported pipeline
types also fail load. Added-token word boundaries use a generated Unicode table
pinned to HF 0.22.1; regenerate it with
`uv run tools/tokenizer_goldens/gen_word_ranges.py`.

`Load` returns false and logs a prefixed error on missing/invalid assets; a failed
reload clears the loaded model. Encode before load, invalid UTF-8, an unknown
candidate that wins without `unk_id`, and a positive maximum smaller than the template's
special-token count raise `std::invalid_argument` with `unigram_tokenizer:`.
Each encoding call holds an atomic immutable model snapshot: concurrent reloads
are safe, and in-flight calls retain their original model. Failed reloads clear
the model for subsequent calls. No external SentencePiece library is required.

Loading and encoding enforce these resource limits:

| Resource | Limit |
| --- | --- |
| JSON asset | 64 MiB |
| Pipeline nesting | 8 levels |
| Normalizer and pre-tokenizer nodes combined | 128 |
| Input bytes, combined for a pair | 64 KiB |
| Intermediate normalized code points | min(262,144, 32 × input bytes + 1,024) |
| Vocabulary and added-token piece bytes | 1,024 |
| Token IDs | 0 ≤ ID < 2³¹ |

Normalization shares its output budget across spans and both pair inputs. Growth
checks precede insertion, including when a small token limit is requested.
Exceeding a limit raises a prefixed error; input bytes are never silently cut.
Malformed charsmap transitions and replacement boundaries fail during loading.

`VocabularySize()` counts the base vocabulary; `MaxTokenId()` includes sparse
added-token IDs, all template specials and padding. Before publishing a matched
model/tokenizer, the inference adapter **must check
`MaxTokenId() < embedding_rows`**. Reloading a tokenizer independently of its
embedding model requires coordination by that adapter.

A maximum of zero disables truncation. Positive limits include template tokens;
right truncation uses HF `longest_first`, including its odd-budget tie rule.
Truncation is traced at debug level. Call arguments control truncation; serialized
HF truncation/padding settings do not automatically truncate or pad output.
`PaddingTokenId()` exposes the configured padding ID for the caller.

`ITokenizer` has optional pair/max-length overloads. Legacy WordPiece keeps its
existing encoding behavior and leaves `TokenizedInput::type_ids` empty; it raises
an explicit unsupported-operation error for pair or bounded encoding. New
Unigram results populate all three vectors. `TokenizedInput::Truncate` keeps
IDs, offsets and populated type IDs aligned. Existing NER window helpers remain
WordPiece-specific.

**Adapter policy:** text-model pairs assign half their budget to each input.
The SQL adapter must enforce that policy separately from this tokenizer's HF
`longest_first` behavior.

## Reproduce parity and throughput

From the repository root, with `VCPKG_ROOT` set to your vcpkg installation:

```bash
uv run tools/tokenizer_goldens/gen_unigram.py --corpus path/to/text-fixtures
DATAZOO_DISABLE_TELEMETRY=1 CMAKE_BUILD_PARALLEL_LEVEL=8 \
  GEN=ninja make release
DATAZOO_DISABLE_TELEMETRY=1 build/release/test/unittest '[unigram]'
uv run tools/tokenizer_goldens/gen_unigram.py --benchmark-only
DATAZOO_DISABLE_TELEMETRY=1 build/release/test/unittest '[unigram-benchmark]'
```

The generator pins `tokenizers==0.22.1`, Transformers and its conversion
dependencies. `tools/tokenizer_goldens/models.json` pins model revisions and
SHA-256 hashes. The references are multilingual-e5-small, paraphrase-multilingual-
MiniLM-L12-v2, a legacy XLM-R cross-encoder tokenizer, and mdeberta-v3-base. Microsoft publishes
only `spm.model`: its pinned Transformers fast conversion supplies `tokenizer.json`.
That converter disables byte fallback; synthetic fixtures independently exercise
HF Unigram's byte-fallback path.

The corpus contains 5,000 strings sampled round-robin from the vendor,
material, note, Febrl and GLEIF fixtures, plus Unicode/whitespace/control/special-token
and long-input cases. `--corpus PATH` supplies the required read-only fixture directory.
Each reference records singles and pairs, unlimited and truncated at 16/512,
converting HF character offsets to original UTF-8 bytes. Four synthetic models
cover additional normalizer, added-token, prepend-scheme and byte-fallback paths.
`--synthetic-only` generates those without downloading model assets.

Assets and generated goldens live in ignored `test/data/tokenizer_unigram/`.
`--output PATH` changes the generator destination; set `ANOFOX_UNIGRAM_FIXTURES`
to the same path for C++ tests. Missing assets produce an explicit SKIP warning;
the small C++ contract test always runs. No downloaded model or large golden is
committed. Benchmarks require the assets and fail if they are absent.

The benchmark uses one warmup pass and five timed passes over the identical saved
corpus, with one encode per string, no truncation and one thread. Model loading is
excluded. HF runs its Rust implementation through the Python binding with
`TOKENIZERS_PARALLELISM=false`; C++ runs in Catch's release test binary. Both count
template special tokens. The saved corpus and model hashes make the comparison
reproducible; `--benchmark-only` reuses them without regeneration.

Measured on the shared Linux development host, release build, 2026-12-11:

| Model | HF Rust tokens/s | C++ tokens/s | C++ / HF |
| --- | ---: | ---: | ---: |
| multilingual-e5-small | 539,359 | 1,303,050 | 2.42× |
| paraphrase-multilingual-MiniLM-L12-v2 | 221,273 | 1,414,020 | 6.39× |
| Legacy XLM-R cross-encoder reference | 470,796 | 1,245,140 | 2.64× |
| mdeberta-v3-base | 644,477 | 1,236,030 | 1.92× |

All exceed the target of at least half HF throughput. These are local timings,
subject to shared-host load, rather than a portable performance guarantee.
The parity suite verifies 121,488 encodings, including IDs, type IDs and offsets.
