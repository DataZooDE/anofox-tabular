# Exact catalogue scale measurements

Status: PASS — exact ordered results match the previous implementation.

Task 11 remeasurement: only 10k and 100k descriptions, each with 10k unique development requests at eight threads. Fresh processes, real Granite inference, 64MB execution-wide catalogue budget and 256MB DuckDB memory_limit. Previous task 10 measurements are retained separately; versions are not mixed for speedups.

CPU: AMD Ryzen 9 3950X 16-Core Processor. Binary SHA-256: `4a6df939e5ad62d72c7947216fe7be23450e634fbb60c7f57032f7f0414b760d`.

Phase seconds are unions of recorded intervals. Model load includes weight preparation and executor construction. Embedding is catalogue plus request inference. Scoring includes spill block construction/loading; output measures result materialization. CLI serialization is in wall time. RSS is the complete process peak.

| Descriptions | Requests | Threads | Unique catalogue / requests | Load s | Embedding s | Scoring s | Output s | Wall s | Pairs/s (wall) | Pairs/s (scoring) | RSS MiB |
|---:|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 10,000 | 10,000 | 8 | 10,000 / 10,000 | 1.51 | 414.03 | 2.20 | 0.33 | 418.50 | 238949 | 45429388 | 977.3 |
| 100,000 | 10,000 | 8 | 100,000 / 10,000 | 1.52 | 2028.35 | 22.50 | 0.78 | 2054.63 | 486706 | 44448776 | 1212.6 |

Before/after comparison at eight threads, with identical development texts and ordered output hashes:

| Descriptions | Wall s, before → after | Wall speedup | Scoring s, before → after | RSS MiB, before → after |
|---:|---|---:|---|---|
| 10,000 | 534.48 → 418.50 | 1.28× | 2.17 → 2.20 | 1060.9 → 977.3 |
| 100,000 | 2123.33 → 2054.63 | 1.03× | 17.76 → 22.50 | 1243.6 → 1212.6 |

**Scoring-only performance goal: not met at 100k descriptions.** Scoring increased by 26.7% (17.76 → 22.50 s). Overall wall time fell by 3.2%, driven by embedding time, and RSS fell by 31.1 MiB. The bounded load/decode counts are verified, but are not evidence of a measured scoring speedup. A contiguous-row scheduling diagnostic did not improve scoring and was reverted.

Execution counters (the budget is 64,000,000 bytes):

| Descriptions | Path | Blocks | Batches | Loads | Decodes | Peak reserved bytes | Peak block bytes | Temp bytes |
|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 10,000 | spill | 5 | 5 | 25 | 10000 | 61102568 | 18299720 | 0 |
| 100,000 | spill | 49 | 5 | 245 | 10000 | 61102920 | 18300072 | 135462912 |

Spill finalization decodes requests once in budget-sized batches and loads each block once per batch, shared read-only by workers. One execution-wide reservation covers blocks, text staging, query caches, tokens, partial results and worker scratch, independent of concurrent locals. Source chunks are cached for output.

The first task 11 attempt improved wall time but increased RSS and slightly slowed scoring. Cache-sized scoring subranges and 16-query overlap groups now sit inside budget-sized I/O blocks without extra block loads. AVX builds avoid cross-lane extraction while retaining the same eight accumulator lanes and reduction order. Fully copied immutable fp32 weight layouts release 339,443,712 bytes of redundant original mapped pages on this POSIX host; the file mapping stays valid and values are unchanged. Drained embedding batches also advise away original mapped pages, preventing sparse vocabulary fault-around pages from accumulating for the entire execution; later accesses refault the same file values.

RSS includes model allocations outside DuckDB memory_limit and the engine-managed buffers separately governed by that limit. The catalogue setting bounds catalogue allocations/workspaces, not total process RSS. Each decoded request has a 64-byte TopTwo; resident scoring adds one 64-byte partial per worker. These are batch-bounded, not proportional to the whole request table.

Historical task 10 thread scaling and estimates below use the previous binary exclusively. No new 1/4-thread, 1k-description or 1M-description run was performed. Shared-host phase measurements, especially short scoring/output intervals, are not latency guarantees.

The separate eviction regression used 20,001 descriptions, 4,097 requests, eight threads, a 1 MB catalogue budget and 64 MB engine limit: 527 blocks × 59 batches = 31,093 loads, 4,097 decodes, peak reservation 919,610 bytes, and 13,598,720 bytes of temporary files. Winners and scores match the resident run. Default/1MB development parity both match 1,920/1,920 first hits, maximum reference score error 3.24752528424e-7, and identical best/runner-up score bits between budgets.

Historical task 10 evidence (previous binary; not remeasured):

| Descriptions | Threads | Load speedup | Embedding speedup | Scoring speedup | Output speedup | Wall speedup |
|---:|---:|---:|---:|---:|---:|---:|
| 1000 | 1 | 1.00× | 1.00× | 1.00× | 1.00× | 1.00× |
| 1000 | 4 | 0.12× | 3.63× | 2.35× | 1.00× | 3.51× |
| 1000 | 8 | 0.20× | 4.81× | 2.84× | 0.92× | 4.66× |
| 10000 | 1 | 1.00× | 1.00× | 1.00× | 1.00× | 1.00× |
| 10000 | 4 | 14.95× | 3.88× | 3.15× | 1.23× | 3.92× |
| 10000 | 8 | 29.45× | 6.96× | 6.55× | 1.45× | 7.03× |

Historical binary SHA-256: `e4d59729ef6e63046b835e7c3a54e3d022f0a90601f6c805158334f21cf6dc9c`. All original phase measurements and the old, explicitly estimated 100k one/four-thread cases remain under `historical_task10` in the JSON. These estimates do not predict the new implementation.

Earlier embedding root cause: each forward transposed immutable fp32 linear weights. CONT consumed 303.5 of 351.7 profiled milliseconds; preparing layouts once reduced CONT to 1.4 ms and total profiled compute to 50.5 ms. The eight-lane fixed-order kernel was retained: its isolated 2M-pair probe improved from 1.256 to 0.236 seconds. These historical probes are not end-to-end timings.
