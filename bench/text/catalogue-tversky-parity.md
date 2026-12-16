# Catalogue Tversky development parity

Status: PASS

Granite cosine + 0.75 × Tversky (request-only penalty 1, catalogue-only penalty 0.25). Whole joined bilingual catalogue, 300 keys; eight configured threads. Reference: pinned Round-6/7 scoring_rules.tversky_score. Development data only.

| Catalogue budget | First hits | Failures | Max score error | Limit |
|---|---:|---:|---:|---:|
| 25% (default) | 1920/1920 | 0 | 3.24752528424e-07 | 1e-6 |
| 1MB | 1920/1920 | 0 | 3.24752528424e-07 | 1e-6 |

Best and runner-up keys and score bits are identical between budgets. Model SQL regressions cover threads 1/4/8 and budgets 1MB/2MB/64MB; C++ partition/merge properties compare score bits. The request records also match the previous implementation exactly.

The dot product uses eight fixed lanes of rounded float products accumulated in double, followed by a fixed lane-order reduction, with contraction and fast-math disabled. AVX builds avoid cross-lane extraction using two 128-bit float products; a scalar oracle covers tail lengths and unaligned inputs, with bit-identical results. Non-finite results contribute zero. Immutable fp32 model weight layouts are prepared once and reused; inference and scoring run through a bounded work pool. Mapping disables runtime coalescing to preserve one-row forward shapes; fp32 executors each use one native thread. The forced budget exercises the shared execution reservation, bounded request decoding and one block load per request batch. A separate model regression forces actual buffer eviction at a 64 MB DuckDB limit and asserts temporary-file use and workspace counters. Source/extension hashes, both run summaries and all request records are in the JSON report.

| Group | Cohort | n | Reference correct | Extension correct | Recall@1 |
|---|---|---:|---:|---:|---:|
| original | EN_to_DE | 240 | 224 | 224 | 0.933333333 |
| original | DE_to_EN | 240 | 239 | 239 | 0.995833333 |
| original | same_EN | 240 | 239 | 239 | 0.995833333 |
| original | same_DE | 240 | 236 | 236 | 0.983333333 |
| original | all | 960 | 938 | 938 | 0.977083333 |
| messy | EN_to_DE | 240 | 223 | 223 | 0.929166667 |
| messy | DE_to_EN | 240 | 237 | 237 | 0.987500000 |
| messy | same_EN | 240 | 238 | 238 | 0.991666667 |
| messy | same_DE | 240 | 233 | 233 | 0.970833333 |
| messy | all | 960 | 931 | 931 | 0.969791667 |
