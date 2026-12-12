# BGE-large export and validation

Only `BAAI/bge-reranker-large@55611d7bca2a7133960a6d3b71e083071bbfc312` is
selected (MIT). `source.json` pins every upstream file by SHA-256. `download.py`
verifies existing files and uses the immutable revision URL for missing files.
No upload operation is provided. Python environments and dependencies use uv.

```bash
stage="$HOME/.cache/anofox-text-bge-large"
uv sync --project tools/export_text/bge_large --frozen
uv run --project tools/export_text/bge_large tools/export_text/bge_large/download.py "$stage/source"
uv run --project tools/export_text/bge_large tools/export_text/bge_large/export.py --source "$stage/source" --output "$stage/stage-a"
uv run --project tools/export_text/bge_large tools/export_text/bge_large/make_goldens.py --source "$stage/source" --output test/data/text_match/bge_large.json
uv run --project tools/export_text/bge_large python -m pytest tools/export_text/bge_large/tests -q
```

The export produces an ONNX graph with external fp32 safetensors, initializer
maps, tokenizer/config, source and artifact manifests, card, MIT license and
notice. It also produces a q8_0 candidate quantizing compatible Linear matrices and the word-embedding
Gather table. The candidate **failed parity and is not shipped**. The official
source card declares MIT but supplies no separate license file; NOTICE explains
our accompanying MIT text. The export validates ONNX Runtime logits; the C++ test
must separately lower and execute the graph through the ggml adapter. No adapter
operator patch was required for this XLM-R graph.

```bash
CMAKE_BUILD_PARALLEL_LEVEL=8 GEN=ninja make release
ANOFOX_TEXT_MATCH_FIXTURES="$stage/stage-a" \
ANOFOX_TEXT_MATCH_GOLDENS="$PWD/test/data/text_match/bge_large.json" \
ANOFOX_TEXT_MATCH_OUTPUT="$stage/parity.json" \
DATAZOO_DISABLE_TELEMETRY=1 build/release/test/unittest '[text-match-evaluate]'
```

The small goldens contain only validation fixtures and edge cases. They test HF
pair IDs/masks/zero segment IDs, score and raw-logit error ≤1e-3, and complete
material ranking identity. Normal `[text-match]` contract tests always run and
WARN-skip model parity if `ANOFOX_TEXT_MATCH_FIXTURES` is unset. `registry.py`
generates the sole match registry entry from the export manifest. The registry
has no published default mirror in this phase; stage the registered files locally
or use an explicit `file://` mirror.

`validation.py --spike ROUND3 --source SOURCE --output VALIDATION` reads only the
round-3 validation snapshot, saved E5-small exact cosine top-50 candidates and
HF logits. Run the same C++ evaluator against `VALIDATION/hf.json` with
`ANOFOX_TEXT_MATCH_BATCH=16`, writing `VALIDATION/ggml-f32.json`.
`report.py --validation VALIDATION --spike ROUND3 --output bench/text` computes
owner gates, country-derived language cohorts, diagnostics and HF agreement.
It never reads the mixed-split original fixture files. GLEIF positive aliases use
the same 88 negatives as the rename diagnostic, exactly as the spike harness.

`benchmark.py prepare` creates two validation workloads (first EN and DE query),
for k=10 and k=50, in batches of eight. `benchmark.py run` compares ggml fp32,
Linear-and-vocabulary q8 and PyTorch at 4/16 threads, with two warmups and five repeats.
It waits for 10 seconds with ambient CPU ≤2 busy cores and load1 ≤4, and rejects
runs whose mean background activity exceeds two cores. Results are indicative,
pretokenized reranking costs, excluding E5 retrieval, SQL and model loading.
Per-process Linux VmHWM records peak RSS. Output includes host load observations.

No heldout/heldout2 evaluation is authorized before the owner's freeze commit.
