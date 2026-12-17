# Spent6 scalar parity

| Type | Pairs | Max delta | Above .001 | Intentional changes |
|---|---:|---:|---:|---:|
| person | 1600 | 3.7429815069600636e-07 | 0 | 0 |
| company | 640 | 2.5366456235520474e-07 | 0 | 0 |
| vendor | 800 | 2.385226134382634e-07 | 0 | 0 |
| address | 1600 | 2.969183077183857e-07 | 0 | 84 |
| material | 2120 | 1.474126684053445e-07 | 0 | 480 |

All 1600 explicit spent6 customer records also pass per-pair parity: maximum
absolute delta 2.613143287311104e-7, zero above 1e-3. See
[record parity details](spent6-records-parity.json). Phone values use each
customer's country hint, as in the HF reference; this is not header-less parity.
