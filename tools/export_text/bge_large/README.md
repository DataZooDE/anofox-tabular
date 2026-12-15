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

## Frozen-gate heldout2 follow-up

Commit `195f67e` freezes the model floors. `assessment.py` verifies that the full
model gate object still matches that commit; only the status text may change.
`vocab_q8.py --assets STAGING` creates `q8_vocab.safetensors` and its map/manifest,
quantizing just the word-embedding Gather table. All Linear weights remain fp32.
The small parity set rejected this candidate; the interrupted full validation
run must not be restarted. The recorded validation-only decision in
`bench/text/vocab-q8-decision.json` precedes heldout2 access.

The owner has authorized one heldout2 evaluation after that decision. The workflow
uses `prepare_once.py` for explicitly named source files, `once_reference.py
candidates` for pinned E5-small HF fp32 top-50 retrieval, `once_reference.py hf`
for the BGE fp32 oracle, and `once_ggml.py` for the shipped precision. Exclusive first-start markers and process locks identify one evaluation.
Hash-pinned, atomically published batch files save raw scores/vectors incrementally.
On resume, completed batches are read without inference; changed plans are rejected.
Every attempt is logged, including resumption before any saved score. Complete
temporary batches are recovered; malformed partial checkpoints stop recovery. `heldout_report.py` evaluates
saved outputs, writes `bench/text/match-heldout2.json` and `bench/text/heldout2.md`,
and changes only the gates status. Re-rendering saved results is not new inference.
Only explicitly named heldout2 inputs and the shared unlabelled catalogue are authorized.
No tuning, original-heldout or heldout3 access is authorized.

The future default embedder is GTE-multilingual-base; this frozen evaluation still
uses E5-small. Candidate recall@50 is reported separately for every material cohort.
The pair construction, E5 input feed and GLEIF overlap definitions are checked
against the validation snapshot before heldout2 access.

For the final throughput request, `benchmark.py run --decision DECISION ...`
uses the owner's load policy: start only if load1 <4, otherwise record a skip.
There is no ambient two-core requirement or retry loop in this follow-up. It
benchmarks fp32 and PyTorch, adding vocabulary q8 only if accepted. Workloads
remain the two validation queries, never heldout2. `render_benchmark.py` reports
cost/RSS or an explicit skip for every thread-count/k combination.


Vocabulary-only q8_0 is rejected by the frozen parity gate: small-set score error
0.003142832546 exceeds the frozen 0.001 limit. Fp32 remains the only shipped
precision. The interrupted full q8 validation run will not be restarted. This
decision was recorded before heldout2 access. Throughput is deferred by owner
instruction while other builds run.

The heldout2 report includes sample counts and descriptive 95% Wilson intervals
for material proportions, and DeLong normal intervals for AUC. AUC intervals
assume independent pairs, are not adjusted for shared entities, and do not change
the frozen point-estimate pass/fail rules.

Throughput is deferred. Once separately authorized on a quiet host, the exact
command for the prepared validation workloads (fp32/HF, 4/16 threads, k=10/50) is:

```bash
uv run --offline --project tools/export_text/bge_large \
  tools/export_text/bge_large/benchmark.py run \
  --source "$HOME/.cache/anofox-text-bge-large/source" \
  --assets "$HOME/.cache/anofox-text-bge-large/stage-a" \
  --output "$HOME/.cache/anofox-text-bge-large/benchmark" \
  --decision bench/text/vocab-q8-decision.json
```

## Proposed v2 gate: closed until freeze and separate go

The product is an optional ~2.24 GB download for vendor/company names and
same-language comparisons. Catalogue mapping does not use it. The material
candidate workflow is a diagnostic evaluation only. Cross-language first-hit
accuracy was 52% / 55% on heldout2; its FAIL and original floors are immutable.

`once_v2.py` provides `prepare`, `candidates`, `hf`, `ggml`, and `report` stages.
Every stage requires `--freeze-commit COMMIT --authorize-once`; use that flag only
following the owner's separate go. The committed `text_match_v2` object must match
the worktree exactly before any evaluation input is opened. Do not invoke this
workflow while the reserved split is closed. Source files are explicitly named,
never discovered by glob. `prepare` requires `--catalogue`, `--materials`,
`--cases`, `--spec-truth`, `--vendors`, `--truth`, `--hard`, `--gleif`, and `--directory`.
Subsequent stages reuse that directory; `candidates` needs the E5 `--source`,
`hf` the BGE `--source`, and `ggml` the fp32 `--assets`. Results are written to
`report-v2.json` and `report-v2.md` in staging; no existing gate or historical report is overwritten.

`--cases` supplies label-only component tuples and has no `kind` column.
`--spec-truth` supplies the separate specification audit, keyed by `record_id`.
Requests present there are `messy_specification`; all other requests are `original`.
The audit kinds are `reformatted`, `equivalent`, `omitted`, and `extra_number`;
they never enter model text. Unknown or duplicate IDs fail closed. The frozen
gate's schema annotation remains untouched; the orchestrator authorized this
input-wiring correction after the first prepare attempt failed before inference. Same-language means `cross_language=false`; cross-language metrics
are reported for each group and direction, with no cross-language floor. The
candidate feed, E5 HF fp32 top-50 retrieval, pair encoding, maximum of both orders
for identity pairs, and GLEIF negative reuse remain unchanged. No-match material
queries remain excluded. E5/HF use four inference threads and ggml uses eight.
Completed batches resume without inference; final completed scoring cannot restart.

The native evaluator retains its historical strict ranking assertion and exit
code for audit. The v2 report separately checks score error ≤0.001, the same
first hit for every query, and every inverted candidate pair's HF gap ≤0.002.
This is not a transitive tie bucket. Even a near tie may not change the first hit.
`gate_v2.py` is pure and tested with synthetic fixtures. The saved-heldout2 replay
in `bench/text/match-v2-swap-rule-test.json` is **software-test evidence only**,
with zero inference; it is not a new heldout2 verdict.


The failed stage `exam-v2-3dc9a94` is retained. The next prepare must use a fresh
stage and requires a separate go after the owner commits the repair. Preparation
captures [the incident note](prepare-incident.md), the committed repair ID and its
diff into provenance; both final report formats include them. Uncommitted repair
files are rejected before exam input access. This repair does not rerun preparation
or change the frozen gate, candidates, model inputs, scoring, or near-tie rule.
