# Dev parity baseline

| Kind | Pairs | Reference AUC | SQL AUC | Max delta | Above .001 |
|---|---:|---:|---:|---:|---:|
| person_name | 1600 | 0.9812614583333333 | 0.9814010416666666 | 3.549691828252932e-07 | 0 |
| company_name | 1032 | 0.8340519399875809 | 0.8340519399875809 | 8.059525358206088e-08 | 0 |
| address | 1600 | 1.0 | 1.0 | 2.3381624203455686e-07 | 0 |
| material_text | 4608 | 0.9948466736593364 | 0.9948466736593364 | 2.124592414221027e-07 | 0 |

## Frozen CV

| Kind | Eligible pairs | Reference AUC | SQL AUC |
|---|---:|---:|---:|
| person_name | 1600 | 0.9813883268133734 | 0.9815773880119302 |
| company_name | 967 | 0.9411121272251688 | 0.9411121272251688 |
| address | 1600 | 1.0 | 1.0 |
| material_text | 4416 | 0.9949849375067679 | 0.9949849375067679 |

## Published company population
Pairs: 1390 (including 423 supplementary vendor pairs).
Reference CV: 0.9695090271741723; SQL CV: 0.9695090271741723.

Supplementary vendor parity: {"max_delta": 7.331341622673904e-08, "above_1e_3": 0, "w_changes": 416}.

## Person CV numerical boundary
Raw reference CV: 0.9813883268133734; raw SQL CV: 0.9815773880119302.
Their three-decimal displays straddle a rounding boundary due to tiny floating-point ordering differences near ties. Per-pair parity is the accepted gate. Scores and the frozen evaluation protocol are unchanged.

Company cohort gleif_visible is not a language. CV uses the stored frozen fold assignments and eligibility. Company CV is restricted to the requested company file; the published aggregate additionally includes vendor pairs. EN/DE are languages; EN-DE is cross-language and gleif_visible has no language annotation.

null means undefined (for example a single-class cohort), not zero AUC

Complete cohort/CV results and worst-pair components are in dev-parity.json.

Measured throughput: 39.88919463655172 pairs/s; seconds: 221.61390021897387.
User-reported baseline: 8800 pairs / 941 seconds = 9.35 pairs/s. Different run conditions; not a controlled speedup measurement.

Cumulative U/W intentional reference score changes versus the pre-U baseline: {"person_name": 0, "company_name": 1032, "address": 0, "material_text": 7}.

Phase W changes versus the U rules: {"person_name": 0, "company_name": 1032, "address": 0, "material_text": 0}.

Company CV here describes parity on the v3 population. The reported selection performance remains the combined-development nested estimate in company-v-cv.md.
