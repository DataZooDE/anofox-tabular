# Task 16: positive-Granite selection and evidence repairs

**Development only; no frozen gates or blind exam.** Read-only Lane E fixture commit `c75c71fab077f6d654269c8e21d2db8cb1481f44`. [Rules, floors proposal and remaining decisions](../../../../docs/dev/text-match-task16.md).

C = clipped Granite cosine; JW = host DuckDB whole-string JW; ME = symmetric token Monge-Elkan; N = shared NUMBER tokens plus explicit material attributes. Embedding revision `a9cb5338491faf32b73dd17b714a31821c021bbf`, HF CPU fp32, at most eight threads. No ggml/product parity or throughput claim.

## Selected fixed constants and constraint cost

| Type | Weights | CV AUC | Conditional split 95% CI | Δ vs unconstrained optimum [paired split 95%] |
|---|---|---:|---|---|
| company_name | C=0.50, JW=0.10, ME=0.40, D=0.00 | 0.985147 | [0.984754, 0.985540] | 0.000000 [0.000000, 0.000000] |
| person_name | C=0.70, JW=0.00, ME=0.30, D=0.00 | 0.981388 | [0.980901, 0.981875] | -0.003402 [-0.003655, -0.003149] |
| address | C=1.00, A=0.00, JW=0.00 | 1.000000 | [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| material_text | C=0.60, JW=0.10, ME=0.30, N=0.00 | 1.000000 | [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |

All searches permitted C≥.05; C≥.10 was retained because its best admissible mean was within one SE of the C≥.05 best. One-SE simplification then ran within the chosen feasible set. C is exempt from the component-gain admission test by owner decision; other nonzero components must still help. Max/plain-mean blends remain diagnostic only. Free text remains C=1 without a new search.

The reported cost includes one-SE simplification. Its split from the optimum-only constraint cost is:

| Type | Unconstrained optimum weights | Constraint optimum Δ | Simplification Δ |
|---|---|---:|---:|
| company_name | {'C': 0.5, 'JW': 0.1, 'ME': 0.4, 'D': 0.0} | 0.000000 | 0.000000 |
| person_name | {'C': 0.0, 'JW': 0.0, 'ME': 1.0, 'D': 0.0} | -0.003323 | -0.000079 |
| address | {'C': 1.0, 'A': 0.0, 'JW': 0.0} | 0.000000 | 0.000000 |
| material_text | {'C': 0.6, 'JW': 0.1, 'ME': 0.3, 'N': 0.0} | 0.000000 | 0.000000 |

Intervals of repeat means are conditional split variability, not population CIs. The selected grid is evaluated on development data; no claim of independent confirmation. Paired cluster-bootstrap intervals below use 10,000 identical draws, seed 625814. Material grouping is source MATNR, preserving repeated language/perturbation rows conditional on the fixed candidate pool; it does not imply unseen target MATNRs. Cross-language material positives are excluded from selection.

## Baselines on the same CV folds

| Type | Selected | C only | JW only | Mean(C,JW) | Max(C,JW) |
|---|---:|---:|---:|---:|---:|
| company_name | 0.985147 | 0.976312 | 0.956658 | 0.977081 | 0.983054 |
| person_name | 0.981388 | 0.980763 | 0.901417 | 0.974947 | 0.982254 |
| address | 1.000000 | 0.988585 | 0.978961 | 0.986321 | 0.985878 |
| material_text | 1.000000 | 0.920082 | 0.763449 | 0.803373 | 0.899625 |

Address/material raw baselines omit the veto; `C_with_conflict_rule` in JSON isolates its effect. N received zero scalar weight, but the explicit attribute-conflict rule remains active and essential. Historical BGE availability is unchanged: only old vendor development pairs, reported in task 15. No new BGE scores or material BGE reference were invented.

## Cohort AUC and paired uncertainty

### company_name / all

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 1390 | 296 | 0.947666 [0.925530, 0.961260] | -0.013974 [-0.024957, -0.007442] |
| JW | 1390 | 296 | 0.920120 [0.894230, 0.940928] | -0.041519 [-0.059597, -0.025576] |
| mean | 1390 | 296 | 0.946292 [0.925153, 0.961147] | -0.015348 [-0.026013, -0.007364] |
| max | 1390 | 296 | 0.961510 [0.944952, 0.973274] | -0.000130 [-0.004742, 0.004405] |
| selected | 1390 | 296 | 0.961640 [0.945179, 0.973477] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 1390 | 296 | 0.961640 [0.945179, 0.973477] | 0.000000 [0.000000, 0.000000] |

### company_name / gleif_visible

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 967 | 193 | 0.960290 [0.943050, 0.976834] | -0.009104 [-0.016923, -0.003408] |
| JW | 967 | 193 | 0.914963 [0.887543, 0.946426] | -0.054431 [-0.075441, -0.030049] |
| mean | 967 | 193 | 0.953047 [0.935423, 0.972566] | -0.016347 [-0.024935, -0.006790] |
| max | 967 | 193 | 0.966274 [0.950628, 0.982091] | -0.003120 [-0.007620, 0.001420] |
| selected | 967 | 193 | 0.969394 [0.953821, 0.984079] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 967 | 193 | 0.969394 [0.953821, 0.984079] | 0.000000 [0.000000, 0.000000] |

### company_name / vendor

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 423 | 103 | 0.988592 [0.974349, 0.998294] | -0.011377 [-0.025618, -0.001668] |
| JW | 423 | 103 | 0.993932 [0.985549, 0.999083] | -0.006038 [-0.014421, -0.000905] |
| mean | 423 | 103 | 0.998786 [0.996922, 0.999885] | -0.001183 [-0.003019, -0.000110] |
| max | 423 | 103 | 0.997998 [0.994649, 1.000000] | -0.001972 [-0.005331, 0.000000] |
| selected | 423 | 103 | 0.999970 [0.999820, 1.000000] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 423 | 103 | 0.999970 [0.999820, 1.000000] | 0.000000 [0.000000, 0.000000] |

### person_name / all

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 1600 | 400 | 0.980776 [0.973713, 0.987180] | -0.000485 [-0.000893, -0.000176] |
| JW | 1600 | 400 | 0.901500 [0.878548, 0.922575] | -0.079761 [-0.102309, -0.059104] |
| mean | 1600 | 400 | 0.974593 [0.967303, 0.981335] | -0.006669 [-0.009266, -0.004461] |
| max | 1600 | 400 | 0.982054 [0.975759, 0.987795] | 0.000793 [-0.000640, 0.002233] |
| selected | 1600 | 400 | 0.981261 [0.974234, 0.987608] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 1600 | 400 | 0.984746 [0.979120, 0.989854] | 0.003484 [0.001873, 0.005252] |

### person_name / DE

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 725 | 200 | 0.977657 [0.966016, 0.987820] | -0.000933 [-0.001804, -0.000270] |
| JW | 725 | 200 | 0.925448 [0.897135, 0.950377] | -0.053143 [-0.079294, -0.030273] |
| mean | 725 | 200 | 0.971219 [0.958762, 0.982383] | -0.007371 [-0.011484, -0.004043] |
| max | 725 | 200 | 0.978714 [0.967988, 0.988196] | 0.000124 [-0.002379, 0.002648] |
| selected | 725 | 200 | 0.978590 [0.967069, 0.988669] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 725 | 200 | 0.981790 [0.972068, 0.990192] | 0.003200 [0.000740, 0.005977] |

### person_name / EN

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 875 | 200 | 0.983085 [0.973670, 0.990998] | -0.000252 [-0.000685, -0.000007] |
| JW | 875 | 200 | 0.875333 [0.839653, 0.907828] | -0.108004 [-0.143983, -0.075222] |
| mean | 875 | 200 | 0.977596 [0.968241, 0.985827] | -0.005741 [-0.009141, -0.002913] |
| max | 875 | 200 | 0.984719 [0.976590, 0.991629] | 0.001381 [-0.000247, 0.003234] |
| selected | 875 | 200 | 0.983337 [0.974003, 0.991210] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 875 | 200 | 0.987000 [0.979775, 0.993087] | 0.003663 [0.001531, 0.006236] |

### address / all

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 1600 | 425 | 0.988402 [0.983743, 0.992579] | -0.011598 [-0.016257, -0.007421] |
| JW | 1600 | 425 | 0.978557 [0.971973, 0.984501] | -0.021443 [-0.028027, -0.015499] |
| mean | 1600 | 425 | 0.985596 [0.980345, 0.990274] | -0.014404 [-0.019655, -0.009726] |
| max | 1600 | 425 | 0.984162 [0.978967, 0.988797] | -0.015838 [-0.021033, -0.011203] |
| selected | 1600 | 425 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 1600 | 425 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| C_with_conflict_rule | 1600 | 425 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |

### address / DE

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 725 | 213 | 0.986548 [0.978602, 0.993339] | -0.013452 [-0.021398, -0.006661] |
| JW | 725 | 213 | 0.987337 [0.979983, 0.993662] | -0.012663 [-0.020017, -0.006338] |
| mean | 725 | 213 | 0.986695 [0.978910, 0.993389] | -0.013305 [-0.021090, -0.006611] |
| max | 725 | 213 | 0.987685 [0.980453, 0.993852] | -0.012315 [-0.019547, -0.006148] |
| selected | 725 | 213 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 725 | 213 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| C_with_conflict_rule | 725 | 213 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |

### address / EN

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 875 | 212 | 0.990815 [0.985481, 0.995434] | -0.009185 [-0.014519, -0.004566] |
| JW | 875 | 212 | 0.970887 [0.960044, 0.980466] | -0.029113 [-0.039956, -0.019534] |
| mean | 875 | 212 | 0.986098 [0.978848, 0.992292] | -0.013902 [-0.021152, -0.007708] |
| max | 875 | 212 | 0.984241 [0.977547, 0.990167] | -0.015759 [-0.022453, -0.009833] |
| selected | 875 | 212 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 875 | 212 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| C_with_conflict_rule | 875 | 212 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |

### material_text / all

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 4416 | 960 | 0.919000 [0.910019, 0.927912] | -0.080965 [-0.089941, -0.072048] |
| JW | 4416 | 960 | 0.762970 [0.745207, 0.780254] | -0.236995 [-0.254757, -0.219715] |
| mean | 4416 | 960 | 0.803557 [0.787930, 0.818824] | -0.196408 [-0.212029, -0.181148] |
| max | 4416 | 960 | 0.899273 [0.887462, 0.910844] | -0.100692 [-0.112503, -0.089120] |
| selected | 4416 | 960 | 0.999965 [0.999924, 0.999993] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 4416 | 960 | 0.999965 [0.999924, 0.999993] | 0.000000 [0.000000, 0.000000] |
| C_with_conflict_rule | 4416 | 960 | 0.999510 [0.999265, 0.999712] | -0.000455 [-0.000685, -0.000262] |

### material_text / DE

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 2208 | 480 | 0.928672 [0.918519, 0.938490] | -0.071328 [-0.081481, -0.061510] |
| JW | 2208 | 480 | 0.759839 [0.737175, 0.782130] | -0.240161 [-0.262825, -0.217870] |
| mean | 2208 | 480 | 0.807281 [0.787395, 0.826578] | -0.192719 [-0.212605, -0.173422] |
| max | 2208 | 480 | 0.907441 [0.894273, 0.920287] | -0.092559 [-0.105727, -0.079713] |
| selected | 2208 | 480 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 2208 | 480 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| C_with_conflict_rule | 2208 | 480 | 0.999583 [0.999250, 0.999843] | -0.000417 [-0.000750, -0.000157] |

### material_text / EN

| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |
|---|---:|---:|---|---|
| C | 2208 | 480 | 0.911672 [0.899588, 0.923577] | -0.088328 [-0.100412, -0.076423] |
| JW | 2208 | 480 | 0.767469 [0.743403, 0.790850] | -0.232531 [-0.256597, -0.209150] |
| mean | 2208 | 480 | 0.799497 [0.778607, 0.819469] | -0.200503 [-0.221393, -0.180531] |
| max | 2208 | 480 | 0.891991 [0.876854, 0.906854] | -0.108009 [-0.123146, -0.093146] |
| selected | 2208 | 480 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| unconstrained_best | 2208 | 480 | 1.000000 [1.000000, 1.000000] | 0.000000 [0.000000, 0.000000] |
| C_with_conflict_rule | 2208 | 480 | 0.999614 [0.999317, 0.999844] | -0.000386 [-0.000683, -0.000156] |

## Address repair

Country hints come from visible country text. Unit/house/postcode/sub-building vetoes require explicit text evidence, not merely a libpostal label. An unlabeled house number cannot become a unit. One-sided missing units never conflict; no arbitrary parsed building-name veto remains.

False positive-pair veto counts: `{}` (zero). True apartment conflicts: 25/25 score zero. Positive pairs with a unit absent on at least one side: 353. 'High Street 159' without a unit versus 'High Street 159, Flat 59' now has no unit conflict.

Perfect practice AUC/degenerate bootstrap intervals do not establish perfect unseen-address quality.

## Phone audit: fixture validity defect

All 1,050 nonempty observations agree with **phonenumbers 9.0.43**, the exact reference metadata version: GB 408 valid / 102 invalid; DE 540 valid / 0 invalid; **zero parser validity mismatches**. E.164 conversion preserves reference validity. All 23 missed positive pairs are explained by these invalid GB values.

`city_phone` in `tools/text_fixtures/dev_v3_macros.sql` appends arbitrary subscriber digits to an area prefix. The source does not designate invalid-phone challenge cases or rejection-sample valid numbers; fixture checks assert formatting, not validity. National-region handling is correct. Keep strict invalid handling; ask lane E to generate/reference-validate valid canonical and changed phones, then render national/E.164 formats. [Full record/pair audit for the handoff](phone-audit.json). No fixture was modified.

## MAKT hard negatives by language

| Cohort/kind | n | Mean [95% cluster CI] | Max | Zero | >.50 | >.90 | AUC vs same-language positives |
|---|---:|---|---:|---:|---:|---:|---:|
| EN/bom_parent_component | 192 | 0.700962 [0.689226, 0.712642] | 0.812957 | 0 | 192 | 0 | 1.000000 |
| EN/different_grade | 192 | 0.000000 [0.000000, 0.000000] | 0.000000 | 192 | 0 | 0 | 1.000000 |
| EN/different_pressure | 192 | 0.000000 [0.000000, 0.000000] | 0.000000 | 192 | 0 | 0 | 1.000000 |
| EN/different_rubber | 192 | 0.000000 [0.000000, 0.000000] | 0.000000 | 192 | 0 | 0 | 1.000000 |
| EN/different_size | 192 | 0.000000 [0.000000, 0.000000] | 0.000000 | 192 | 0 | 0 | 1.000000 |
| EN/easy | 718 | 0.318042 [0.296527, 0.339582] | 0.740790 | 311 | 368 | 0 | 1.000000 |
| EN/spare_vs_finished | 50 | 0.871639 [0.870987, 0.872280] | 0.877244 | 0 | 50 | 0 | 1.000000 |
| DE/bom_parent_component | 192 | 0.740179 [0.729208, 0.751556] | 0.855231 | 0 | 192 | 0 | 1.000000 |
| DE/different_grade | 192 | 0.000000 [0.000000, 0.000000] | 0.000000 | 192 | 0 | 0 | 1.000000 |
| DE/different_pressure | 192 | 0.000000 [0.000000, 0.000000] | 0.000000 | 192 | 0 | 0 | 1.000000 |
| DE/different_rubber | 192 | 0.000000 [0.000000, 0.000000] | 0.000000 | 192 | 0 | 0 | 1.000000 |
| DE/different_size | 192 | 0.000000 [0.000000, 0.000000] | 0.000000 | 192 | 0 | 0 | 1.000000 |
| DE/easy | 718 | 0.317028 [0.296060, 0.338253] | 0.763803 | 311 | 358 | 0 | 1.000000 |
| DE/spare_vs_finished | 50 | 0.912779 [0.912164, 0.913359] | 0.916151 | 0 | 50 | 50 | 1.000000 |

Each hard-slice AUC uses all 480 positives of its language; those positives repeat across slices. The negative-only means/counts are not AUCs. Score .50/.90 counts are diagnostics, not calibrated acceptance thresholds. All four explicit size/pressure/grade/rubber contradictions score zero (192 per kind per language). BOM/spare scores can remain high despite perfect within-language AUC; no truth-side BOM/MARA IDs enter features.

### Highest-scored hard examples

| Cohort/kind | Left | Right | Score |
|---|---|---|---:|
| EN/bom_parent_component | C-pump VARO DN40 PN63 1.4408 | Housing HERA DN40 PN63 1.4408 | 0.812957 |
| EN/different_grade | Valve KARO DN150 PN63 1.4571 | Valve KARO DN150 PN63 1.4301 | 0.000000 |
| EN/different_pressure | Valve KARO DN25 PN10 1.4571 | Valve KARO DN25 PN63 1.4571 | 0.000000 |
| EN/different_rubber | O-rg NERO 35X3mm FKM75 | O-rg NERO 35X3mm NBR90 | 0.000000 |
| EN/different_size | Valve KARO DN25 PN10 GG25 | Valve KARO DN65 PN10 GG25 | 0.000000 |
| EN/easy | C-pump VARO DN150 PN16 1.4301 | Valve KARO DN150 PN16 GGG40 | 0.740790 |
| EN/spare_vs_finished | Spare pump mod VARO DN65 PN63 GG25 | C-pump VARO DN65 PN63 GG25 | 0.877244 |
| DE/bom_parent_component | KR-Pumpe VARO DN40 PN10 1.4408 | Gehäuse HERA DN40 PN10 1.4408 | 0.855231 |
| DE/different_grade | Gehäuse HERA DN100 PN40 1.4571 | Gehäuse HERA DN100 PN40 1.4301 | 0.000000 |
| DE/different_pressure | Gehäuse HERA DN50 PN40 GGG40 | Gehäuse HERA DN50 PN10 GGG40 | 0.000000 |
| DE/different_rubber | GLRD SILO 45mm PN10 NBR90 | GLRD SILO 45mm PN10 FKM75 | 0.000000 |
| DE/different_size | Ventil KARO DN80 PN10 1.4408 | Ventil KARO DN65 PN10 1.4408 | 0.000000 |
| DE/easy | Gehäuse HERA DN20 PN10 GG25 | KR-Pumpe VARO DN20 PN10 GGG40 | 0.763803 |
| DE/spare_vs_finished | KR-Pumpe VARO DN125 PN25 GG25 | ERS-Pumpmod VARO DN125 PN25 GG25 | 0.916151 |

### Positive perturbations

| Cohort/perturbation | n | Mean [95% cluster CI] | Minimum |
|---|---:|---|---:|
| EN/duplicate_abbreviation | 80 | 0.941004 [0.936890, 0.945266] | 0.913169 |
| EN/duplicate_reordered | 80 | 0.957639 [0.955785, 0.959498] | 0.937944 |
| EN/duplicate_rubber_synonym | 80 | 0.936569 [0.934555, 0.938588] | 0.922381 |
| EN/duplicate_typo | 80 | 0.968204 [0.964036, 0.972033] | 0.918411 |
| EN/duplicate_unit_spellings | 80 | 0.958157 [0.954720, 0.961392] | 0.911138 |
| EN/duplicate_uppercase | 80 | 0.991117 [0.989648, 0.992398] | 0.962254 |
| DE/duplicate_abbreviation | 80 | 0.942062 [0.938230, 0.946030] | 0.917746 |
| DE/duplicate_reordered | 80 | 0.958073 [0.956063, 0.960036] | 0.939665 |
| DE/duplicate_rubber_synonym | 80 | 0.931797 [0.931094, 0.932460] | 0.924454 |
| DE/duplicate_typo | 80 | 0.967948 [0.964160, 0.971466] | 0.918660 |
| DE/duplicate_unit_spellings | 80 | 0.969055 [0.966096, 0.971851] | 0.933845 |
| DE/duplicate_uppercase | 80 | 0.987441 [0.985152, 0.989550] | 0.962068 |

### Cross-language pairs: report only

n=192, positives=192, negatives=0: **AUC undefined**. Mean=0.935573, 95% cluster CI [0.929954, 0.941430]; minimum=0.873623; 147/192 scores exceed .90 (diagnostic).

Observed within-language separation margins (minimum positive minus maximum negative): `{'EN': {'minimum_positive': 0.9111376727314626, 'maximum_negative': 0.8772442977543572, 'margin': 0.03389337497710543}, 'DE': {'minimum_positive': 0.9177464280390627, 'maximum_negative': 0.9161512197080492, 'margin': 0.0015952083310134535}}`. Small margins must not be interpreted as guaranteed rank preservation under model rounding or new families.

## Record application, unchanged aggregate weights

Task-15 aggregation (.50 person/.30 company/.10 address/.10 each strict field) was applied with the new fuzzy rules. This is descriptive practice evaluation, **not a new nested record CV or aggregation selection**. At least two jointly filled fields still required; no .75 coverage threshold.

| Cohort | n scored | Positive | AUC [95% cluster CI] |
|---|---:|---:|---|
| all | 1481 | 377 | 0.999863 [0.999694, 0.999972] |
| EN | 769 | 177 | 0.999905 [0.999692, 1.000000] |
| DE | 712 | 200 | 0.999834 [0.999546, 1.000000] |

Statuses remain 1,481 ok /119 invalid /0 insufficient /0 ambiguous under explicit kinds; 23 EN positives remain missed. Do not silently drop them or claim the generator repair has already landed.

## Projected-catalogue mapping diagnostic

Unchanged Lane F rule: Granite cosine + .75 Tversky, catalogue-only penalty .25, score every key and take the maximum over its available descriptions. Uses the projected catalogue, **not full bilingual MAKT**. This diagnostic does not train the pair matcher, introduce a reranker, or change any #165 gate.

| Direction | n | C-only top-1 | Fixed #165 top-1 [95% cluster CI] | Cosine recall@50 |
|---|---:|---:|---|---:|
| DE | 300 | 0.730000 | 0.916667 [0.883333, 0.946667] | 0.996667 |
| DE_cross | 100 | 0.580000 | 0.790000 [0.710000, 0.870000] | 0.980000 |
| EN | 300 | 0.790000 | 0.940000 [0.913333, 0.966667] | 1.000000 |
| EN_cross | 100 | 0.220000 | 0.590000 [0.490000, 0.680000] | 0.810000 |

DE_cross means DE→EN; EN_cross means EN→DE. Cross-language mapping is report-only. All requests are matched; no no-match rejection or precision estimate follows. Mapping floor decisions belong with lane F/owner.

## Freeze readiness and vendor request

Keep proposed pair AUC ≥.95 for mandatory EN/DE person/address/material cohorts and visible-link companies/vendors; require ≥20 positives and ≥20 negatives per mandatory AUC cohort. Add exact explicit-attribute conflict tests and ≥99% zero scores on the four contradiction slices (minimum 40 negatives per language/kind). Do not gate the positive-only cross-language pairs with AUC. Existing floors/verdicts remain untouched.

**EN vendors:** 14 positives/48 negatives currently. Minimum addition: **6 positives from 6 new entities**. Recommended addition: **46 positives plus 138 negatives**, producing 60 positives/186 negatives (246 pairs), with independent source clusters and hard legal-form/prefix confusions. Lane E should reserve every new source entity in the ledger.

Remaining freeze blockers: fixture phone repair and updated record evaluation; EN vendor support; owner sign-off on the evidence rules, profile-scoped Viton/FKM synonym and hard BOM/spare score interpretation. The expanded heldout6 exclusion ledger contains 8,512 entries; the exact proposed exam additions are in the linked dev note.
