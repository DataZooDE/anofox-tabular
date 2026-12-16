# Granite export and validation

IBM Granite Embedding 278M multilingual is the default 768-dimensional embedder.
E5-small remains the optional 384-dimensional model. GTE is no longer registered;
its export tools and heldout3 FAIL record remain historical evidence.
Only fp32 is registered. No public model mirror is configured.

The immutable checkpoint is `ibm-granite/granite-embedding-278m-multilingual`
at `a9cb5338491faf32b73dd17b714a31821c021bbf`. `source.json` pins every downloaded
file with SHA-256; initial pins were checked against HF Git blob / LFS hashes.
The model card declares Apache-2.0. There are no upstream custom Python modules
or auto_map. Loading is local-only, with `trust_remote_code=False`, using pinned
Transformers 4.57.6 stock XLMRobertaModel, eager fp32 attention and no pooler.
The card's plain Transformers recipe is CLS pooling followed by L2 normalization.
No prompts/prefixes are added; kind is validated but has no effect.

Learned position IDs start at 2, retain 1 for padding and reach 513 at 512 tokens.
The exported dynamic CumSum path preserves this at every length bucket. Existing
adapter ops implement the graph; no adapter patch or upstream PR is needed.
The unused pooler is absent from both exported graph and weight maps.

Run sequentially, with at most eight threads. Large outputs belong in the cache:

```sh
export GRANITE_STAGE="$HOME/.cache/anofox-text-embed/granite"
export OMP_NUM_THREADS=4 MKL_NUM_THREADS=4 OPENBLAS_NUM_THREADS=1
uv sync --frozen --project tools/export_text/granite
uv run --frozen --project tools/export_text/granite python tools/export_text/granite/download.py "$GRANITE_STAGE/source"
uv run --frozen --project tools/export_text/granite python tools/export_text/granite/export.py --source "$GRANITE_STAGE/source" --output "$GRANITE_STAGE/run1"
uv run --frozen --project tools/export_text/granite python tools/export_text/granite/export.py --source "$GRANITE_STAGE/source" --output "$GRANITE_STAGE/run2"
uv run --frozen --project tools/export_text/granite python tools/export_text/granite/audit.py "$GRANITE_STAGE/run1" "$GRANITE_STAGE/run2" --output bench/text/granite-export-reproducibility.json
uv run --frozen --project tools/export_text/granite python tools/export_text/granite/granite_reference.py --source "$GRANITE_STAGE/source" --output "$GRANITE_STAGE/goldens.json"
uv run --frozen --project tools/export_text/granite pytest tools/export_text/granite/tests -q
uv run --frozen --project tools/export_text/granite python tools/export_text/e5/registry.py --small "$HOME/.cache/anofox-text-embed/run1" --granite "$GRANITE_STAGE/run1"
```

The C++ `[embed-phase2-evaluate]` runner checks every official token ID and cosine
>=0.999 for fp32 and Granite vocabulary q8. Set ANOFOX_TEXT_EMBED_FIXTURES to run1,
ANOFOX_TEXT_EMBED_GOLDENS to goldens.json, ANOFOX_TEXT_EMBED_MODEL to
`granite-embedding-278m-multilingual`, ANOFOX_TEXT_EMBED_MODE to f32 or q8, and
ANOFOX_TEXT_EMBED_OUTPUT to a cache JSON path. The shared-pool invariance case checks
exact order/thread independence (1, 4, 8) and >=0.99999 across compositions.
E5-specific `[text-embed-parity]` tests require E5 assets instead.

For validation, pass `--validation` with an explicit validation-only CSV snapshot
to granite_reference.py. Use validation-hf.json as the C++ runner input, saving
validation-f32.json and, only after its golden parity passes, validation-q8.json.
`validation_report.py --stage "$GRANITE_STAGE" --spike /path/to/round4/results/granite/native/validation --output bench/text/granite-validation-results.json`
uses the existing dense cosine metrics, adds same-language material cohorts and
compares the spike's HF results. No numeric boost or reranker is used. Vocabulary
q8 qualifies only with cosine >=0.999 and no cohort recall@10 drop over 0.005;
it remains unregistered. No broader quantization is performed.

[Validation results](../../../bench/text/granite-validation-results.md) are not
release acceptance. No Granite floors are proposed here and gates.json is untouched.
No held-out fixture is authorized by this workflow. No throughput claims.

The owner-frozen single-use exam has a separate [runner and recovery protocol](EXAM.md).
Its development mode exercises v2-confirm materials and round-3 validation pairs.
The reserved split requires explicit `--split heldout4 --go`; writing or testing
this program does not authorize that invocation.

[Heldout5 preparation](HELDOUT5.md) uses Tversky and a visible-link alias gate,
with independent state and floor entries. The heldout4 program remains frozen.
