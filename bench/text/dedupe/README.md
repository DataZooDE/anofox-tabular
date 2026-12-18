# Dedupe reference metrics

Run the independent metric tests without installing a package:

```sh
uv run --no-project python -m unittest discover -s bench/text/dedupe -p 'test_*.py'
```

`reference.py` counts final component membership using contingency counts. It
keeps executions isolated, projects language slices from existing components,
and returns `None` for undefined precision or recall. The exhaustive test checks
all pairs of four-row partitions with up to three labels against direct pair
enumeration. The bridge test verifies filtering the population before clustering.

This directory does not select data, freeze a threshold, or inspect heldout9.

With pinned Granite files installed, run the fresh-process output check:

```bash
uv run --no-project python bench/text/dedupe/check_invariance.py
```

This disables downloads and compares complete pairs and clusters (including
field diagnostics) for 5,001 rows in blocks of 4,097, 452 and 452 rows. The
largest block crosses both the 1,024-query and 4,096-candidate tile boundaries,
with eight distinct fuzzy requests per row. Every field includes a unique row
identifier and a near-duplicate family; rows 0 and 4,096 use a separate valve
family to exercise the tail candidate tile. The gate requires at least 5,001
distinct raw-vector hashes. Executor counts 1/2/4/8 use disabled, evicting and
ample query caches plus reversed source order. The small-cache runs must record
at least 5,001 evictions, establishing at least that many cache misses.
Trace SHA-256 values compare length-framed raw FP32 field and retrieval vectors.
Each query owns a fresh cache. The explicit .6 threshold is provisional.

Long runs can resume completed configurations with `--checkpoint-dir /tmp/dedupe-invariance`.
Checkpoints include the runner/binary fingerprint and complete output/vector
payloads; a changed runner or binary is rejected. The final JSON report is written
only after all twelve configurations agree. Do not treat partial checkpoints as
a passed matrix.

Phase-synchronised cancellation uses a subprocess deadline and five samples per
phase (nearest-rank p99 is therefore the maximum):

```bash
uv run --no-project python bench/text/dedupe/check_cancellation.py --output bench/text/dedupe/review-cancellation.json
uv run --no-project python bench/text/dedupe/benchmark_scale.py --rows 10000 --output bench/text/dedupe/review-scale-10000.json
uv run --no-project python bench/text/dedupe/benchmark_scale.py --rows 100000 --timeout 10800 --output bench/text/dedupe/review-scale-100000.json
```

Scale fixtures repeat eight distinct fuzzy values in one block, isolating exact
retrieval and scoring costs from unique-text inference throughput. Reports state
that limitation, record machine/compiler/model/source/binary metadata, phase wall
time, total CPU, sampled RSS and temp-file peaks. The 100k subprocess has a
three-hour deadline; a timeout is a partial measurement, never a success claim.
The spill cancellation fixture creates real buffer-manager swap with a pressure
table before interrupting dedupe preparation; it does not identify a particular
OS write syscall. No threshold or resource acceptance budget is frozen here.

Additional resource profiles use the same binary and provisional threshold:

```bash
uv run --no-project python bench/text/dedupe/benchmark_scale.py --profile strict_hot_key --rows 100000 --timeout 600 --output bench/text/dedupe/review-hot-key-100000.json
uv run --no-project python bench/text/dedupe/benchmark_scale.py --profile wide --rows 1000 --timeout 600 --output bench/text/dedupe/review-wide-1000.json
```

The strict profile requires no model: all 100k memberships of the oversized key
must be skipped, with zero candidates. The wide profile has 32 fuzzy fields
(five text variants) and 32 per-row unique identifier fields: all 64 fields are
scored and strict conflicts veto its embedding candidates.

Recorded review measurements (2026-12-17, Ryzen 9 3950X, 32 logical CPUs,
Granite `a9cb5338491faf32b73dd17b714a31821c021bbf/granite-f32-v1`, eight
executors, 8 GB DuckDB memory limit):

| One-block rows | Wall seconds | Preparation | Exact retrieval | Scoring | Peak RSS bytes | Peak temp bytes |
|---|---:|---:|---:|---:|---:|---:|
| 10,000 | 206.664812 | 4.266988 | 85.683721 | 115.820929 | 1,119,744,000 | 0 |
| 100,000 | 7150.823531 | 30.576864 | 6351.175496 | 763.580723 | 5,146,517,504 | 0 |

Both completed successfully; strict enumeration took zero seconds because these
fixtures have no strict fields. The 100k run produced 999,945 accepted candidate
pairs. Other verification jobs overlapped these runs, so these are not isolated
throughput measurements. Full precision, input SQL, HEAD, working-source and
binary hashes are in [10k report](review-scale-10000.json) and
[100k report](review-scale-100000.json).

[Cancellation measurements](review-cancellation.json) give nearest-rank p99
latencies of 0.047114s for strict enumeration, 0.152067s for scoring, 2.093771s
for inference and 0.045304s under spill pressure (five samples per phase).
The historical two-pattern [invariance results](review-invariance.json) passed all 12 configurations;
each small-cache query evicted 1,330 entries. That fixture does not establish
the new unique-text gate.

Pre-freeze reduction decision: retain the production left-to-right double sum
for this round. The standalone `benchmark_dot.cpp` experiment compares it with
four fixed double lanes, reduced in lane order, compiled with
`c++ -O3 -std=c++17 -ffp-contract=off`. [Measurement](round2-dot.json) on
2,000,000 768-dimensional pairs took 1.142880267s serial versus 0.395567940s
with four lanes. On 1,024 varied-magnitude controls, 961 sums changed, with a
maximum absolute delta of 7.152557373046875e-06. These synthetic vectors are not
normalized model embeddings; this is a reduction microbenchmark, not a recall
measurement. Adopting four lanes requires a separate owner decision and new
threshold/invariance evaluation before freeze. No production reduction or
resource budget changed.

Second-round token/executor measurements are in
[round2-token-executors.json](round2-token-executors.json). Run the opt-in
production embedding benchmark with
`./build/release/test/unittest --keep-home 'dedupe token executor throughput measurement'`.
It checks exact 16/64/256 token lengths, runs 32 unique requests per executor
configuration, and requires exact vector equality across 1/2/4/8 executors.
This hidden test is not part of routine CI. Model load and pool construction are
outside the measured interval; the report records overlapping local work.

Additional profiles are recorded in [balanced](round2-balanced-1000.json),
[skewed pairs](round2-skewed-pairs-1000.json), and
[128 MB forced spill](round2-spill-10000.json) reports. These are measurements,
not frozen acceptance budgets.

Second-round parallel execution scale results are in
[10k](round2-scale-10000.json) and [100k](round2-scale-100000.json). The 100k
run completed in 2717.406849s with 6,000,324,608 bytes peak RSS, no spill and
531.72% CPU utilisation (100% is one logical core). Retrieval took 1826.104654s,
scoring 877.458900s, and preparation 9.855095s. The unique-text invariance job
ran concurrently; no isolated speedup or resource acceptance budget is claimed.
