# GLiNER2 local export and parity

Run from the repository root, with `uv` and Python 3.12. `uv.lock` pins the oracle
(GLiNER2 2.2.0), PyTorch CPU, Transformers and tokenizer. No upload step exists.
Use a staging directory with roughly 7 GB free for two reproducibility runs.

```sh
export GLINER_SOURCE="$HOME/.cache/anofox-gliner2-source"
export GLINER_STAGE="$HOME/.cache/anofox-gliner2-stage"
export TEXT_FIXTURES=/path/to/fixture-worktree/test/data/text
uv sync --project tools/export_text/gliner2 --locked
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/download.py "$GLINER_SOURCE"
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/export.py --source "$GLINER_SOURCE" --output "$GLINER_STAGE"
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/export.py --source "$GLINER_SOURCE" --output "$GLINER_STAGE-repeat"
cmp "$GLINER_STAGE/manifest.json" "$GLINER_STAGE-repeat/manifest.json"
uv run --project tools/export_text/gliner2 pytest tools/export_text/gliner2/tests
```

A verified copy of the spike's source snapshot can be passed as `--source`; all
source hashes are checked even when no download is needed. The default exporter
refuses topology changes. `--export-only` creates an unaccepted raw graph for
manual architecture auditing. It never updates the accepted topology fingerprint.
`full.onnx` is an intermediate audit artifact, excluded from the shipping manifest.

Generate validation first, freeze gates, and only then run held-out:

```sh
export GLINER_RESULTS="$HOME/.cache/anofox-gliner2-results"
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/reference.py --source "$GLINER_SOURCE" --notes "$TEXT_FIXTURES/order_notes.jsonl" --output "$GLINER_RESULTS/validation" --split validation
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/score.py --notes "$TEXT_FIXTURES/order_notes.jsonl" --predictions "$GLINER_RESULTS/validation/predictions.json" --output "$GLINER_RESULTS/validation-metrics.json" --freeze bench/text/gates.json
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/reference.py --source "$GLINER_SOURCE" --notes "$TEXT_FIXTURES/order_notes.jsonl" --output "$GLINER_RESULTS/heldout" --split heldout
```

`--small` selects the first eight short validation notes, preserving source order.
Their 395 KB raw oracle file is `test/data/text_extract/gliner2.json`. To reproduce
it, add `--small` to the validation command with a separate output directory.
Goldens also contain provenance hashes, all input tensors, schema layout, words,
byte offsets, raw logits/counts and decoded spans. Larger files stay in staging.
The generator compares against upstream's public extraction method and internal
unexported span/count heads on every window.
`dynamic_goldens.py --source "$GLINER_SOURCE" --output test/data/text_extract/dynamic.json`
generates the additional one-label, three-label and empty-input cases (run it
through the same `uv run --project tools/export_text/gliner2` environment).

Build and run C++:

```sh
GEN=ninja CMAKE_BUILD_PARALLEL_LEVEL=8 make release
export ANOFOX_TEXT_EXTRACT_FIXTURES="$GLINER_STAGE"
DATAZOO_DISABLE_TELEMETRY=1 build/release/test/unittest '[text-extract]'
export ANOFOX_TEXT_EXTRACT_GOLDENS="$GLINER_RESULTS/validation/goldens.json"
export ANOFOX_TEXT_EXTRACT_MODE=f32
export ANOFOX_TEXT_EXTRACT_OUTPUT="$GLINER_RESULTS/validation-f32.json"
DATAZOO_DISABLE_TELEMETRY=1 build/release/test/unittest '[text-extract-evaluate]'
```

Repeat the evaluation for both splits and modes `f32`/`q8`, changing GOLDENS,
MODE and OUTPUT. The harness asserts every integer input matches Python while
feeding tensors built by the C++ adapter to `GgmlExecutor`. fp32 additionally
requires identical spans and probability error ≤ 1e-4. q8 reports differences
without imposing fp32's numerical-error bound; release acceptance uses the
frozen absolute floors, maximum held-out F1 drop 0.01 per language, and at least
98% prediction agreement. Agreement is the minimum of precision and recall of
q8 span tuples against fp32 over the full held-out set; EN and DE agreement is
also reported separately.

For unit-period post-processing, set `ANOFOX_TEXT_EXTRACT_UNIT_PERIODS=1`.
Raw graph parity is still checked before the C++ `Postprocess` pass. The fp32
runner also writes `OUTPUT.oracle.json`: upstream raw oracle spans passed through
the same deterministic C++ rule, checked against ggml after final merging.
The observer amendment for the authorized heldout2 evaluation also writes
`OUTPUT.raw.json` from those same merged spans before the rule. Original and
instrumented runner hashes are recorded in `bench/text/rule2-run.json`.
The current rule2 attaches the period unconditionally for listed `unit` spans;
its validation-only freeze is `bench/text/rule2-protocol.md` and `.json`.
`rule2_gate.py` is the frozen generic gate runner.
It requires `--split`, `--notes`, `--assets`, `--goldens` and `--run-dir` and
rejects both legacy `heldout` and `validation`. The `reference.py` generator now
accepts an exact split name and stamps it into goldens; the future runner requires
matching split/source hashes, IDs and text. No fresh oracle has been generated
as part of rule2 preparation. The subsequently authorized heldout2 evaluation uses
`heldout2_once.py` to enforce the owner-pinned fixture hashes and observer amendment,
and `heldout2_report.py` to score paired rule-on/off outputs without inference.
Its exclusive ledger is `bench/text/rule2-heldout2-run.json`; do not rerun it.

After explicit authorization, the future runner checks the new frozen hashes and
claims `bench/text/rule2-<split>-run.json` exclusively. Changing output directories
cannot bypass its once-only ledger. Old `rule_gate.py` and `rule-protocol.*` remain
historical rule1 evidence. The raw before-rule reports remain in
`bench/text/before-rule/`; `gates.json` is unchanged. Current `score.py`/`report.py`
describe the original validation/heldout cohorts; do not rename a fresh split to
`heldout` to use them. The heldout2 reporter explicitly uses the actual split name
and cross-checks the fixture SQL scorer with a validation-only unseen lexicon.

Use `score.py` for each backend with both prediction files and `--sql` pointing to
`tools/text_fixtures/score_spans.sql` in the fixture worktree. It verifies its
held-out exact scores against that SQL and reports exact/relaxed F1 per language,
label and cohort. Relaxed means maximum one-to-one byte-IoU ≥ 0.5 matching.
`report.py` combines these results and reports q8 decisions and boundary coverage.

```sh
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/score.py --notes "$TEXT_FIXTURES/order_notes.jsonl" --predictions "$GLINER_RESULTS/validation/predictions.json" "$GLINER_RESULTS/heldout/predictions.json" --sql "$TEXT_FIXTURES/../../../tools/text_fixtures/score_spans.sql" --output "$GLINER_RESULTS/pytorch-metrics.json"
for mode in f32 q8; do
  uv run --project tools/export_text/gliner2 tools/export_text/gliner2/score.py --notes "$TEXT_FIXTURES/order_notes.jsonl" --predictions "$GLINER_RESULTS/validation-$mode.json" "$GLINER_RESULTS/heldout-$mode.json" --sql "$TEXT_FIXTURES/../../../tools/text_fixtures/score_spans.sql" --output "$GLINER_RESULTS/ggml-$mode-metrics.json"
done
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/report.py --root "$GLINER_RESULTS" --notes "$TEXT_FIXTURES/order_notes.jsonl" --gates bench/text/gates.json --output bench/text/verdict.json
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/render_report.py --root "$GLINER_RESULTS" --output bench/text
```

For warm CPU throughput, run sequentially on an otherwise idle host:

```sh
uv run --project tools/export_text/gliner2 tools/export_text/gliner2/benchmark.py --source "$GLINER_SOURCE" --goldens test/data/text_extract/gliner2.json --output "$GLINER_RESULTS/pytorch-benchmark.json"
ANOFOX_TEXT_EXTRACT_MODE=f32 uv run --project tools/export_text/gliner2 tools/export_text/gliner2/measure.py --output "$GLINER_RESULTS/f32-resources.json" build/release/test/unittest '[text-extract-benchmark]'
ANOFOX_TEXT_EXTRACT_MODE=q8 uv run --project tools/export_text/gliner2 tools/export_text/gliner2/measure.py --output "$GLINER_RESULTS/q8-resources.json" build/release/test/unittest '[text-extract-benchmark]'
```

Each uses four threads, batch one, the same eight validation notes, two warmup
calls then five timed calls **per note** (40 timed notes). Model loading and
warmup are excluded. Timing includes pre/post-processing; peak RSS includes
loading. C++ maps safetensors on Unix; the test-only Windows fallback reads the
file into memory. This test harness is not the shared production runtime.
