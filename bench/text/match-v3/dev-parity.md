# Dev parity baseline

| Kind | Pairs | Reference AUC | SQL AUC | Max delta | Above .001 |
|---|---:|---:|---:|---:|---:|
| person_name | 1600 | 0.9812614583333333 | 0.9814010416666666 | 3.549691828252932e-07 | 0 |
| company_name | 1032 | 0.8574805200008012 | 0.8574805200008012 | 2.686508447924396e-07 | 0 |
| address | 1600 | 1.0 | 1.0 | 2.3381624203455686e-07 | 0 |
| material_text | 4608 | 0.9990259492348251 | 0.9990259492348251 | 2.124592414221027e-07 | 0 |

## Frozen CV

| Kind | Eligible pairs | Reference AUC | SQL AUC |
|---|---:|---:|---:|
| person_name | 1600 | 0.9813883268133734 | 0.9815773880119302 |
| company_name | 967 | 0.9703030908988672 | 0.9703030908988672 |
| address | 1600 | 1.0 | 1.0 |
| material_text | 4416 | 1.0 | 1.0 |

## Published company population
Pairs: 1390 (including 423 supplementary vendor pairs).
Reference CV: 0.9851471386100188; SQL CV: 0.9851471386100188.

## Person CV numerical boundary
Raw reference CV: 0.9813883268133734; raw SQL CV: 0.9815773880119302.
Their three-decimal displays straddle a rounding boundary due to tiny floating-point ordering differences near ties. Per-pair parity is the accepted gate. Scores and the frozen evaluation protocol are unchanged.

Company cohort gleif_visible is not a language. CV uses the stored frozen fold assignments and eligibility. Company CV is restricted to the requested company file; the published aggregate additionally includes vendor pairs. EN/DE are languages; EN-DE is cross-language and gleif_visible has no language annotation.

null means undefined (for example a single-class cohort), not zero AUC

Complete cohort/CV results and worst-pair components are in dev-parity.json.

Measured throughput: 61.607526257994735 pairs/s; seconds: 143.488962094998.
User-reported baseline: 8800 pairs / 941 seconds = 9.35 pairs/s. Different run conditions; not a controlled speedup measurement.

Final review validation run overlapped the DuckDB 1.5.6 full suite. Its timing is not an isolated throughput benchmark. The R7 run without that overlap measured 66.72 pairs/s.
