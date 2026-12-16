# Fresh-process catalogue development parity

Verdict: **PASS**.

Each cell starts a fresh process with an empty HOME, then provisions verified Granite assets from a local file mirror. No network downloads or held-out inputs. Both returned keys and both DOUBLE score bit patterns are compared across all cells.

| DuckDB | Threads | Budget | Identical first hits | Maximum reference score error | Same keys and score bits |
|---|---:|---|---:|---:|---|
| v2.0.1 | 1 | 1MB | 1920/1920 | 3.247525284e-07 | True |
| v2.0.1 | 1 | 64MB | 1920/1920 | 3.247525284e-07 | True |
| v2.0.1 | 4 | 1MB | 1920/1920 | 3.247525284e-07 | True |
| v2.0.1 | 4 | 64MB | 1920/1920 | 3.247525284e-07 | True |
| v2.0.1 | 8 | 1MB | 1920/1920 | 3.247525284e-07 | True |
| v2.0.1 | 8 | 64MB | 1920/1920 | 3.247525284e-07 | True |
| v1.5.6 | 1 | 1MB | 1920/1920 | 3.247525284e-07 | True |
| v1.5.6 | 1 | 64MB | 1920/1920 | 3.247525284e-07 | True |
| v1.5.6 | 4 | 1MB | 1920/1920 | 3.247525284e-07 | True |
| v1.5.6 | 4 | 64MB | 1920/1920 | 3.247525284e-07 | True |
| v1.5.6 | 8 | 1MB | 1920/1920 | 3.247525284e-07 | True |
| v1.5.6 | 8 | 64MB | 1920/1920 | 3.247525284e-07 | True |

Reference: pinned development-confirm Granite cosine plus Round-6 Tversky (weight 0.75, catalogue-only penalty 0.25); tolerance 1e-6. JSON records binary hashes and digest of all 1,920 best/runner-up keys and score bits per cell.

Not run here: Windows and macOS model parity. Their default CI now exercises the real catalogue paths with the deterministic C++ test embedder.
