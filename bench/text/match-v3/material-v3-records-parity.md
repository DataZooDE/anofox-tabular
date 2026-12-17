# Phase Y all-population record parity

Explicit kinds; per-customer country hints canonicalize phones as in HF reference. No header-less claim.

v3/spent6 compare to the pre-company-rule reference; spent7 compares to frozen v2.1. Not Phase Y changes.

| Population | Pairs | Changed by company field | Full max delta | Without-company max delta | Above .001 |
|---|---:|---:|---:|---:|---:|
| v3 | 1600 | 215 | 2.8614211639022e-07 | 2.8614211639022e-07 | 0 |
| spent6 | 1600 | 233 | 2.613143287311104e-07 | 2.613143287311104e-07 | 0 |
| spent7 | 1600 | 0 | 1.5213527748692002e-07 | 1.5213527748692002e-07 | 0 |

Records without company match independently recomputed reference scores on each host. Each changed company field has positive weight in these usable records, so the changed-field and changed-record counts coincide. SQL scores use the new C++ rule; reference scores independently use cached HF cosine and host JW primitives. The JSON report includes the 20 largest differences with SQL field components.

Change-count baseline: v3/spent6 compare to the pre-company-rule reference; spent7 compares to frozen v2.1. Not Phase Y changes.
Execution: Sequential 512-row batches and separate projections, threads=8; prior large query terminated abnormally.
