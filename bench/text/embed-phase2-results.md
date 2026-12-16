> The validation section below preserves the earlier checkpoint. Gates were subsequently committed in `9ad716c`; the authorized one-shot heldout2 verdict and current benchmark decision are appended below.

# E5 phase 2 — validation only

Runtime delta: `d24f029..521fd6a` (PR #159) applied onto `45bc608`, without commits.
No heldout or heldout2 rows were opened or scored. Small floors remain unchanged from commit 9ad716c. The optional model was retired by owner decision; its heldout2 evidence below is historical only.

| Model / backend | Materials R@1 | R@10 | R@50 | Cross-language R@10 | Vendor R@1 | GLEIF AUC | Minimum cosine vs ST | Floors |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| small / f32 | 0.4301 | 0.7133 | 1.0000 | 0.2375 | 1.0000 | 0.7088 | 1.000000000000 | pass |
| small / q8 | 0.4301 | 0.7133 | 1.0000 | 0.2375 | 1.0000 | 0.7092 | 0.999997135912 | pass |
| small / st | 0.4301 | 0.7133 | 1.0000 | 0.2375 | 1.0000 | 0.7088 | 1.000000000000 | pass |

All small-model cohort metrics are retained in `embed-small-validation-phase2.json`; the table shows aggregate
and cross-language results. No held-out table is produced in this phase.

Q8 meets the validation floors, per-cohort recall@10 degradation limit (0.005), and cosine
threshold (0.995). It is not registered or approved for shipping before the remaining gates.

## Artifact sizes

| Model | fp32 weights (bytes) | q8 vocab candidate (bytes) |
|---|---:|---:|
| small | 470069288 | 188027552 |

The committed small token/vector goldens occupy 442842 bytes (<1 MB).

## Throughput and RSS

Status: **skipped**. Host not quiet: another unittest process consumes about 15 CPU cores; concurrent builds were also observed during validation.
Host load (1/5/15 minutes): [34.40771484375, 31.44189453125, 23.06591796875].
No throughput or benchmark RSS claim is made for a contended host. The runnable harness compares
singleton/bucketed execution at 4/16 requested threads and records peak RSS per process.

## Remaining work

- Heldout2 evaluation is complete; do not repeat it or tune floors.
- Run the quiet-host benchmark; requesting 16 threads currently uses at most eight pool threads.
- Publish a verified model mirror only after separate authorization. Until then use an explicit local mirror.
- Embedding resources now share a process-wide cache; output caching is not implemented.
- Repeat numerical gates on other supported platforms before release.
## Heldout2 — single final evaluation

The optional base-model results below are **historical only**. That model has been removed from the registry, export sources and tests.


Frozen gates: `9ad716c`; fixture origin/main: `64c3a0b3b003609dbd505ab43427c9e266399b7a`.
Each model/backend ran once. No floors, feature definitions or model settings were tuned.
HF is the same Sentence Transformers fp32 eager reference used for validation.

| Model | Backend | Materials R@1 | R@10 | R@50 | Vendor R@1 | GLEIF AUC | Verdict |
|---|---|---:|---:|---:|---:|---:|---|
| base | f32 | 0.450000 | 0.779630 | 1.000000 | 1.000000 | 0.671111 | FAIL |
| base | hf | 0.450000 | 0.779630 | 1.000000 | 1.000000 | 0.671111 | FAIL |
| base | q8 | 0.450000 | 0.779630 | 1.000000 | 1.000000 | 0.671306 | FAIL |
| small | f32 | 0.477778 | 0.729630 | 0.996296 | 1.000000 | 0.750976 | FAIL |
| small | hf | 0.477778 | 0.729630 | 0.996296 | 1.000000 | 0.750976 | FAIL |
| small | q8 | 0.477778 | 0.729630 | 0.996296 | 1.000000 | 0.750911 | FAIL |

### base: every frozen floor

| Metric | Floor | HF | fp32 | q8 | HF also fails? |
|---|---:|---|---|---|---|
| gleif.all.auc | 0.69 | 0.671111 FAIL | 0.671111 FAIL | 0.671306 FAIL | yes |
| gleif.other_alias.auc | 0.8 | 0.842603 PASS | 0.842603 PASS | 0.842603 PASS | no |
| gleif.rename.auc | 0.67 | 0.618761 FAIL | 0.618761 FAIL | 0.619015 FAIL | yes |
| materials.DE.recall_at_1 | 0.48 | 0.421429 FAIL | 0.421429 FAIL | 0.421429 FAIL | yes |
| materials.DE.recall_at_10 | 0.76 | 0.746429 FAIL | 0.746429 FAIL | 0.746429 FAIL | yes |
| materials.DE.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| materials.DE_to_EN.recall_at_1 | 0.12 | 0.087912 FAIL | 0.087912 FAIL | 0.087912 FAIL | yes |
| materials.DE_to_EN.recall_at_10 | 0.3 | 0.329670 PASS | 0.329670 PASS | 0.329670 PASS | no |
| materials.DE_to_EN.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| materials.EN.recall_at_1 | 0.49 | 0.480769 FAIL | 0.480769 FAIL | 0.480769 FAIL | yes |
| materials.EN.recall_at_10 | 0.85 | 0.815385 FAIL | 0.815385 FAIL | 0.815385 FAIL | yes |
| materials.EN.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| materials.EN_to_DE.recall_at_1 | 0.11 | 0.183099 PASS | 0.183099 PASS | 0.183099 PASS | no |
| materials.EN_to_DE.recall_at_10 | 0.48 | 0.436620 FAIL | 0.436620 FAIL | 0.436620 FAIL | yes |
| materials.EN_to_DE.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| materials.all.recall_at_1 | 0.48 | 0.450000 FAIL | 0.450000 FAIL | 0.450000 FAIL | yes |
| materials.all.recall_at_10 | 0.8 | 0.779630 FAIL | 0.779630 FAIL | 0.779630 FAIL | yes |
| materials.all.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| materials.cross_language.recall_at_1 | 0.11 | 0.129630 PASS | 0.129630 PASS | 0.129630 PASS | no |
| materials.cross_language.recall_at_10 | 0.36 | 0.376543 PASS | 0.376543 PASS | 0.376543 PASS | no |
| materials.cross_language.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.DE.recall_at_1 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.DE.recall_at_10 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.DE.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.EN.recall_at_1 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.EN.recall_at_10 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.EN.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.all.recall_at_1 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.all.recall_at_10 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.all.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.other.recall_at_1 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.other.recall_at_10 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.other.recall_at_50 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |

Minimum cosine fp32/HF: 0.999999999995; q8/HF: 0.999995700814; q8/fp32: 0.999995700467.
Maximum per-cohort q8 recall@10 drop versus fp32: 0.000000.
Q8 shipping verdict: **not eligible: one or more frozen gates failed**.

### small: every frozen floor

| Metric | Floor | HF | fp32 | q8 | HF also fails? |
|---|---:|---|---|---|---|
| gleif.all.auc | 0.68 | 0.750976 PASS | 0.750976 PASS | 0.750911 PASS | no |
| gleif.other_alias.auc | 0.86 | 0.987764 PASS | 0.987764 PASS | 0.987764 PASS | no |
| gleif.rename.auc | 0.66 | 0.678693 PASS | 0.678693 PASS | 0.678608 PASS | no |
| materials.DE.recall_at_1 | 0.36 | 0.417857 PASS | 0.417857 PASS | 0.417857 PASS | no |
| materials.DE.recall_at_10 | 0.64 | 0.675000 PASS | 0.675000 PASS | 0.675000 PASS | no |
| materials.DE_to_EN.recall_at_1 | 0.12 | 0.087912 FAIL | 0.087912 FAIL | 0.087912 FAIL | yes |
| materials.DE_to_EN.recall_at_10 | 0.28 | 0.263736 FAIL | 0.263736 FAIL | 0.263736 FAIL | yes |
| materials.EN.recall_at_1 | 0.47 | 0.542308 PASS | 0.542308 PASS | 0.542308 PASS | no |
| materials.EN.recall_at_10 | 0.76 | 0.788462 PASS | 0.788462 PASS | 0.788462 PASS | no |
| materials.EN_to_DE.recall_at_1 | 0 | 0.112676 PASS | 0.112676 PASS | 0.112676 PASS | no |
| materials.EN_to_DE.recall_at_10 | 0.11 | 0.352113 PASS | 0.352113 PASS | 0.352113 PASS | no |
| materials.all.recall_at_1 | 0.41 | 0.477778 PASS | 0.477778 PASS | 0.477778 PASS | no |
| materials.all.recall_at_10 | 0.69 | 0.729630 PASS | 0.729630 PASS | 0.729630 PASS | no |
| materials.cross_language.recall_at_1 | 0.06 | 0.098765 PASS | 0.098765 PASS | 0.098765 PASS | no |
| materials.cross_language.recall_at_10 | 0.21 | 0.302469 PASS | 0.302469 PASS | 0.302469 PASS | no |
| vendors.DE.recall_at_1 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.DE.recall_at_10 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.EN.recall_at_1 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.EN.recall_at_10 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.all.recall_at_1 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.all.recall_at_10 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.other.recall_at_1 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |
| vendors.other.recall_at_10 | 0.98 | 1.000000 PASS | 1.000000 PASS | 1.000000 PASS | no |

Minimum cosine fp32/HF: 1.000000000000; q8/HF: 0.999997763713; q8/fp32: 0.999997764019.
Maximum per-cohort q8 recall@10 drop versus fp32: 0.000000.
Q8 shipping verdict: **not eligible: one or more frozen gates failed**.

### Input SHA-256

| File | SHA-256 | Used for embedding metrics? |
|---|---|---|
| gleif_de_pairs_heldout2.csv | `29aa59cc4d2bc69bb7f5ed1cd41608d90457060ec24a7910f9f9b15ed521b4ec` | yes |
| gleif_de_sample_heldout2.csv | `d62944a1e20c17992312756ec7bde8e32701dc1806921ba396a19a7fe04c073f` | no; provenance hash only |
| materials_cases_heldout2.csv | `a552188ee26e85378e87a84fcd79562bbd0210639de9fc0883e8f8d9426da599` | no; provenance hash only |
| materials_catalogue.csv | `fb6f40244ef24dcddaab2247d6ae9074443ea2705648aa4c95c46bd486905722` | yes |
| materials_messy_heldout2.csv | `1043e5c80478666e29d57ed6cbddfbae3217eae55e055598517c16c0c879fe45` | yes |
| order_notes_heldout2.jsonl | `507788114bba004bd9110de8363fbbbd8e4b2a5e3494a4d9b11fa68e1b2866e1` | no; provenance hash only |
| order_notes_heldout2_windows.jsonl | `965fe717b0e6e3854816500e3e29ce27b9d2f15156a995164d697659849fd724` | no; provenance hash only |
| vendors_heldout2.csv | `5b7bfd17541a02684b535d7a463f7a9f911171ac09ef5f58ccdb54fe957e1b90` | yes |
| vendors_heldout2_hard_negatives.csv | `14c3dd8243dde3c8005bb82ebd1727161230061c3fe74198368ef3ee04cb1237` | no; provenance hash only |
| vendors_heldout2_truth.csv | `a995ccd24bfc4d6f80c272cfacbd62c1fe9cb74ce28c9baeb490d069a705b150` | yes |

### Post-evaluation throughput

small: **skipped**; host load (1/5/15 minutes): [4.3056640625, 5.65576171875, 5.06787109375]. Host load exceeds quiet threshold (1-minute load < 4 required)
base: **skipped**; host load (1/5/15 minutes): [4.3056640625, 5.65576171875, 5.06787109375]. Host load exceeds quiet threshold (1-minute load < 4 required)
