# NER export tools

Export the original, pinned Hugging Face token classifiers for the ggml backend.
This tooling does not change the extension. Source revisions match `tools/ner_goldens`.
Use Python 3.12 and uv; PyTorch comes from the explicit CPU wheel index.

```bash
export UV_CACHE_DIR="$HOME/.cache/anofox-ner-bench/uv"
uv sync --project tools/export_ner --python 3.12 --locked
cmake -S tools/export_ner/lower_check \
  -B /home/jr/Projects/datazoo/anofox-ggml-adapter-q8/build/ner_lower_check \
  -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DADAPTER_DIR=/home/jr/Projects/datazoo/anofox-ggml-adapter-q8
cmake --build /home/jr/Projects/datazoo/anofox-ggml-adapter-q8/build/ner_lower_check -j 4
uv run --project tools/export_ner tools/export_ner/export.py \
  --model distilbert-en --out "$HOME/.cache/anofox-ner-models"
```

Repeat with `distilbert-multi` and `bert-multi`. Build against adapter commit
`416d5a114293d2dd4cf30c6fb82a6d2f45372c12` or a compatible q6_K revision.
The build supplies the native `QuantizeQ6_K` helper for bulk packing. Override its
path with `ANOFOX_NER_Q6_LIBRARY`; when the default library is absent the exporter
uses the vendored Python reference directly (correct, but slow for full tables).
Every native packing process first verifies byte parity against that reference.
 Full fp32 reference graphs live in
`~/.cache/anofox-ner-bench/export_ner/<model>/fp32.onnx`. Source snapshots reuse the
baseline's pinned cache under `~/.cache/anofox-ner-bench/huggingface`.

The exporter uses eager attention and the legacy TorchScript exporter, opset 17,
dynamic B and T, int64 input_ids/attention_mask (plus token_type_ids for BERT), and
float32 logits [B,T,L]. Constant-folded Linear weights become MatMul right operands.
Each initializer is checked byte-for-byte against a source parameter or its
transpose before its payload is removed. `tensor_map.json` records that mapping.

The external-initializer design follows anofox-decide's
`tools/export_julia/src/export_julia/{export,weight_free}.py`. All initializers are
external; small Constant-node tensors remain in the graph. The graph requires the
custom loader: ONNX external-data offsets do not describe packed safetensors data.

License texts are unmodified SPDX license-list-data v3.27.0 files:
https://github.com/spdx/license-list-data/tree/v3.27.0/text (Apache-2.0 and AFL-3.0).
Model cards credit the original authors and retain each model's license.

## Packed artifact contract (version 2)

The repository layout is `DataZooDE/anofox-ner-models/<model>/` with:
`graph.onnx`, `model.q8_0.safetensors`, `tensor_map.json`, `vocab.txt`, `config.json`,
`LICENSE`, and `README.md`. The root contains `README.md` and `manifest.json`.
The tensor map is an extra, explicit artifact alongside the six requested files.
`model.q8_0.safetensors` retains its existing filename but now contains mixed
q6_K/q8_0/f32 tensors; the filename must never determine a tensor's type.
Version 2 distinguishes this contract from the prior q8_0-only format; readers
must reject unsupported formats. The root manifest's independent schema remains 1.

Every graph initializer remains ONNX FLOAT with its original logical shape and
name, but has no data. Its external `location` is `model.q8_0.safetensors`.
The adapter resolves by initializer name, using `tensor_map.json` format_version 2:

```json
{
  "format_version": 2,
  "initializers": {
    "onnx::MatMul_123": {
      "key": "onnx::MatMul_123",
      "source_key": "classifier.weight",
      "source_transposed": true,
      "logical_shape": [768, 9],
      "ggml_type": "q8_0",
      "transposed": true
    }
  }
}
```

`source_transposed` describes the source checkpoint → ONNX transformation;
`transposed` describes ONNX → packed storage. These are separate transformations.
For each key, safetensors `__metadata__["tensor:" + key]` is a JSON **string** with
`logical_shape`, `ggml_type`, and boolean `transposed`, identical to the map.
`__metadata__["format"]` is `anofox-ner-weights-v2`. Reject disagreements, unknown
formats, unexpected types, shapes, byte counts or layouts before execution.

* `ggml_type=q6_K`: word-embedding Gather only; safetensors dtype `U8`, physical
  shape `[logical_element_count / 256 * 210]`, `transposed=false`. Each ONNX row
  contains a multiple of 256 values. A block stores 128 low-bit bytes `ql`, 64
  high-bit bytes `qh`, 16 signed int8 group scales, then a little-endian fp16
  super-block scale `d` (210 bytes, no padding). In each 128-value half, low
  nibbles at `ql[0:32]` / `ql[32:64]` represent groups 0/1; their high nibbles
  represent groups 2/3. `qh[0:32]` supplies the upper two bits for those four
  groups in bits 0–1, 2–3, 4–5 and 6–7. The decoded value is
  `(d * scales[i // 16]) * (level[i] - 32)`. Scales use the reference's float32
  weighted search and nearest-even rounding. No transpose is permitted.
* `ggml_type=q8_0`: safetensors dtype `U8`, physical shape `[packed_byte_count]`.
  Every 32 float values become 34 bytes: a little-endian IEEE fp16 scale followed
  by 32 signed int8 values, without padding. Each row's inner dimension must be
  divisible by 32. Quantization uses float32 max-abs/127 and round-to-nearest with
  ties away from zero; stored fp16 scale rounding happens after integer codes.
* MatMul right operands and Gemm transB=0 use contiguous rows of the **transposed**
  ONNX matrix (`transposed=true`); Gemm transB=1 uses original rows (`false`).
  Word-embedding Gather uses q6_K in original rows. Every consumer must support its layout.
* `ggml_type=f32`: safetensors dtype `F32`, physical shape equals `logical_shape`,
  little-endian row-major floats, `transposed=false`. Biases, LayerNorm parameters,
  position/type embeddings and unsupported consumers stay f32.

`q8_0.py` is vendored unchanged from anofox-ggml-adapter commit
`80827c600a715c0d55d3d32cac2b9df13ccbc4e5` (MIT; text in
`licenses/anofox-ggml-adapter-MIT.txt`). `tests/reference.q8` comes from that commit's
Python/C++ byte-parity fixture. `q6_k.py` is vendored unchanged from adapter commit
`416d5a114293d2dd4cf30c6fb82a6d2f45372c12`; `tests/reference.q6` is its 4,096-value
Python/C++ parity fixture. Its ggml reference algorithm is MIT, with the full
copyright/license in `licenses/ggml-MIT.txt`. `q6_pack.py` uses that reference or
the adapter's public C++ helper, after a byte-parity check. Both numpy decoders
are independently implemented in `quantize.py`; tests also compare the q6_K
decoder bit-for-bit against ggml on random 768-wide rows. The loader maps the safetensors file, retains it for the executor
lifetime, and returns `ExternalWeight`: logical element `count`, packed `bytes`,
`byte_size`, `WeightType::Q6_K` or `Q8_0`, and `transposed`; f32 uses `data` and onnx_type=1.
The adapter copies packed bytes once; f32 caller-backed buffers can remain mapped.

`config.json` preserves the source configuration and adds `uses_token_type_ids`,
`do_lower_case=false`, source repo and revision. `id2label`, `model_type`, and
`max_position_embeddings` are retained. Vocabulary line number is its token ID.

The root manifest records sizes in bytes, SHA-256 for every per-model file,
source revisions, and the root README. `hf_revision=null` is deliberate until a
human uploads and pins the destination commit. The manifest cannot hash itself.
Model download/disk totals include all seven model files; shared root README and
manifest overhead is separately reported in results. Verification-only fp32
checkpoints and raw predictions are outside the upload directory.

## Verification

```bash
uv run --project tools/export_ner pytest tools/export_ner/tests -q \
  --basetemp="$HOME/.cache/anofox-ner-bench/export_ner/pytest-q6"
# Run for each model; exit 1 also reports a completed check with a failed size gate.
uv run --project tools/export_ner tools/export_ner/check.py --model bert-multi
```

The dev-only ONNX Runtime oracle has optimizations disabled and one CPU thread.
(a) original PyTorch fp32, (b) exported fp32 ONNX, (c) independent numpy q6_K/q8_0 decode injected
into the external graph. fp32 uses original trained weights, not reconstructed
quantized weights. Checks include all 30 goldens and 200 WikiANN test sentences:
first 200 English rows for English; first 20 rows of each of the ten baseline
languages for multilingual models. Dataset revisions and parquet checksums come
from `bench/ner/corpus.py` and are recorded in the results. No test corpus is shipped.
Fast-tokenizer IDs and original argmax labels must reproduce the golden files.
B=2 with unequal padded sequence lengths additionally checks dynamic shapes/masks.

The primary token agreement excludes special tokens; all-token agreement is also
recorded. Entity agreement is exact BIO `(type, start, end)` micro F1 relative to
original PyTorch predictions, plus the fraction of sentences with identical entity
sets. Orphan I begins an entity; special tokens are ignored. All model labels,
including DATE, are retained. This is **not** SQL-level F1 against annotated truth:
no confidence floor, type filtering, word widening or PII dictionary fallback.
The full OpenVINO baseline gates must be run during backend integration.

```bash
cmake -S tools/export_ner/lower_check \
  -B /home/jr/Projects/datazoo/anofox-ggml-adapter-q8/build/ner_lower_check \
  -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DADAPTER_DIR=/home/jr/Projects/datazoo/anofox-ggml-adapter-q8
cmake --build /home/jr/Projects/datazoo/anofox-ggml-adapter-q8/build/ner_lower_check -j 4
# Substitute each model name below.
/home/jr/Projects/datazoo/anofox-ggml-adapter-q8/build/ner_lower_check/ner_lower_check \
  "$HOME/.cache/anofox-ner-models/bert-multi" \
  "$HOME/.cache/anofox-ner-bench/export_ner/bert-multi/lower_inputs.json" \
  "$HOME/.cache/anofox-ner-bench/export_ner/bert-multi/lower_result.json"
uv run --project tools/export_ner tools/export_ner/lower_check/report.py --model bert-multi
```

The standalone CMake project uses a system `nlohmann_json` development package.
It compiles the adapter sources through the adapter's public consumer CMake API;
only its `build/ner_lower_check` directory is written. The runner memory-maps
safetensors, validates types/shapes/layouts/ranges, supplies int64 input tensors,
uses CPU `WeightType::Q8_0` and `gather_weight_type=WeightType::F32`, and stops at
the first refusal. The word table is injected as `ExternalWeight::Q6_K`, which
takes precedence over the automatic F32 setting. Thus position/type tables remain
f32 in both storage and execution. Both paths now run the same 230 sentences;
`report.py` retains separate all/goldens/WikiANN metrics. Its JSON contains
max logit error, token agreement and resident weight bytes; `report.py` adds BIO
entity agreement. ggml performs quantized activation dot products too, so it need
not reproduce the dequantized-weight float32 ONNX logits within fp32 tolerance.
`ResidentWeightBytes()` excludes the original mapped packed buffers, activations
and allocator padding; it is not process RSS.

Position embeddings (512×768) and BERT type embeddings (2×768) do have 256-aligned
rows. They remain f32 because the word-table conversion alone passes the size
gates. Their maximum additional q6_K savings are only 1,250,304 and 4,884 bytes,
respectively; no extra quantization loss is necessary. Unlike the prior implicit
Gather setting, the explicit F32 setting preserves BERT's type table at runtime.
All 400 non-word tensors were verified byte-identical to the prior export.

The former `check_embedding.py` experiment is superseded by actual pre-packed
artifacts and full Python/ggml checks. Its earlier measurements are available in
Git history; the current results contain measured sizes rather than estimates.
See [results.md](results.md) and `results/*.json`.
After all model checks, collect the report and measured JSON summaries:

```bash
uv run --project tools/export_ner tools/export_ner/collect_results.py
```

This also verifies every manifest file and the checked graph/weights/map hashes.
Raw inputs/logits and verification outputs stay in `~/.cache/anofox-ner-bench/export_ner`.

## Manifest and later human upload

After exporting all models, copy the cache manifest for the later registry generator:

```bash
cp "$HOME/.cache/anofox-ner-models/manifest.json" tools/export_ner/manifest.json
```

No command in the exporter uploads files. Once the DataZooDE org/repository exists
and the full backend integration gates pass, a human can review the exact directory
and run (using the Hugging Face CLI installed by this uv project):

```bash
uv run --project tools/export_ner hf upload DataZooDE/anofox-ner-models \
  "$HOME/.cache/anofox-ner-models" . --repo-type model \
  --commit-message "Add converted anofox-tabular NER models"
```

Record the returned repository commit as `hf_revision` in the local and committed
manifest after upload. Do not invent a destination revision before it exists.
