# Exact catalogue scale measurements

Status: PASS

Development-only bilingual material catalogue and original/messy requests, varied by realistic length and surface finish. Mostly unique texts; no heldout data. Every run includes real Granite inference. Results must be bitwise identical across thread counts.

CPU: AMD Ryzen 9 3950X 16-Core Processor; configured worker limit: 8. Catalogue budget: 64MB; DuckDB memory_limit: 256MB.

Phase seconds are the union of measured intervals for each phase. Query embedding can overlap scoring, so phase times need not sum to wall time. Output measures mapper result materialization; CLI serialization is included in wall time. Model load includes weight preparation and executor construction. RSS includes the process, model and DuckDB buffers. Model allocations sit outside DuckDB memory_limit; its buffer pool is governed by memory_limit.

| Descriptions | Requests | Threads | Unique catalogue / requests | Load s | Embedding s | Scoring s | Output s | Wall s | Pairs/s (wall) | Pairs/s (scoring) | RSS MiB |
|---:|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 1000 | 10000 | 1 | 1000 / 10000 | 1.92 | 1623.33 | 1.44 | 0.43 | 1627.76 | 6143 | 6953467 | 822.4 |
| 1000 | 10000 | 4 | 1000 / 10000 | 15.56 | 447.12 | 0.61 | 0.43 | 464.06 | 21549 | 16311837 | 885.2 |
| 1000 | 10000 | 8 | 1000 / 10000 | 9.39 | 337.80 | 0.51 | 0.47 | 349.11 | 28645 | 19751877 | 881.1 |
| 10000 | 10000 | 1 | 10000 / 10000 | 53.71 | 3685.90 | 14.19 | 0.93 | 3756.51 | 26620 | 7046648 | 850.5 |
| 10000 | 10000 | 4 | 10000 / 10000 | 3.59 | 949.18 | 4.51 | 0.75 | 958.84 | 104292 | 22178866 | 914.8 |
| 10000 | 10000 | 8 | 10000 / 10000 | 1.82 | 529.30 | 2.17 | 0.64 | 534.48 | 187098 | 46172789 | 1060.9 |
| 100000 | 10000 | 8 | 100000 / 10000 | 1.51 | 2101.39 | 17.76 | 0.95 | 2123.33 | 470958 | 56321275 | 1243.6 |

The original forward repeatedly transposed immutable fp32 linear weights: CONT consumed 303.5 of 351.7 profiled milliseconds. Preparing those layouts once reduced CONT to 1.4 ms and total profiled compute to 50.5 ms. A separate 2M-pair/768-d single-core kernel probe improved from 1.256 s to 0.236 s with eight fixed partial sums. These probes are not end-to-end benchmark timings.

Measured speedups relative to one thread follow. Model loading is serial and sensitive to filesystem/cache state; small scoring/output intervals are noisy.

| Descriptions | Threads | Load speedup | Embedding speedup | Scoring speedup | Output speedup | Wall speedup |
|---:|---:|---:|---:|---:|---:|---:|
| 1000 | 1 | 1.00× | 1.00× | 1.00× | 1.00× | 1.00× |
| 1000 | 4 | 0.12× | 3.63× | 2.35× | 1.00× | 3.51× |
| 1000 | 8 | 0.20× | 4.81× | 2.84× | 0.92× | 4.66× |
| 10000 | 1 | 1.00× | 1.00× | 1.00× | 1.00× | 1.00× |
| 10000 | 4 | 14.95× | 3.88× | 3.15× | 1.23× | 3.92× |
| 10000 | 8 | 29.45× | 6.96× | 6.55× | 1.45× | 7.03× |

The 100k-description one- and four-thread cases were not run. These estimates use measured catalogue seconds per forward and scoring seconds per pair at 10k descriptions, keeping the same 10k requests. Load, query inference, output and residual wall time are held constant. Additional spill I/O, changes in contention, and RSS are not predicted.

| Descriptions | Threads | Kind | Load s | Embedding s | Scoring s | Output s | Wall s |
|---:|---:|---|---:|---:|---:|---:|---:|
| 100000 | 1 | Estimate | 53.71 | 21449.14 | 141.91 | 0.93 | 21647.47 |
| 100000 | 4 | Estimate | 3.59 | 5126.44 | 45.09 | 0.75 | 5176.68 |

Seven cases were measured. The completed 1k-description, one-thread case was reused after verifying the extension SHA256. The owner reduced the matrix to avoid repeating hours of inference: 1k and 10k descriptions at 1/4/8 threads, and 100k at eight threads. Only development inputs were read. Every generated catalogue and request text is unique in its table.

CPUs 0-7, eight distinct physical cores; shared development host, not an isolated benchmark machine.

The earlier roughly 0.8 seconds per short text came mainly from copying/transposing immutable fp32 linear weights on every forward. Seventy-two layouts (324 MiB) are now prepared once at model load and shared across executors. Model loading was already excluded from the old embedding timer. A repeated-text diagnostic made five catalogue forwards for 601 descriptions and three request forwards, so it did not embed every repeated row.

Parallel dispatch fixes the previous serial catalogue submission and the single-input-worker limitation. Fp32 models now use up to eight one-thread executors instead of four two-thread executors. Mapper forwards keep a fixed singleton shape; ordinary embedding callers retain coalescing. GGML was built without OpenMP. Each measured case made exactly one forward per unique catalogue/request text.

The eight-lane scoring kernel is retained. It uses rounded float products and fixed-order double accumulation with contraction disabled. Default and 1 MB development parity both preserve 1,920/1,920 first hits, maximum score error 3.2475252842445457e-7; best/runner-up keys and score bits agree between budgets. Property tests cover partitions, shuffled order and threads.

At 1,000 descriptions, embedding speedups are 3.63x / 4.81x at four/eight threads; scoring speedups are 2.35x / 2.84x. Eight-thread aggregate executor queue wait is 1.12s across 11,000 forwards. Aggregate execution time is 1.58x the one-thread value: remaining sublinear inference scaling occurs within execution, not in admission queues. Shared CPU/cache/memory resources and host contention can affect it; these measurements do not isolate their individual contributions.

At 10,000 descriptions, embedding speedups are 3.88x / 6.96x at four/eight threads; scoring speedups are 3.15x / 6.55x. Eight-thread aggregate executor queue wait is 4.19s across 20,000 forwards. Aggregate execution time is 1.11x the one-thread value: remaining sublinear inference scaling occurs within execution, not in admission queues. Shared CPU/cache/memory resources and host contention can affect it; these measurements do not isolate their individual contributions.

The measured 100k-description case uses the spill path. Peak process RSS is 1243.6 MiB with a 64 MB catalogue budget and 256 MB DuckDB memory_limit. The catalogue setting bounds blocks and workspaces, not total RSS. Model weights, prepared layouts and inference allocations sit outside DuckDB memory_limit; DuckDB-managed collection/sort buffers count against it.

To reproduce the reduced matrix with tools/benchmark_text_catalogue_scale.py, run --sizes 1000 10000 --threads 1 4 8 --requests 10000, then --sizes 100000 --threads 8 --requests 10000, using separate --output files. The published run reused its already completed 1k/one-thread case instead of rerunning it.

Estimated 100k wall times are 6.01 hours at one thread and 1.44 hours at four threads. The eight-thread 35.39-minute value is measured. Ratios between these estimates and that measurement are not presented as measured speedups.
