# NER backend baseline and gates

This benchmark preserves the historical OpenVINO baseline and compares ggml through
the same public SQL surface. It does not change the extension. Run models sequentially on an otherwise idle machine;
building, running PyTorch, or running other benchmarks concurrently distorts the timings.

## Run

From the repository root, with the verified format-2 model files already cached under
`~/.duckdb/extensions/anofox/ner/<model>/2/`:

```bash
GEN=ninja make release
DATAZOO_DISABLE_TELEMETRY=1 scripts/duckdb-dev.sh -c "LOAD anofox_tabular; SELECT * FROM anofox_ner_status()"
export ANOFOX_EXT_PATH="$PWD/build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension"
export UV_CACHE_DIR="$HOME/.cache/anofox-ner-bench/uv"
uv run --project bench/ner pytest bench/ner --basetemp="$HOME/.cache/anofox-ner-bench/pytest"
uv run --project bench/ner bench/ner/run.py --model bert-multi --backend-label ggml \
  --out candidate_ggml_bert-multi.json
```

Repeat for `distilbert-en` and `distilbert-multi`. `--quick` selects 20 sentences per
dataset/language, 20 latency samples, and 100 PII rows. Quick and full results cannot be
compared by the gates. Dependencies are locked in this directory's independent uv project.
The runner writes the same version-1 JSON schema on Linux, macOS arm64 and Windows
x64 (MSVC). Missing RSS measurements, inventory tools or non-system dependencies
abort the run rather than publishing zero or an incomplete footprint.

First provision the verified format-2 payload through the extension using
`anofox_ner_model_base_url` (a local `file://` mirror is supported). The cache is
`~/.duckdb/extensions/anofox/ner/<model>/2/`, containing `model.q8_0.safetensors`,
`vocab.txt` and `config.json`. Then use `--backend-label ggml` and a separate output
such as `results/candidate_ggml_bert-multi.json`. The benchmark still disables model
downloads; `ANOFOX_TEST_NER_MODEL_BASE_URL` optionally sets the SQL base URL without
changing that policy. Never overwrite the committed OpenVINO baselines.

All corpora, temporary downloads, raw predictions, worker JSONs and logs live under
`~/.cache/anofox-ner-bench/`. No corpus or raw prediction file is committed. A run prints
its cache directory. Each worker writes its own log there; an error aborts the run instead
of publishing a partial baseline. Telemetry and automatic model download are disabled.
Missing models must be provisioned before running; the runner never deletes the model cache.

### Windows and macOS

Use a native Python installation matching the extension architecture and DuckDB version
(the locked project uses DuckDB 2.0.1). Install `uv`, build the extension, and provision
the format-2 model cache first. The filename is `anofox_tabular.duckdb_extension` on
every OS. If a multi-configuration MSVC build puts it under `Release`, adjust
`ANOFOX_EXT_PATH` accordingly. Keep dependency DLLs next to the extension or on `PATH`.

Windows x64, from the repository root in an **x64 Native Tools Command Prompt for VS**
(`cmd.exe`; `dumpbin` must be on `PATH`):

```bat
set "ANOFOX_EXT_PATH=%CD%\build\release\extension\anofox_tabular\anofox_tabular.duckdb_extension"
set "UV_CACHE_DIR=%USERPROFILE%\.cache\anofox-ner-bench\uv"
uv run --project bench/ner pytest bench/ner/test_platform.py
uv run --project bench/ner bench/ner/run.py --model bert-multi --backend-label ggml --out build/ner-bench/windows-bert-multi.json
```

macOS arm64, from the repository root with Xcode Command Line Tools (`otool`) installed:

```bash
export ANOFOX_EXT_PATH="$PWD/build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension"
export UV_CACHE_DIR="$HOME/.cache/anofox-ner-bench/uv"
uv run --project bench/ner pytest bench/ner/test_platform.py
uv run --project bench/ner bench/ner/run.py --model bert-multi --backend-label ggml --out build/ner-bench/macos-bert-multi.json
```

Append `--quick` for a smoke run; omit it when comparing with the committed full Linux
baseline and fp32 reference. For Windows, gate the full result with the following command
(on macOS, substitute `macos-bert-multi.json` for `windows-bert-multi.json`):

```text
uv run --project bench/ner bench/ner/gates.py --baseline bench/ner/results/baseline_openvino_bert-multi.json --reference bench/ner/results/reference_fp32_bert-multi.json --candidate build/ner-bench/windows-bert-multi.json --platform-mode cross
```

As with Linux candidates, a new prediction hash needs hash-bound fp32 agreement evidence
before the full gate can pass; see **Produce original fp32 references** below. Use a copy
of the reference and `reference_fp32.py --reuse` when adding evidence for a new candidate.
The platform run itself never edits committed baselines or references. Repeat with the
other model names and their matching baseline/reference files.

## Corpus and SQL contract

* [WikiANN](https://huggingface.co/datasets/unimelb-nlp/wikiann): first 500 test sentences,
  in stored parquet row order, for ar, de, en, es, fr, it, lv, nl, pt, zh; English only for
  `distilbert-en`.
* [CoNLL-2003 parquet mirror](https://huggingface.co/datasets/tomaarsen/conll2003): the
  **entire** English test split for `distilbert-en`, in addition to WikiANN English.
  The original `eriktks/conll2003` repository requires a dataset script, so this mirror
  avoids executing remote Python. `corpus.py` pins both repository revisions. Every
  result records source URLs, parquet SHA-256 checksums, and sentence counts.

Text is tokens joined with single spaces. Gold BIO spans use half-open Unicode character
offsets over precisely that reconstructed text. An orphan `I-X` begins a new entity.
PER → NAME, ORG → ORGANIZATION, LOC → LOCATION, MISC → MISC; DATE and other unsupported
types are treated as O, matching `IsReportedNEREntityType`. WikiANN has no MISC labels;
MISC predictions there still count as false positives. CoNLL MISC is scored normally.
Overall scores pool both English corpora for `distilbert-en`; per-dataset scores are also
provided. Models evaluated on different corpora must not be compared to one another.

Inference uses `SELECT pii_detect(text)` with
`anofox_pii_enabled_types='NAME,ORGANIZATION,LOCATION,MISC'`. This is the documented public
surface with type, start/end and confidence. Its UTF-8 byte offsets are validated and
converted to character offsets before comparison. The default `anofox_pii_min_confidence`
is retained (0.5); the extension also has an intrinsic 0.7 NER floor. Word widening,
overlap resolution, short-code filtering, and the 0.5 NAME dictionary fallback when NER
finds no person are intentionally retained: this measures user-visible SQL behavior.
No pattern types participate in corpus scoring. `anofox_ner_required=true` plus an
explicit `LOADED` status check prevents silently benchmarking an unavailable model.

## Measurements and JSON schema (version 1)

All scores are fractions in [0,1], timings use seconds or explicit `_ms`, and sizes use
bytes. MB in reports means 1,000,000 bytes.

| Field | Meaning |
| --- | --- |
| `accuracy.overall`, `per_language`, `per_type`, `per_dataset` | Entity micro precision, recall and F1: exact start, end **and type**. Counts are included; empty denominators yield zero. |
| `overlap_f1` in each score | Secondary same-type, nonempty span intersection score, using maximum one-to-one bipartite matching so an entity cannot earn multiple true positives. |
| `performance.one/all.texts_per_second` | One warm, fully materialized SQL pass over the corpus; includes SQL execution and Python fetch, excludes table creation, scoring and serialization. DuckDB threads are 1 / all CPU-affinity-available logical cores. |
| `performance.one/all.p50_ms`, `p95_ms` | Nearest-rank warm single-text SQL latency on 200 evenly spaced corpus sentences, separate fresh worker per thread configuration. Individual timings are retained. |
| `cold.seconds` | Fresh-process connection setup, extension LOAD, configuration and first `pii_detect` inference. Python imports and process launch are excluded. This is process-cold, **not** a flushed OS page-cache measurement. |
| `pii.seconds` | Warm `pii_scan_table('pii_workload', 'email,note')` on a committed, seeded 10,000-row table of unique emails and multilingual notes combining people, companies and cities. Table creation is excluded. The default PII types are enabled; all rows must be scanned. |
| `resources.peak_rss_bytes` | Maximum process high-water RSS across six fresh workers (cold, throughput × 2, latency × 2, PII). Each worker measures itself: `getrusage(RUSAGE_SELF).ru_maxrss` × 1024 on Linux, unchanged bytes on macOS, and Windows `PeakWorkingSetSize` in bytes through psutil's `peak_wset`. Worker-specific peaks are retained. Includes Python, DuckDB, corpus, model, and result materialization. |
| `resources.download_bytes` | Required initial model payload: exact cached sizes of `model_quantized.onnx` + `tokenizer.json` for OpenVINO, or `model.q8_0.safetensors` + `vocab.txt` + `config.json` for ggml. No redownload or HEAD estimate. `downloaded_this_run_bytes` is zero. Excludes HTTP overhead, corpora and PyTorch reference weights. |
| `resources.disk_bytes` | Sum of regular files in the model directory (logical lengths, not allocated filesystem blocks). File hashes/sizes are retained. |
| `resources.runtime_bytes` | Extension binary plus recursively resolved non-system libraries (`ldd` on Linux, `otool -L` / `-l` on macOS, `dumpbin /DEPENDENTS` on Windows), including dynamically loaded OpenVINO/TBB plugins discovered after inference. Canonical paths are deduplicated and checksummed. |
| `raw_predictions.sha256` | SHA-256 of deterministic gzip JSONL: sentence id, corpus, language, text, gold, predictions with unrounded confidence. Raw files stay in the run cache. Both thread modes must produce the same reference hash. |
| `machine` | CPU, available/logical/physical cores, RAM, OS, Python/DuckDB/extension versions, checkout git SHA, `src` tree SHA, harness file hashes, relevant runtime environment. System load averages are recorded alongside each measurement (`os.getloadavg` on Unix, psutil's emulation on Windows, which reports zero during its first five seconds). |
| `protocol` | Comparable corpus checksum, sample sizes, seed, cache/confidence settings and offset convention. Gates reject mismatched protocols. |

Single-text latency disables the NER cache (`anofox_ner_cache_size=0`). Cold load,
throughput and the PII workload retain the default 10,000-entry cache, which lets
recognizers share one inference and lets repeated values reuse results. Each throughput
worker starts with only the warmup sentence cached and makes one corpus pass; it does
not prefill the corpus cache. The PII workload contains repeated notes but unique emails,
so its time includes both initial model calls and cached lookups. The uncached latency
gate separately measures inference cost, including repeated calls by the public recognizers.
Only DuckDB's thread setting changes; the historical OpenVINO runs kept its default scheduling.
The original ggml baseline used a physical-core thread count and serialized executor calls.
The pooled runtime honors DuckDB's thread setting, capped at physical cores; `threads=1`
uses one native execution thread.
Table detection and the PII scan path batch uncached windows into `[B,T]`, with
`B <= 32`, `T <= 256`, and at most 1024 token slots per call. Length buckets
(8, 16, 32, 64, 128, 256) limit padding; attention masks exclude right padding.
The bounded executor pool shares immutable weights and keeps one activation arena per
executor. Its per-executor window/token limits divide the total 32-window/1024-token
budget; a shared queue coalesces compatible partial batches from concurrent callers.
Per-thread scoped
results feed the unchanged PII recognizers even with a disabled or undersized
LRU. One-text queries keep the scalar inference path. Cancellation is checked
between native batches. `anofox_ner_status().max_batch_size` records the largest
successful native batch (windows, not input texts).

A small corpus may occupy one DuckDB row group and use fewer query workers than requested.
The all-thread number therefore does not imply linear parallel scaling.

On Linux the runtime size collector exempts only the loader and OS/compiler C/C++ runtime
(`libc`, `libm`, `libpthread`, `libdl`, `librt`, `libgcc_s`, `libstdc++`, `libresolv`,
`libutil`). Other dependencies count even under `/usr/lib`. Statically linked inference libraries
are already counted in the extension. Python and the DuckDB host binary are excluded.
macOS exempts `/usr/lib` and `/System/Library` (including dyld shared-cache images),
and resolves `@rpath`, `@loader_path` and `@executable_path`; Homebrew libraries count.
Windows exempts API-set DLLs, the MSVC/UCRT compiler runtime, and DLLs resolved under
the Windows `System32`, `SysWOW64` or `WinSxS` directories. Other DLLs count, including
delay-load dependencies. Runtime-loaded inference plugins come from process memory
maps on Linux/Windows and dyld's image list on macOS.

These are single-run baseline observations, not statistical confidence bounds. The speed
gates have no noise allowance by design; rerun on matched idle hardware before drawing
conclusions from a small regression. Accuracy is relative to each selected corpus, not
a general estimate of real-world PII detection quality.

## Thread-scaling regression and diagnostics

The separate scaling gate uses a deterministic table of **2,000 unique texts** and a
disabled NER result cache. It tests both a plain scan and a partitioned scan with
the same 32 disjoint `UNION ALL` branches in both thread modes. Each row is inferred
exactly once. The partitioned mode sets `preserve_insertion_order=false` in both
thread modes: otherwise the result collector can serialize UNION branches even
when different workers visit them. Profiled partitioned runs fail if no caller
overlap is observed with multiple threads. Independent branches matter: an ordinary 2k-row scan fits one DuckDB
vector and cannot establish worker scaling. The plain-scan gate also requires
improvement when DuckDB gives NER a single vector, preventing an improvement limited
to the deliberately partitioned query from hiding unchanged ordinary throughput.
The workload mixes short and longer texts to exercise length buckets and partial
batches. It is not the accuracy corpus and its rates must not be compared directly
with the historical `candidate_ggml_*.json` rates.

Run on an idle Linux host with at least eight affinity-available physical cores,
after building and provisioning the verified format-2 models as above:

```bash
ANOFOX_TEST_NER_MODEL_BASE_URL=file:///home/jr/.cache/anofox-ner-models/ \
ANOFOX_TEST_NER_SCALING=1 uv run --project bench/ner pytest \
  bench/ner/test_thread_scaling.py -m ner_scaling -v
```

The test is parametrized over both layouts and all three models. Without explicit opt-in, the
extension, cached assets, or sufficient Linux cores it skips. Once prerequisites
are present, load/inference errors fail. Each configuration runs in a fresh process
three times, with alternating order and an untimed 256-text warmup. The median
all-thread rate must be **at least 1.5 times** the single-thread rate; entity identity
hashes must match across all samples. Model load, table creation and warmup are
excluded; inference and result materialization are timed. Summaries, individual
samples and logs stay under `~/.cache/anofox-ner-bench/scaling/` (override with
`ANOFOX_NER_SCALING_RESULTS`). Results record the input, extension, source and harness
hashes, CPU affinity, physical cores, host load, process CPU time, system CPU time
and peak RSS (including the concurrent partitioned workload).
No model or corpus download is performed by this gate.

To diagnose the same workload, run the companion collector separately:

```bash
uv run --project bench/ner bench/ner/thread_scaling.py --model distilbert-en \
  --profile --repeats 1 --out /tmp/ner-scaling-profile
uv run --project bench/ner bench/ner/thread_scaling.py --model distilbert-en \
  --profile --layout plain --repeats 1 --out /tmp/ner-scaling-plain
```

`ANOFOX_NER_PROFILE=1` enables internal stderr JSON records, without input text, from
tokenization and native execution. The collector enables it only for `--profile`
workers and excludes warmup records. It reports batch/shape histograms, token-slot
utilization, executor threads, queued execution overlap, tokenization time, executor
service time and queue wait. It records the native budget, observed active native
threads and each executor's batch limit. It also enables the adapter's existing phase timers
(`ANOFOX_GGML_PROFILE=1`) and records compile counts to distinguish graph compilation
from native compute. Queue wait runs from submission of the first job in a combined
batch until an executor takes it; it includes the bounded partial-batch dwell.
Service time includes input binding, compilation on cache misses, graph execution
and output validation. With multiple executors, service intervals overlap; summed
service or queue wait must not be interpreted as a wall-clock breakdown. Trace I/O
can perturb scheduling; throughput gates always disable profiling. Stage 1's saved
traces instead used an outer mutex to measure the old serialized executor's wait.
For a shorter diagnostic under heavy host contention, add `--rows 256`. The result
records that size; it is not comparable to a 2,000-row run. The pytest gate always
uses 2,000 rows and three repetitions, regardless of CLI diagnostic options.

The pinned adapter already owns one persistent threadpool per executor, pauses it
between calls, and caps its configured threads at 256. It does not create/destroy a
pool per batch unless its diagnostic `ANOFOX_GGML_NO_POOL` override is set. The
collector clears adapter profiling/no-pool overrides for reproducibility.

The accompanying native coalescing regression is hidden from normal Catch2 runs.
In a fresh process with the default `bert-multi` model already cached, eight callers
start together and each repeatedly supplies four single-window texts with the
result cache disabled. It requires at least one successful native batch larger
than four windows (and no batch above 32), proving that batches can fill across
callers. It checks every caller receives nonempty results, without a timing
assertion. It uses the existing `max_batch_size` status counter and performs no
model downloads:

```bash
DATAZOO_DISABLE_TELEMETRY=1 \
  build/release/test/unittest --keep-home '[ner-scaling]'
```

Stage 1 records both regressions red. The thread-budget regression additionally
requires `SET threads=1` to use one native thread, and exercises changes to and from
larger budgets. `[ner-shape-cache]` verifies distinct inputs bind correctly to one
compiled graph. Run these with `ANOFOX_TEST_NER_MODEL_DIR` pointing at the local
three-model mirror:

```bash
ANOFOX_TEST_NER_MODEL_DIR=/home/jr/.cache/anofox-ner-models \
  build/release/test/unittest --keep-home '[ner-budget],[ner-shape-cache]'
```

The executor pool shares prepared weights and bounds the sum of active native
threads by DuckDB `threads` and physical cores. Each executor owns an activation
arena; the combined padded token budget remains 1024. Large batches split across
executors, and partial batches can combine across callers. Data inputs bind at
runtime; only shapes determine graph reuse.

Because honoring `threads=1` changes its native budget, Stage 2 also requires a
matched **default/all-thread before/after comparison**, separate from the >=1.5x
scaling ratio. Preserve the baseline extension before rebuilding, then run:

```bash
uv run --project bench/ner bench/ner/interleaved.py --model distilbert-en \
  --baseline /path/to/baseline/anofox_tabular.duckdb_extension \
  --candidate build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension \
  --out /tmp/ner-ab-distilbert-en
```

Repeat for all three models. This uses the existing full benchmark corpus and
result-cache setting, fresh processes, and at least three repeats in alternating
AB/BA/AB order. It records binary hashes and rejects a binary changed during the
run. The candidate median must be >= the baseline median. Accuracy and fp32
fidelity remain separate unchanged gates; Stage 2's RSS limit is OpenVINO x1.10.
Stored historical throughput alone does not establish a performance improvement
on the shared host.

## Gates

### Portable CI correctness

`ci_correctness.py` runs on Linux, macOS ARM64 and Windows for both DuckDB lines.
It uses the same pinned corpora, public SQL loader, byte-to-character offset conversion
and exact entity scoring as `run.py`, with one DuckDB thread and the default 10,000-entry
NER cache. It requires `backend = 'ggml'`, `LOADED`, and a PERSON (`NAME`) detection
above confidence 0.5 before scoring. Provision models with the SQL tests first.

This is one accuracy pass per model, without latency, PII throughput, RSS or runtime
library collection. It uses the **full** committed reference corpus (500 sentences per
WikiANN language, plus the full CoNLL test split for distilbert-en). A smaller sample
cannot be compared to the full reference's aggregate F1. No PyTorch inference is
needed in CI; the original Linux fp32 reference JSONs are committed.

```bash
uv run --project bench/ner bench/ner/ci_correctness.py --model bert-multi --out build/ner-ci/bert-multi.json
uv run --project bench/ner bench/ner/gates.py \
  --baseline bench/ner/results/reference_fp32_bert-multi.json \
  --reference bench/ner/results/reference_fp32_bert-multi.json \
  --candidate build/ner-ci/bert-multi.json --platform-mode cross --correctness-only
```

The CI threshold is **overall exact F1 ≥ Linux fp32 F1 − 0.001** (0.1 percentage
point, an absolute tolerance), on every platform and line. The same fp32 file is
passed as baseline and reference. Gates reject mismatched model, schema, corpus hash,
quick/full selection, scoring types, confidence or offset convention. CI selects
the matching DuckDB Python package with `uv run --no-project --with duckdb==<version>`.

`--correctness-only` is an explicit cross-mode option. It does not claim performance,
RSS or hash-bound fidelity validation; SQL golden tests separately check model parity.
The full gates below remain unchanged and require the complete measurement protocol
and fp32 fidelity evidence. Uploaded CI JSON includes the corpus provenance, scores,
OS, DuckDB version and model status.

### Full backend comparison

Correctness is measured against the original fp32 model as well as annotated gold.
The user accepted the current q8_0/q6_K distilbert-en model: OpenVINO int8's lucky
noise on a particular corpus is not the target. Overall exact F1 has a 0.1 pp
tolerance against the stronger of fp32 and OpenVINO; per-language tolerance stays
at 1 pp. A separate, zero-tolerance fidelity gate requires the candidate to agree
with the original model at least as well as OpenVINO does. See
[`results/distilbert-en-f1-analysis.md`](results/distilbert-en-f1-analysis.md).

```bash
uv run --project bench/ner bench/ner/gates.py \
  --baseline bench/ner/results/baseline_openvino_bert-multi.json --candidate candidate.json \
  --reference bench/ner/results/reference_fp32_bert-multi.json
# Other OS without its own OpenVINO baseline:
uv run --project bench/ner bench/ner/gates.py \
  --baseline bench/ner/results/baseline_openvino_bert-multi.json --candidate candidate.json \
  --reference bench/ner/results/reference_fp32_bert-multi.json \
  --platform-mode cross
```

| Gate | Same platform | Cross platform |
| --- | --- | --- |
| Exact overall F1 | ≥ max(fp32, baseline) − 0.001 (0.1 pp) | Same |
| Exact F1 per language | ≥ max(fp32, baseline) for that language − 0.01 (1 pp) | Not gated |
| Fidelity: entity micro F1 against fp32 predictions | ≥ baseline's agreement with fp32, no tolerance | Same |
| Throughput, 1/all threads | ≥ baseline for each | Reported only |
| p50 latency, 1/all threads | ≤ baseline for each | Not gated |
| PII scan time, cold load | ≤ baseline each | Not gated |
| Peak RSS | ≤ baseline | ≤ baseline × 1.10 |
| Model download / disk bytes | ≤ baseline × 1.05 each | Not gated |
| Binary + non-system libraries | ≤ baseline | Not gated |

Exit 0 means every gate passed, 1 means a regression, 2 means invalid/incomparable data.
`--reference` is required in both modes; a missing reference exits 2 with a clear
error. Fidelity compares exact span **and type** sets per sentence, pools entity
counts over the corpus, and computes `2 × shared / (candidate + fp32)`; it is not
token accuracy or a fraction of identical sentences. Confidence is ignored when
matching entities, but influences the public spans before scoring. Duplicate
entities are deduplicated and an empty total denominator scores zero, as for the
other micro scores.

Missing, negative and nonfinite gated metrics fail validation. Same-platform runs require
matching thread counts and language sets. Neither backend labels nor model asset hashes
must match: replacement backends should have a different implementation and artifacts.
All three inputs must match model, schema and protocol. The reference JSON stores
`agreements[<raw prediction SHA-256>]`, each bound to its own fp32 prediction hash;
missing or stale fidelity evidence is an invalid comparison. Baseline/candidate
JSONs remain unchanged. The gate reader needs only these committed summaries;
computing new agreements requires the hashed raw predictions in the cache.
Synthetic tests cover every gate, boundary values, cross mode, invalid evidence,
and CLI exit codes. Stage C0 tests were red before implementation.

### Produce original fp32 references

The standalone helper links the production tokenizer, BIO post-processing, window
combiner and `PIIEngine::Detect`. Python supplies original-model logits; the helper
injects their NER spans into the ordinary cache before calling the public PII path.
This retains word widening, confidence filtering, overlap selection and NAME
dictionary fallback. It does not duplicate that span logic in Python or add a SQL
inference hook. The helper is an explicit build target, excluded from normal builds.

```bash
GEN=ninja make release
cmake --build build/release --target anofox_ner_reference -j 4
uv run --project tools/export_ner bench/ner/reference_fp32.py \
  --baseline bench/ner/results/baseline_openvino_bert-multi.json \
  --candidate bench/ner/results/candidate_ggml_bert-multi.json \
  --out bench/ner/results/reference_fp32_bert-multi.json
```

Repeat for `distilbert-en` and `distilbert-multi`. This uses the exporter's locked
CPU PyTorch environment and `common.load_source` with the same pinned HF revisions,
float32, eager attention, one thread and deterministic inference. Model loading is
offline; provision the original source snapshots through `tools/export_ner` first.
The corpus is recovered from the baseline's checksum-verified raw predictions;
the runner does not download corpora or quantized models. `--cache-dir` relocates
the run cache, `--helper` selects another compiled replay executable, and
`--weights` selects the local ggml safetensors used for the replay control.

When a ggml candidate is supplied, every sentence is additionally run through the
native ggml helper and must reproduce the saved candidate's public entity set;
the weights must match the candidate's recorded asset hash. Reference publication
fails on a control mismatch. This is a correctness control, not a timed benchmark.
Source vocabulary/configuration come from the original pinned snapshot; full
window planning comes from the extension. Source/tokenizer and helper checks are
recorded alongside source file hashes and library versions. Differences between
the original HF tokenizer and the extension's existing splitting are recorded by
sentence id; fp32 deliberately receives the extension's token IDs, preserving the
public input contract instead of conflating tokenizer changes with model fidelity.

The output includes `accuracy.overall`, `per_language`, `per_type`, `per_dataset`,
counts, raw prediction checksum/cache path, and agreements for every supplied
baseline/candidate. Raw deterministic gzip JSONL stays in the cache. `--candidate`
can be repeated. To score a later candidate without repeating fp32 inference, use
the same command with `--reuse`; it verifies and reuses `--out` and its cached
predictions, then adds agreements keyed by the new prediction hashes. The ordinary
benchmark and gate runner do not require PyTorch.

## Results and goldens

The pooled-runtime Stage 2 report is
[`results/thread_scaling_stage2.json`](results/thread_scaling_stage2.json).
On the shared 16-core/32-thread Linux host, three alternating repeats per binary
gave the following median default-thread throughput. The separate 2k-text scaling
checks use three repetitions per thread setting with the cache disabled.

| Model | Before texts/s | After texts/s | Plain all/one | Partitioned all/one | Peak candidate RSS MiB |
|---|---:|---:|---:|---:|---:|
| distilbert-en | 82.26 | 111.56 | 4.57x | 6.97x | 449.73 |
| distilbert-multi | 13.19 | 124.61 | 4.91x | 7.18x | 579.00 |
| bert-multi | 14.32 | 88.22 | 6.65x | 7.56x | 659.73 |

All three full-corpus correctness/fidelity checks, OpenVINO x1.10 RSS limits,
default-thread A/B floors and six scaling gates passed. Peak RSS includes both
scan layouts and candidate A/B samples. Host contention varied greatly; these
are matched shared-host observations, not idle-host speedup claims. The report
retains every sample, binary hashes and load measurements. Prediction hashes
match the existing full-corpus ggml candidates; parity fixtures are unchanged.

Full OpenVINO results are committed as `results/baseline_openvino_<model>.json`.
The SHA in a result identifies the harness/source checkout used for that run; the later
commit containing the result necessarily has a different SHA.

The December 2026 measurements used a shared Ryzen 9 3950X host (16 physical / 32 logical
cores). The first English run had a 407.92 ms all-thread p50 while host load varied.
A complete repeat produced identical accuracy and raw predictions, with 45.28 ms p50;
the committed English result is that complete repeat, without mixing metrics between
runs. The earlier result remains in the local cache as
`initial_baseline_openvino_distilbert-en.json`. This variation is a reason to compare
future performance on controlled hardware; these files record observed measurements.
`distilbert-multi` logged the extension's existing dynamic-shape inference failure and
its fallback compilation at a fixed 256-token length. Its baseline includes that behavior;
no backend code or OpenVINO configuration was changed.

The independent uv project in [`tools/ner_goldens`](../../tools/ner_goldens) creates 30
short examples per model in [`test/data/ner_goldens`](../../test/data/ner_goldens):

```bash
uv run --project tools/ner_goldens --python 3.12 tools/ner_goldens/generate.py --model bert-multi
```

Repeat for the other two models. English uses 30 English examples; multilingual models
use three examples in each of the ten corpus languages. JSONL includes SQL entities with
character offsets and confidence rounded to three decimals, plus original-HF PyTorch
CPU fp32 argmax labels per tokenizer token (including special tokens), token IDs, token
strings, character offsets and a special-token mask. `reported_labels` additionally maps
DATE to O; `argmax_labels` remains the unmodified model prediction. The metadata sidecar
pins HF revisions, source checksums, library versions, output/extension/ONNX hashes.
The generator verifies fast-tokenizer IDs against the original slow WordPiece tokenizer
for every example. It explicitly disables Transformers 4.57.6's unrelated Mistral regex
rewrite, whose local-model detection can warn on these >100k-vocabulary BERT models.
The fp32 labels are an independent reference, not a claim that quantized OpenVINO and
original fp32 weights produce identical logits or spans. Reference downloads stay in
the benchmark cache and use the explicitly selected CPU PyTorch wheel index.
