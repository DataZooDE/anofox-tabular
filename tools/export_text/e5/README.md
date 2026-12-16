# E5 export and evaluation

**Current work: [phase 2, validation only](PHASE2.md).** The commands below document
the completed phase-one protocol. Do not rerun its held-out or split-test commands
during phase two. Bucketed shared-pool execution supersedes the phase-one singleton
policy described below.

Uses pinned `intfloat/multilingual-e5-small` revision
`614241f622f53c4eeff9890bdc4f31cfecc418b3`. All downloads are checked against
[source.json](source.json). The HF eager fp32 model is the oracle; its pinned
mean-pooling configuration matches the model-card recipe. Python dependencies
are locked with uv. No upload or SQL/model-registry integration is included.

```sh
export E5_STAGE="$HOME/.cache/anofox-text-embed"
uv sync --frozen --project tools/export_text/e5
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/download.py "$E5_STAGE/source"
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/export.py --source "$E5_STAGE/source" --output "$E5_STAGE/run1"
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/export.py --source "$E5_STAGE/source" --output "$E5_STAGE/run2"
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/reference.py --source "$E5_STAGE/source" --output "$E5_STAGE/e5.json"
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/audit.py "$E5_STAGE/run1" --output "$E5_STAGE/artifact-audit.json"
uv run --frozen --project tools/export_text/e5 pytest tools/export_text/e5/tests -q
CMAKE_BUILD_PARALLEL_LEVEL=8 GEN=ninja make release
DATAZOO_DISABLE_TELEMETRY=1 ANOFOX_TEXT_EMBED_FIXTURES="$E5_STAGE/run1" build/release/test/unittest '[text-embed]'
```

Compare both manifests and independently hash every artifact. The recorded
[reproducibility report](../../../bench/text/embed-export-reproducibility.json)
covers the graph, two weight files/maps, tokenizer, config, model cards,
license, notice and manifest. `full.onnx` is an intermediate conventional ONNX
file, not a shipping artifact. `graph.onnx` is the adapter's weight-free graph:
its external tensors are supplied by the mapped safetensors provider, rather
than an ordinary ONNX external-data reader.

The committed goldens include query/passage variants for business names,
material descriptions, notes, empty/whitespace input, NFC/NFD, ß, Turkish I,
CJK, emoji, NBSP, compatibility characters, NUL, special tokens, and text past
512 tokens. Large weights and the 17 MB tokenizer stay in local staging.
With no fixture environment variable the model tests emit an explicit WARN;
contract, layout, pooling, normalization and synthetic tokenizer tests still run.

## Vocabulary quantization

The shared `tools/export_ner/q6_k.py` and adapter `QuantizeQ6_K` both reject
384-column rows: q6_K requires rows divisible by 256. GetRows supports q6_K
for compatible widths, but not a partial final block. Flattening across rows
would violate the per-row format and produce incorrect indexing. Both
rejections are tested. **q6_K is unavailable, not a quality failure.**

The authorized fallback is q8_0 for the word table only, using the existing
shared packer and layout checker. Every other tensor stays fp32; no automatic
runtime quantization is enabled. Its artifact is a candidate until quality
checks pass. Supporting q6_K would require either row padding to 512 plus
Gather-output slicing and logical/physical shape metadata, or new tail-block
support in ggml and the adapter. Estimated implementation/validation effort:
2–4 engineering days for export-only padding/slicing, 5–10 for a new native
layout including platform coverage. These are estimates, not measured work.
At 512-wide padded rows q6_K uses 420 bytes/row versus q8_0's 408, so that
approach would be slightly larger than q8 for this particular model.

## Frozen quality protocol

`evaluate.py run --split validation` uses only validation queries/pairs and
the intentionally shared catalogue. Input columns are explicit: canonical
EN/DE text joined with ` | ` for each catalogue key; description for queries;
name/street/house number/postcode/city for vendors, blocked by country; legal
and variant names for GLEIF. IDs and labels are never embedded. Vendor recall
is any other same-entity record among top-k, excluding self and singleton
queries. Material no-match rows are excluded from retrieval denominators;
phase 1 does not claim an acceptance/abstention threshold. GLEIF is `und`, not
assumed German; rename and other-alias AUC share the full negative pool.

The protocol declared before validation is: for each nonempty cohort and
metric, absolute floor = max(0, floor(100 × (HF validation score − 0.02))/100).
This permits two percentage points plus rounding, and exposes weak cohorts
instead of silently substituting aspirational defaults. fp32 additionally
requires cosine ≥0.999 per vector, q8 ≥0.995; q8 recall@10 may fall at most
0.005 below same-split HF in **every** measured cohort.

```sh
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/evaluate.py run \
  --split validation --source "$E5_STAGE/source" --assets "$E5_STAGE/run1" \
  --runner "$PWD/build/release/test/unittest" --stage "$E5_STAGE/evaluation" \
  --output bench/text/embed-validation.json --gates bench/text/gates.json
# Only in a new experiment with no text_embed key already frozen:
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/evaluate.py freeze --gates bench/text/gates.json
# ONE held-out run after freezing; the exclusive marker prevents accidental replay:
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/evaluate.py run \
  --split heldout --source "$E5_STAGE/source" --assets "$E5_STAGE/run1" \
  --runner "$PWD/build/release/test/unittest" --stage "$E5_STAGE/evaluation" \
  --output bench/text/embed-heldout.json --gates bench/text/gates.json
```

Do not remove the marker to retune and re-run held-out. Predictions stay in
staging; only aggregate metrics, immutable gate hashes and reports are tracked.
`text_embed` is the only owned top-level gates key, so Lane C's `text_extract`
key can be merged alongside it.

## Determinism and limitations

`src/anofox_text_embed.cpp` provides task helpers without a runtime registry.
NULL rows are omitted and restored, empty strings are encoded, prefixes are
literal, token types zero, padding is ID 1, and truncation includes specials.
Pooling averages all mask-one tokens (including prefix/special tokens) using
double accumulation and then stores fp32; L2 normalization is on the host.
Nonfinite or zero-norm outputs fail instead of returning invalid embeddings.

The task execution policy extracts unpadded singleton rows before invoking
ggml. This ensures batch composition/order cannot alter reduction dimensions.
It sacrifices dynamic batching throughput. A separate native padded-batch test
checks numerical parity; it does not promise bitwise equality for arbitrary
native ggml batch layouts. Phase 2 must preserve the canonical-row policy or
prove an equally deterministic replacement. CPU 1/4-thread identity is tested;
other platforms still need their own matrix before shipping.


After the single held-out run and all correctness checks, record indicative
throughput/RSS and render the report without repeating inference on held-out:

```sh
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/benchmark.py \
  --source "$E5_STAGE/source" --assets "$E5_STAGE/run1" \
  --runner "$PWD/build/release/test/unittest" --stage "$E5_STAGE" \
  --output bench/text/embed-benchmark.json
uv run --frozen --project tools/export_text/e5 python tools/export_text/e5/report.py --stage "$E5_STAGE"
```

[Recorded results and release verdict](../../../bench/text/embed-results.md)
include both successful parity checks and failed quality gates.
