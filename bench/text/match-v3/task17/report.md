# Task 17: material product-kind development experiment

Development only; no product code, exam access, floor change or benchmark. Fixed task-16 base: `.60 C + .10 JW + .30 ME`, after the existing explicit attribute veto. Granite HF fp32, pinned `a9cb5338491faf32b73dd17b714a31821c021bbf`; 8 CPU threads. Existing task-16 input hashes identify the read-only lane-E c75c71f material data.

## Recommendation

Recommend **C (AND)** as a limited, development-selected BOM cap: both heads available, head cosine < .80, and different nearest prototype kinds; cap at .25. The selected prototype margin is **zero**, so it is agreement between two weak signals, not a calibrated confident kind classifier. Do not describe this as a solved assembly/spare veto or freeze a generalisation floor yet. It misses every spare-vs-finished negative and all three novel negative probes.

A: head cosine < .80, cap .75. B and high-confidence OR have no beneficial admissible setting; their strongest rejected settings are shown explicitly below, never recommended. The safe B/OR result is no-op. No coefficients were fitted; only the declared threshold/cap grid was selected.

## Fixed methods and protocol

`kind17.py` contains the complete reviewed root lexicon and abbreviation table. It segments compounds recursively, allowing empty/n/s/en/es/er/e links, and takes the last recognised noun before for/of/with/für/mit. KR-PUMPE, GLRD, C-pump, Impell. and O-Rg are expanded. This is a conservative lexicon-assisted head approximation, not a full German compound or English POS parser. Unknown heads abstain; unknown modifiers, typos and noun ordering remain limitations. The lexicon maps words to heads, never to kinds.

Attribute-like tokens containing digits and standalone unit labels are removed for the new signals; the pre-existing attribute parser still governs the score veto. This deliberately conservative stripping can also discard product codes. Series names are not enumerated or used as labels. B uses the remaining phrase without A’s abbreviation expansion. Each prototype kind is an equally averaged, normalized DE/EN vector; nearest kind and top-two cosine margin are reported, not probabilities. Component and spare are overlapping concepts.

Prototypes:
- **assembly:** complete assembly, finished machine, pump unit / Baugruppe komplett, fertige Maschine, Pumpenaggregat
- **component:** single component, housing, seal, impeller / Einzelteil, Gehäuse, Dichtung, Laufrad
- **spare:** spare part or replacement kit / Ersatzteil, Ersatzsatz
- **raw:** raw material, stock material / Rohmaterial, Halbzeug

C_AND requires A and B. C_OR_HIGH uses head threshold minus .10 OR prototype margin plus .05. All four candidates were specified before scores. The protocol is in `../protocol17.json`: five repeats × three source-MATNR grouped folds; macro validation-fold reduction across EN/DE × BOM/spare; one-SE simplification B→A→AND→OR, then conservative constants. Admission across development validation predictions: ≤1% positives capped and mean drop ≤.005 per language, AUC drop ≤.001, ≤2.5% capped per perturbation. No check/exam rows. Admission and selection reuse development folds, so these are selection estimates, not nested unbiased accuracy estimates. Source grouping is conditional on the fixed candidate pool; right-side entities may recur across folds.

10,000 paired source-cluster bootstrap draws give descriptive 95% intervals. Labels/languages of a source remain together. Per-kind AUC compares that negative kind against all 480 positives of its language; shared positives make the rows dependent. Perfect [1,1] empirical bootstrap intervals do not establish perfect population accuracy. Cross-language has 192 positives and no negatives: AUC cannot be estimated.

## Chosen constants and CV reduction

| Candidate | Constants | Macro reduction ± repeat SE | Status |
|---|---|---|---|
| A | {'method': 'A', 'head_threshold': 0.8, 'margin': 1, 'cap': 0.75} | 0.014259 ± 0.000038 | admitted |
| B | no-op | 0 | no beneficial admissible setting |
| C_and | {'method': 'C_and', 'head_threshold': 0.8, 'margin': 0, 'cap': 0.25} | 0.051833 ± 0.000110 | admitted |
| C_or_high | no-op | 0 | no beneficial admissible setting |

## AUC by language

Each language: n=2,208, 480 positives / 1,728 negatives. B* and OR* mean strongest rejected diagnostics.

| Method | EN AUC [95% CI] | DE AUC [95% CI] |
|---|---|---|
| base | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| A | 0.999685 [0.999274, 1.000000] | 0.999893 [0.999639, 1.000000] |
| B* | 0.980093 [0.972728, 0.986713] | 0.981337 [0.974267, 0.987606] |
| C_and | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| C_or_high* | 0.998023 [0.995521, 1.000000] | 0.999435 [0.998198, 1.000000] |

## BOM/spare scores and reductions

| Method | Language/kind | n | Mean score [95% CI] | Mean drop [paired 95% CI] | Capped |
|---|---|---|---|---|---|
| base | EN/bom_parent_component | 192 | 0.700962 [0.689226, 0.712642] | 0.000000 [0.000000, 0.000000] | 0 |
| base | EN/spare_vs_finished | 50 | 0.871639 [0.870987, 0.872280] | 0.000000 [0.000000, 0.000000] | 0 |
| base | DE/bom_parent_component | 192 | 0.740179 [0.729208, 0.751556] | 0.000000 [0.000000, 0.000000] | 0 |
| base | DE/spare_vs_finished | 50 | 0.912779 [0.912164, 0.913359] | 0.000000 [0.000000, 0.000000] | 0 |
| A | EN/bom_parent_component | 192 | 0.680911 [0.672147, 0.689570] | 0.020051 [0.016632, 0.023559] | 74 |
| A | EN/spare_vs_finished | 50 | 0.871639 [0.870987, 0.872280] | 0.000000 [0.000000, 0.000000] | 0 |
| A | DE/bom_parent_component | 192 | 0.703137 [0.697679, 0.708622] | 0.037042 [0.030999, 0.043146] | 74 |
| A | DE/spare_vs_finished | 50 | 0.912779 [0.912164, 0.913359] | 0.000000 [0.000000, 0.000000] | 0 |
| B* | EN/bom_parent_component | 192 | 0.606614 [0.574895, 0.637496] | 0.094348 [0.073310, 0.116032] | 52 |
| B* | EN/spare_vs_finished | 50 | 0.871639 [0.870987, 0.872280] | 0.000000 [0.000000, 0.000000] | 0 |
| B* | DE/bom_parent_component | 192 | 0.626930 [0.593957, 0.658834] | 0.113250 [0.087946, 0.139359] | 52 |
| B* | DE/spare_vs_finished | 50 | 0.912779 [0.912164, 0.913359] | 0.000000 [0.000000, 0.000000] | 0 |
| C_and | EN/bom_parent_component | 192 | 0.606614 [0.574895, 0.637496] | 0.094348 [0.073310, 0.116032] | 52 |
| C_and | EN/spare_vs_finished | 50 | 0.871639 [0.870987, 0.872280] | 0.000000 [0.000000, 0.000000] | 0 |
| C_and | DE/bom_parent_component | 192 | 0.626930 [0.593957, 0.658834] | 0.113250 [0.087946, 0.139359] | 52 |
| C_and | DE/spare_vs_finished | 50 | 0.912779 [0.912164, 0.913359] | 0.000000 [0.000000, 0.000000] | 0 |
| C_or_high* | EN/bom_parent_component | 192 | 0.700962 [0.689226, 0.712642] | 0.000000 [0.000000, 0.000000] | 0 |
| C_or_high* | EN/spare_vs_finished | 50 | 0.871639 [0.870987, 0.872280] | 0.000000 [0.000000, 0.000000] | 0 |
| C_or_high* | DE/bom_parent_component | 192 | 0.479750 [0.442449, 0.517375] | 0.260429 [0.233623, 0.287162] | 118 |
| C_or_high* | DE/spare_vs_finished | 50 | 0.912779 [0.912164, 0.913359] | 0.000000 [0.000000, 0.000000] | 0 |

## AUC by negative kind and language

| Cohort/kind | Base | A | B* | AND | OR* |
|---|---|---|---|---|---|
| EN/bom_parent_component | 1.000000 [1.000000, 1.000000] | 0.998796 [0.997261, 1.000000] | 0.942361 [0.922018, 0.960618] | 1.000000 [1.000000, 1.000000] | 0.993750 [0.985567, 1.000000] |
| EN/different_grade | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| EN/different_pressure | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| EN/different_rubber | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| EN/different_size | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| EN/easy | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 0.972145 [0.961857, 0.981294] | 1.000000 [1.000000, 1.000000] | 0.997349 [0.993921, 1.000000] |
| EN/spare_vs_finished | 1.000000 [1.000000, 1.000000] | 0.993750 [0.985536, 1.000000] | 0.933333 [0.910038, 0.954733] | 1.000000 [1.000000, 1.000000] | 0.993750 [0.985536, 1.000000] |
| DE/bom_parent_component | 1.000000 [1.000000, 1.000000] | 0.999599 [0.998670, 1.000000] | 0.945964 [0.926214, 0.964074] | 1.000000 [1.000000, 1.000000] | 0.998557 [0.995472, 1.000000] |
| DE/different_grade | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| DE/different_pressure | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| DE/different_rubber | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| DE/different_size | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] | 1.000000 [1.000000, 1.000000] |
| DE/easy | 1.000000 [1.000000, 1.000000] | 0.999996 [0.999982, 1.000000] | 0.973886 [0.964074, 0.983011] | 1.000000 [1.000000, 1.000000] | 0.999172 [0.997353, 1.000000] |
| DE/spare_vs_finished | 1.000000 [1.000000, 1.000000] | 0.997917 [0.993590, 1.000000] | 0.937500 [0.915288, 0.957895] | 1.000000 [1.000000, 1.000000] | 0.997917 [0.993590, 1.000000] |

## Duplicate loss (all six perturbations, n=80 each/language)

Entries are capped count / mean score drop. B*/OR* remain rejected.

| Cohort/perturbation | A | B* | AND | OR* |
|---|---|---|---|---|
| EN/duplicate_abbreviation | 1/80 / 0.002890 | 0/80 / 0.000000 | 0/80 / 0.000000 | 1/80 / 0.009140 |
| EN/duplicate_reordered | 2/80 / 0.005051 | 0/80 / 0.000000 | 0/80 / 0.000000 | 2/80 / 0.017551 |
| EN/duplicate_rubber_synonym | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 |
| EN/duplicate_typo | 0/80 / 0.000000 | 32/80 / 0.290039 | 0/80 / 0.000000 | 0/80 / 0.000000 |
| EN/duplicate_unit_spellings | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 |
| EN/duplicate_uppercase | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 |
| DE/duplicate_abbreviation | 0/80 / 0.000000 | 7/80 / 0.062068 | 0/80 / 0.000000 | 0/80 / 0.000000 |
| DE/duplicate_reordered | 1/80 / 0.002625 | 0/80 / 0.000000 | 0/80 / 0.000000 | 1/80 / 0.008875 |
| DE/duplicate_rubber_synonym | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 |
| DE/duplicate_typo | 0/80 / 0.000000 | 23/80 / 0.207449 | 0/80 / 0.000000 | 0/80 / 0.000000 |
| DE/duplicate_unit_spellings | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 |
| DE/duplicate_uppercase | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 | 0/80 / 0.000000 |

Full mean-loss and score intervals are in `results.json` and `rejected-diagnostics.json`. AND loses zero across all 960 same-language positives; A caps four. B* caps 62 positives (typos and abbreviations); OR* caps four. Attribute contradictions remain zero.

## Cross-language (report only)

| Method | Mean score [95% CI] | Mean loss [paired 95% CI] |
|---|---|---|
| base | 0.935573 [0.929954, 0.941430] | 0.000000 [0.000000, 0.000000] |
| A | 0.892260 [0.878491, 0.906154] | 0.043313 [0.033953, 0.052836] |
| B* | 0.935573 [0.929954, 0.941430] | 0.000000 [0.000000, 0.000000] |
| C_and | 0.935573 [0.929954, 0.941430] | 0.000000 [0.000000, 0.000000] |
| C_or_high* | 0.829772 [0.792949, 0.865806] | 0.105801 [0.071760, 0.140049] |

## Fifteen before/after examples, including failures

B*/OR* are rejected settings. Evidence (heads, cosine, kinds, margins) is in `examples.json`.

| Label | A text | B text | Before | A | B* | AND | OR* |
|---|---|---|---|---|---|---|---|
| 0 | Mech seal SILO 40mm PN40 VMQ60 | C-pump VARO DN80 PN40 GGG40 | 0.639793 | 0.639793 | 0.250000 | 0.250000 | 0.639793 |
| 0 | Spare pump mod VARO DN65 PN63 GG25 | C-pump VARO DN65 PN63 GG25 | 0.877244 | 0.877244 | 0.877244 | 0.877244 | 0.877244 |
| 0 | KR-Pumpe VARO DN80 PN40 GGG40 | GLRD SILO 40mm PN40 VMQ60 | 0.719242 | 0.719242 | 0.250000 | 0.250000 | 0.250000 |
| 0 | KR-Pumpe VARO DN125 PN25 GG25 | ERS-Pumpmod VARO DN125 PN25 GG25 | 0.916151 | 0.916151 | 0.916151 | 0.916151 | 0.916151 |
| 1 | Spare pump mod VARO DN50 PN25 GG25 | Spare pump module VARO DN50 PN25 GG25 | 0.981219 | 0.750000 | 0.981219 | 0.981219 | 0.250000 |
| 1 | Ipmell. FERO D112 Z8 GG25 | Impell. FERO D112 Z8 GG25 | 0.985210 | 0.985210 | 0.250000 | 0.985210 | 0.985210 |
| 1 | Fitting BORA DN20 MUFFE GGG40 | DN20 GGG40 MUFFE BORA Fitting | 0.960015 | 0.750000 | 0.960015 | 0.960015 | 0.250000 |
| 1 | Fitting BORA DN32 ELBOW45 1.4571 | Pipe fitting BORA DN32 ELBOW45 1.4571 | 0.940882 | 0.940882 | 0.940882 | 0.940882 | 0.940882 |
| 1 | Valve KARO DN50 PN25 GGG40 | DN50 GGG40 PN25 KARO Valve | 0.952784 | 0.952784 | 0.952784 | 0.952784 | 0.952784 |
| 1 | GLRD SILO 32mm PN40 Viton75 | GLRD SILO 32mm PN40 FKM75 | 0.931786 | 0.931786 | 0.931786 | 0.931786 | 0.931786 |
| 1 | GRLD SILO 35mm PN10 VMQ60 | GLRD SILO 35mm PN10 VMQ60 | 0.989153 | 0.989153 | 0.989153 | 0.989153 | 0.989153 |
| 1 | Gehäuse HERA DN125 PN40 GG25 Stk | Gehäuse HERA DN125 PN40 GG25 | 0.966223 | 0.966223 | 0.966223 | 0.966223 | 0.966223 |
| 1 | Valve KARO DN20 PN25 GGG40 | VALVE KARO DN20 PN25 GGG40 | 0.995180 | 0.995180 | 0.995180 | 0.995180 | 0.995180 |
| 1 | Impell. FERO D100 Z9 1.4301 | Laufrad FERO D100 Z9 1.4301 | 0.894960 | 0.750000 | 0.894960 | 0.894960 | 0.250000 |
| 0 | GLRD SILO 45mm PN10 NBR90 | GLRD SILO 45mm PN10 FKM75 | 0.000000 | 0.000000 | 0.000000 | 0.000000 | 0.000000 |

## Reserved synthetic generalisation probes

Authored before scoring, encoded only after `selection-freeze.json` was written; its SHA256 is recorded in `probes.json`. Wechselkassette, Austauschpatrone and bundle do not occur in the development texts, head lexicon or prototypes. Baugruppe would not be an honest unseen word because it is a requested prototype. These are self-authored diagnostics, not independent blind evidence or words unseen by pretrained Granite. No rule changed after the probe outcomes.

All three uppercase/reordered positive probes are preserved. **All three assembly-versus-new-spare negatives are missed by the selected AND rule**, because A abstains. Granite B assigns the novel words to spare with margins .0855–.1199, versus assembly for the full pumps; B therefore shows useful semantic generalisation, but its development false positives prevent enabling it alone. These probes test conflict activation, not fresh full C/JW/ME scores.

| Label | A | B | AND conflict | Prototype kinds |
|---|---|---|---|---|
| 1 | Wechselkassette DN40 PN16 | WECHSELKASSETTE PN16 DN40 | False | spare / spare |
| 1 | Austauschpatrone DN40 PN16 | AUSTAUSCHPATRONE PN16 DN40 | False | spare / spare |
| 1 | Service bundle DN40 PN16 | SERVICE BUNDLE PN16 DN40 | False | spare / spare |
| 0 | Kreiselpumpe komplett DN40 PN16 | Wechselkassette DN40 PN16 | False | assembly / spare |
| 0 | Kreiselpumpe komplett DN40 PN16 | Austauschpatrone DN40 PN16 | False | assembly / spare |
| 0 | Complete pump DN40 PN16 | Service bundle DN40 PN16 | False | assembly / spare |

## Decisions and limits

- Adopted: conservative address evidence veto from task16; preserve units/sub-building evidence, country hints, and no conflict from a missing unit. Strict-invalid phones remain invalid. Fixture repairs and 46 EN vendor positives are pending lane E; no unannounced replacement data was assumed.
- Recommend AND only as an explicitly limited BOM safeguard; keep spare detection unresolved. Alternative: retain the attribute-only baseline until broader component/spare development data are available. Do not enable prototype-only or OR.
- Owner decision: whether the limited safeguard is useful enough to freeze. Recommendation: retain it as the leading development candidate, request broader unknown-head and complete-versus-spare positives/negatives before freezing a general product-kind rule. A zero prototype margin is not defensible as standalone confidence.
- Proposed AUC/attribute floors from task16 stay proposals and unchanged. No BOM/spare or novel-word floor is justified by these data; do not lower an exam floor to accommodate these failures.
- No product code, learned weights, new model, commits, uploads or throughput claims. Reproduction: run `run17.py`, then `rejected17.py`, then `report17.py` in the pinned uv export environment with all thread limits set to 8. The local selection artifact precedes probes; it is not an owner gate-freeze commit.
