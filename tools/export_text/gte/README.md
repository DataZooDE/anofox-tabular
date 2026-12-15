# GTE export and validation

Historical export workflow: GTE was the 768-dimensional default and failed heldout3.
It is no longer registered; Granite replaces it. The commands below document the historical run. E5-small remains the 384-dimensional
small option. All inference is local; no public artifact mirror is configured.
Only fp32 is registered. Do not upload these artifacts without owner authorization.

Model and separately reviewed implementation revisions/hashes are in `source.json`.
The entire `configuration.py` and `modeling.py` were reviewed before import: tensor
operations, torch/transformers imports and optional xformers import; no network,
subprocess, dynamic evaluation or file-writing code. `gte_reference.load` verifies
every source hash and imports explicit classes from the local package. It never
follows `auto_map` or enables remote code. Loading uses padded eager fp32 attention.
The checkpoint's unused token-classification head is omitted from the encoder.

The export uses packed QKV, RoPE, GELU-gated feed-forward and existing adapter ops.
NTK initialization builds scaled tables for 8192 × 8 positions. Those frequencies
apply even to short inputs. The wrapper retains the first 512 entries and slices
them using the dynamic sequence dimension. It does not initialize frequencies
from the export example length. GTE pools CLS and applies host L2, with no prefixes.
The official tokenizer is unchanged; `kind` is validated but has no effect.

No adapter change was necessary, so no upstream adapter PR/diff is needed.

```sh
export GTE_STAGE="$HOME/.cache/anofox-text-embed/gte"
uv sync --frozen --project tools/export_text/gte
uv run --frozen --project tools/export_text/gte python tools/export_text/gte/download.py "$GTE_STAGE/source"
uv run --frozen --project tools/export_text/gte python tools/export_text/gte/export.py --source "$GTE_STAGE/source" --output "$GTE_STAGE/run1"
uv run --frozen --project tools/export_text/gte python tools/export_text/gte/export.py --source "$GTE_STAGE/source" --output "$GTE_STAGE/run2"
uv run --frozen --project tools/export_text/gte python tools/export_text/gte/gte_reference.py --source "$GTE_STAGE/source" --output "$GTE_STAGE/goldens.json"
uv run --frozen --project tools/export_text/gte pytest tools/export_text/gte/tests -q
uv run --frozen --project tools/export_text/gte python tools/export_text/e5/registry.py --small "$HOME/.cache/anofox-text-embed/run1" --gte "$GTE_STAGE/run1"
CMAKE_BUILD_PARALLEL_LEVEL=6 GEN=ninja make release
DATAZOO_DISABLE_TELEMETRY=1 ANOFOX_TEXT_EMBED_FIXTURES="$GTE_STAGE/run1" ANOFOX_TEXT_EMBED_GOLDENS="$GTE_STAGE/goldens.json" ANOFOX_TEXT_EMBED_MODEL=gte-multilingual-base ANOFOX_TEXT_EMBED_MODE=f32 ANOFOX_TEXT_EMBED_OUTPUT="$GTE_STAGE/goldens-f32.json" build/release/test/unittest '[embed-phase2-evaluate]'
DATAZOO_DISABLE_TELEMETRY=1 ANOFOX_TEXT_EMBED_FIXTURES="$GTE_STAGE/run1" ANOFOX_TEXT_EMBED_MODEL=gte-multilingual-base build/release/test/unittest test/cpp/text_embed_shared_pool_invariance
```

Repeat the golden runner with `ANOFOX_TEXT_EMBED_MODE=q8` and a separate output.
The shared runner historically asserts 0.995 for q8; the GTE report additionally
requires the stricter 0.999 criterion. All golden token IDs must match exactly.
Goldens cover EN, DE, umlauts/combining marks, empty/whitespace, every length bucket,
adjacent lengths and truncation at 512 tokens. Large artifacts remain in the cache.
The runtime tests cover exact row-order/thread-count equality and ≥0.99999 cosine
across compositions, chunk boundaries and singletons.

For validation, pass `--validation /path/to/validation-only-snapshot` to
`gte_reference.py`, writing `validation-hf.json`. Only the explicit validation
CSV files and shared catalogue are read; split labels and vendor truth coverage
are checked. Use that reference in the same runner, writing `validation-f32.json`
and `validation-q8.json`. Never run the old E5 mixed-split/export test suite here.
Never access heldout, heldout2 or heldout3 fixtures during this phase.

After vocabulary-only q8 passes parity and has no cohort recall@10 drop over 0.005,
`quantize_broad.py --assets "$GTE_STAGE/run1" --output "$GTE_STAGE/broad"`
packs every adapter-supported matrix. Run the same golden and validation harness
with that assets directory, q8 mode, and separate `*-q8_broad.json` outputs.
Both candidates remain unregistered regardless of validation results.

`validation_report.py --stage "$GTE_STAGE" --e5-reference <saved-validation-reference>
--e5-predictions <saved-validation-f32> --output bench/text/gte-validation-results.json`
checks baseline input identity, reuses E5's metric implementation and reports every
cohort. It proposes exact validation − 0.02 and lower two-sided 95% bounds (Wilson
recall; stratified percentile bootstrap AUC, 10,000 resamples, seed 20261212).
It never reads or writes `gates.json`. The owner chooses and freezes floors before
the single fresh-data gate run. No throughput measurements are part of this work.

Evidence: [reproducible artifacts](../../../bench/text/gte-export-reproducibility.json),
[validation and floor proposals](../../../bench/text/gte-validation-results.md),
and [red/green checkpoints](../../../.codex-commits.md).

The owner-approved `text_embed_gte` floors were frozen in 939b564. The single
[heldout3 evaluation](../../../bench/text/gte-heldout3.md) is complete: fp32 and
vocabulary-only q8 fail EN→DE recall@1. No gate rerun or floor adjustment is allowed.
Q8 remains unregistered.

`heldout3.py` first tests synthetic decisions and reproduces all saved validation
metrics exactly, then records input/model/tool hashes and an exclusive start marker.
Its inference-only C++ shard runner writes raw vectors; immutable, checksummed
completed shards support interruption recovery. All backends finish before scoring.
The completed result and raw shards remain in
`~/.cache/anofox-text-embed/gte/heldout3/`; its `render` action only renders the saved
result and never invokes inference or recomputes scores.
