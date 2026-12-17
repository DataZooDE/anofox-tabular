# Phase W customer-record parity

Explicit kinds; per-customer country hints canonicalize phones as in HF reference. No header-less claim.

Original pre-company-rule reference (.50 cosine/.10 whole JW/.40 ME), not the preceding Phase W rule. SQL parity uses the current v2.1 rule.

| Population | Pairs | Changed by company field | Full max delta | Without-company max delta | Above .001 |
|---|---:|---:|---:|---:|---:|
| v3 | 1600 | 215 | 2.8614211639022e-07 | 2.8614211639022e-07 | 0 |
| spent6 | 1600 | 233 | 2.613143287311104e-07 | 2.613143287311104e-07 | 0 |

On each host, records without company retain their pre-company-rule reference scores. Each changed company field has positive weight in these usable records, so the changed-field and changed-record counts coincide. SQL scores use the new C++ rule; reference scores independently use cached HF cosine and host JW primitives. The JSON report includes the 20 largest differences with SQL field components.
