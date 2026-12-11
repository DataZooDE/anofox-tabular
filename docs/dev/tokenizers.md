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
Unicode NFKC. Replace supports literal strings and RE2-compatible regexes; the
pinned models use ` {2,}`. This is not a general implementation of every HF
normalizer, pre-tokenizer or regex dialect. Unsupported pipeline types fail load.

`Load` returns false and logs a prefixed error on missing/invalid assets; a failed
reload clears the loaded model. Encode before load, invalid UTF-8, an unknown
character without `unk_id`, and a positive maximum smaller than the template's
special-token count raise `std::invalid_argument` with `unigram_tokenizer:`.
After load, encoding is const and has no shared mutable state. Do not reload
concurrently with encoding. No external SentencePiece library is required.

A maximum of zero disables truncation. Positive limits include template tokens;
right truncation uses HF `longest_first`, including its odd-budget tie rule.
Truncation is traced at debug level. Call arguments control truncation; serialized
HF truncation/padding settings do not automatically truncate or pad output.
`PaddingTokenId()` exposes the configured padding ID for the caller.

`ITokenizer` has optional pair/max-length overloads. Legacy WordPiece keeps its
existing encoding behavior and leaves `TokenizedInput::type_ids` empty; it raises
an explicit unsupported-operation error for pair or bounded encoding. New
Unigram results populate all three vectors. Existing NER window helpers remain
WordPiece-specific.

**Design boundary:** revision 2 of `text-models-design.md` assigns each text-model
pair half its budget. Lane T requests HF `longest_first` here. The future SQL
adapter must enforce its half-budget policy separately; this tokenizer does not
change that design contract.

## Reproduce parity and throughput

From the repository root:

```bash
uv run tools/tokenizer_goldens/gen_unigram.py
DATAZOO_DISABLE_TELEMETRY=1 CMAKE_BUILD_PARALLEL_LEVEL=8 \
  VCPKG_ROOT=/home/jr/.local/share/vcpkg GEN=ninja make release
DATAZOO_DISABLE_TELEMETRY=1 build/release/test/unittest '[unigram]'
uv run tools/tokenizer_goldens/gen_unigram.py --benchmark-only
DATAZOO_DISABLE_TELEMETRY=1 build/release/test/unittest '[unigram-benchmark]'
```

The generator pins `tokenizers==0.22.1`, Transformers and its conversion
dependencies. `tools/tokenizer_goldens/models.json` pins model revisions and
SHA-256 hashes. The references are multilingual-e5-small, paraphrase-multilingual-
MiniLM-L12-v2, mmarco-mMiniLMv2-L12-H384-v1, and mdeberta-v3-base. Microsoft publishes
only `spm.model`: its pinned Transformers fast conversion supplies `tokenizer.json`.
That converter disables byte fallback; synthetic fixtures independently exercise
HF Unigram's byte-fallback path.

The corpus contains 5,000 strings sampled round-robin from Lane E's vendor,
material, note, Febrl and GLEIF fixtures, plus Unicode/whitespace/control/special-token
and long-input cases. `--corpus PATH` overrides the read-only Lane E fixture root.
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
template special tokens. Results and validation evidence are recorded in
`.codex-commits.md`.
