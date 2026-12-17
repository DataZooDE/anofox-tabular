# Phase Z review validation

The selected rule, alias contents, candidate grid and saved folds are unchanged. The freeze remains pending owner decision.

## Red / green

- The baseline header fails 14 of the 64 checks over 32 Python-derived inputs; the RE2 version passes. The fixture is registered in the normal C++ suite.
- SQL pins exact code penalties and evidence, all review counterexamples, and a 1 MiB material input. The expanded numeric oracle exposed 48 spent7 diameter diagnostics; a separate red SQL test pins the Unicode boundary correction.

## Final validation

| DuckDB | Population | Pairs | Max score delta | Max component delta | Component / evidence / status mismatches |
|---|---|---:|---:|---:|---|
| 2.0.1 | v3 | 4608 | 2.77240936e-07 | 4.62068226e-07 | 0 / 0 / 0 |
| 2.0.1 | spent6 | 2120 | 2.18310874e-07 | 3.63851457e-07 | 0 / 0 / 0 |
| 2.0.1 | spent7 | 2434 | 2.21432033e-07 | 3.69053389e-07 | 0 / 0 / 0 |
| 1.5.6 | v3 | 4608 | 2.77240936e-07 | 4.62068226e-07 | 0 / 0 / 0 |
| 1.5.6 | spent6 | 2120 | 2.18310874e-07 | 3.63851457e-07 | 0 / 0 / 0 |
| 1.5.6 | spent7 | 2434 | 2.21432034e-07 | 3.69053389e-07 | 0 / 0 / 0 |

Parity checks every material component (including legacy numeric diagnostics) and the complete evidence list against the independent reference, using each host’s stock JW. The 9162-pair corpus is complemented by the targeted normalization/code fixtures; it does not establish equivalence for every Unicode string.

- 2.0.1: full suite — 102 skipped tests, 38516 assertions in 498 test cases; text-match model suite and fixture — 2 skipped tests, 490 assertions in 31 test cases.
- 2.0.1: 9295 non-material scores unchanged exactly (3200 person, 2895 company, 3200 address).
- 1.5.6: full suite — 112 skipped tests, 34421 assertions in 458 test cases; text-match model suite and fixture — 2 skipped tests, 490 assertions in 31 test cases.
- 1.5.6: 9295 non-material scores unchanged exactly (3200 person, 2895 company, 3200 address).

The 1.5.6 full suite uses an isolated HOME: otherwise the installed models invalidate missing-model provisioning assertions. Model suites use the installed verified model home. Both release builds pass. Docs: 353 PASS / 0 FAIL / 0 STALE. Plugin: seven skills / zero problems. All 28 resource fingerprints verify.

## Outer-test and strict-seal diagnostics

| Repeat/fold | Saved candidate | Cross-language test positives | Mean score |
|---|---:|---:|---:|
| 0/0 | 122 | 80 | 0.929554822 |
| 0/1 | 121 | 43 | 0.942714618 |
| 0/2 | 121 | 69 | 0.916808417 |
| 1/0 | 122 | 85 | 0.951427707 |
| 1/1 | 121 | 80 | 0.906558218 |
| 1/2 | 121 | 27 | 0.917217875 |
| 2/0 | 121 | 81 | 0.957877680 |
| 2/1 | 122 | 57 | 0.901129588 |
| 2/2 | 121 | 54 | 0.911266973 |
| 3/0 | 121 | 0 | — |
| 3/1 | 121 | 80 | 0.929554822 |
| 3/2 | 122 | 112 | 0.915147405 |
| 4/0 | 122 | 79 | 0.881026777 |
| 4/1 | 121 | 69 | 0.916808417 |
| 4/2 | 121 | 44 | 0.999999976 |

All cross-language test rows are positive, so AUC is undefined; one partition has no support. The full-pool mean is descriptive only. Per-strict-slice support and zero rates, including null for absent slices, are in material-z-review-diagnostics.json and material-v3-selection.json.

Strict-seal rows: v3 384, spent6 240, spent7 240. Spelled-out aliases (declared ALIAS_PATTERN matches, excluding the Viton trade name): zero in each population. Hypothetical alias preprocessing changes zero veto decisions on these slices. Spelled-out seals remain outside the strict veto by owner decision; spelled-out-vs-abbreviation negatives are report-only and excluded from the heldout8 strict-zero slice.

Known reference bug: dotted-I in `O-Ring NİTRILE BUTADIENE RUBBER` is accepted by the Python case-insensitive alias matcher but fails its lookup with KeyError. The frozen Python semantics were not silently changed. The v4 note is a draft and has not been run.

## Reproduction

Use uv with tools/export_text/granite for the Python scripts. Run check_material_v3_parity.py and check_material_v3_unchanged.py from each worktree; the 1.5.6 run sets MATERIAL_V3_CACHE to the main worktree cache. The cache and all score staging remain gitignored.
