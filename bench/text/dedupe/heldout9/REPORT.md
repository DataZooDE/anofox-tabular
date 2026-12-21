# Blind heldout9 Confirmation Report (`text_dedupe_clusters`)

Single blind confirmation evaluation on `test/data/text/dedupe_heldout9/`
against the frozen artifacts at commit
`61d4ed1fbb9a142b43bae491de8b78b9a5127379` (Section 10 of
`docs/dev/text-dedupe-design.md`).

- **Configuration**: Frozen defaults (omitted `block_k`, `threshold`, `retrieval`
  → `block_k = 20`, `threshold = 0.93`, `retrieval = 'auto'`, `output := 'clusters'`)
- **Floors**: `pair_precision_min >= 0.95`, `pair_recall_min >= 0.85` (overall,
  separately EN and DE, and every core cohort unit)
- **Run Policy**: Run **once** with `DATAZOO_DISABLE_TELEMETRY=1` and
  `SET anofox_tab_text_auto_download=false;`; no retuning or repeat run performed
- **Verdict**: **FAIL** (fails overall, EN, DE, `customers_DE`, `materials_EN`,
  and `materials_DE`; `customers_EN`, `vendors_EN`, and `vendors_DE` pass all floors)

## Disjointness & Structural Audit Summary

Audited `test/data/text/dedupe_heldout9/` (`4,980` rows total: `4,140` core,
`840` report-only) via `tools/text_fixtures/heldout9/audit.py` against `187`
prior split files (`dev`, `dev_v3`, `heldout2`–`heldout8`, `dedupe_dev`,
`tools/text_fixtures/vocab`, `tools/text_fixtures/sources`) with **no extension
scores**:

- **Overlaps**: **0** across all 20 audited buckets (`entity_source_ids`,
  `person_names`, `first_last_tokens`, `emails`, `phones`, `vats`, `ibans`,
  `address_identities`, `cities`, `postal_codes`, `street_roots`,
  `company_names`, `company_roots`, `company_root_prefix_suffix`,
  `material_ids`, `material_families`, `material_series`,
  `normalized_surfaces`, `template_fingerprints`, `seeds`).
- **Core cohort structure**: All 6 cohorts (`customers_EN`, `customers_DE`,
  `vendors_EN`, `vendors_DE`, `materials_EN`, `materials_DE`) have `280`
  entities / `690` rows (`100×1`, `80×2`, `60×3`, `30×5`, `10×10`), `55/180`
  (`30.6% >= 25%`) staged chain-shaped non-singleton entities, and `36` (`>= 30`)
  hard-negative entity neighbourhoods (`72` entities) per cohort.
- **Report-only structure**: `30` mixed-language entities of size `4` (`120` rows),
  `10` `stress60` groups (`600` rows), and `60` control pairs (`120` rows)
  including all-NULL blocks (`28` rows).
- **Determinism & damage tests**: Two regenerations byte-identical; identity
  leakage, truth contradiction, and checksum tamper probes all fail as expected.

## Core Confirmation Results

Scored over final cluster membership using `bench/text/dedupe/reference.py::pair_counts`
(after prefiltering `report_only = 'false'` per cohort and language):

| Scope | TP | FP | FN | Precision | Recall | 95% Bootstrap CI (P / R) | Floor Status |
|---|---:|---:|---:|---:|---:|---|---|
| **Overall** | 5,571 | 2,427 | 489 | **0.6965** | **0.9193** | [0.7655, 0.9170] / [0.8967, 0.9550] | **FAIL** (P < 0.95) |
| **EN** | 2,883 | 1,310 | 147 | **0.6876** | **0.9515** | [0.7249, 0.9330] / [0.9227, 0.9806] | **FAIL** (P < 0.95) |
| **DE** | 2,688 | 1,117 | 342 | **0.7064** | **0.8871** | [0.7380, 0.9410] / [0.8398, 0.9432] | **FAIL** (P < 0.95) |
| `customers_EN` | 914 | 0 | 96 | 1.0000 | 0.9050 | — | PASS |
| `customers_DE` | 696 | 0 | 314 | 1.0000 | **0.6891** | — | **FAIL** (R < 0.85) |
| `vendors_EN` | 959 | 0 | 51 | 1.0000 | 0.9495 | — | PASS |
| `vendors_DE` | 982 | 0 | 28 | 1.0000 | 0.9723 | — | PASS |
| `materials_EN` | 1,010 | 1,310 | 0 | **0.4353** | 1.0000 | — | **FAIL** (P < 0.95) |
| `materials_DE` | 1,010 | 1,117 | 0 | **0.4748** | 1.0000 | — | **FAIL** (P < 0.95) |

### Failure Modes Observed

1. **`materials_EN` (`P = 0.4353`) & `materials_DE` (`P = 0.4748`)**:
   Entities sharing the same `family` and `series` (e.g. `Check Valve` / `VORTA-02`
   or `Frequency Inverter` / `VORTA-11`) but differing in technical dimensions
   and attributes (`DN`, `PN`, `L`, grade, seal, voltage) merged into large
   false-positive components (up to 34–35 rows) at the frozen threshold `0.93`.
   Notably, `hardneg_series_sibling` (`P = 1.0000`) and
   `hardneg_spare_vs_finished` (`P = 1.0000`) remained clean, whereas
   within-series dimension/attribute differences merged (`hardneg_dimension_diff`
   precision `0.6774` EN / `0.9524` DE, plus cross-cluster merges across ordinary
   and chain entities sharing `family` and `series`).
2. **`customers_DE` (`P = 1.0000`, `R = 0.6891`)**:
   `102` of `180` non-singleton entities failed to merge (`314` FN), accompanied
   by `2,634` abstained candidate pairs in the extension trace (`abstained=2634`,
   whereas all other 5 core executions had `abstained=0`), splitting even
   uppercase/identical-IBAN/identical-email pairs across `AT`, `CH`, and `DE`.

## Separate Report-Only Results

Prefiltered out of core clustering and executed in isolated populations:

| Execution Unit | Rows | TP | FP | FN | Precision | Recall | Notes |
|---|---:|---:|---:|---:|---:|---:|---|
| `customers_mixed_report` | 40 | 9 | 0 | 51 | 1.0000 | 0.1500 | Same-EN R=0.90, Same-DE R=0.00, Cross-lang R=0.00 |
| `vendors_mixed_report` | 40 | 10 | 0 | 50 | 1.0000 | 0.1667 | Same-DE R=1.00, Same-EN R=0.00, Cross-lang R=0.00 |
| `materials_mixed_report` | 40 | 20 | 0 | 40 | 1.0000 | 0.3333 | Same-EN R=1.00, Same-DE R=1.00, Cross-lang R=0.00 (`block_by=['language']`) |
| `customers_EN_stress60_report` | 120 | 3,540 | 0 | 0 | 1.0000 | 1.0000 | 2×60 groups fully recovered at `block_k=20` |
| `customers_DE_stress60_report` | 120 | 3,540 | 0 | 0 | 1.0000 | 1.0000 | 2×60 groups fully recovered at `block_k=20` |
| `vendors_EN_stress60_report` | 120 | 3,481 | 0 | 59 | 1.0000 | 0.9833 | 1 row dropped out of 120 |
| `vendors_DE_stress60_report` | 120 | 3,540 | 0 | 0 | 1.0000 | 1.0000 | 2×60 groups fully recovered |
| `materials_EN_stress60_report` | 60 | 1,770 | 0 | 0 | 1.0000 | 1.0000 | 1×60 group fully recovered |
| `materials_DE_stress60_report` | 60 | 1,770 | 0 | 0 | 1.0000 | 1.0000 | 1×60 group fully recovered |
| `customers_EN_controls_report` | 48 | 8 | 0 | 16 | 1.0000 | 0.3333 | `ctl_null_fields` R=1.00, `ctl_all_null_block` R=1.00; changed/invalid/kind/blocking_loss R=0.00 |
| `customers_DE_controls_report` | 48 | 5 | 0 | 19 | 1.0000 | 0.2083 | `ctl_null_fields` R=1.00, `ctl_all_null_block` R=0.25; changed/invalid/kind/blocking_loss R=0.00 |
| `vendors_EN_controls_report` | 6 | 1 | 0 | 2 | 1.0000 | 0.3333 | `ctl_all_null_block` R=1.00, `ctl_blocking_loss` R=0.00 |
| `vendors_DE_controls_report` | 6 | 2 | 0 | 1 | 1.0000 | 0.6667 | `ctl_all_null_block` R=1.00, `ctl_blocking_loss` R=0.00 |
| `materials_EN_controls_report` | 6 | 2 | 0 | 1 | 1.0000 | 0.6667 | `ctl_all_null_block` R=1.00, `ctl_null_fields` R=0.00 |
| `materials_DE_controls_report` | 6 | 1 | 0 | 2 | 1.0000 | 0.3333 | `ctl_all_null_block` R=1.00, `ctl_null_fields` R=0.00 |
| `customers_all_null_block_report` | 16 | 5 | 0 | 3 | 1.0000 | 0.6250 | Pure all-NULL `country` block (5/8 pairs recovered) |
| `vendors_all_null_block_report` | 6 | 3 | 0 | 0 | 1.0000 | 1.0000 | Pure all-NULL `country` block (3/3 pairs recovered) |
| `materials_all_null_block_report` | 6 | 3 | 0 | 0 | 1.0000 | 1.0000 | Pure all-NULL `language` block (3/3 pairs recovered) |

## Artifacts

- `bench/text/dedupe/heldout9/results.json`
- `bench/text/dedupe/heldout9/disjointness_audit.json`
- `bench/text/dedupe/heldout9/runs/<unit>/{clusters.csv,run.sql,run.log,meta.json}`
- `bench/text/gates.json` (`text_dedupe.heldout9_confirmation`)

## Post-fix verification (non-blind)

The historical blind confirmation verdict above remains **FAIL** for commit
`61d4ed1fbb9a142b43bae491de8b78b9a5127379`. After diagnosing the two failure
modes and applying targeted rule fixes (delimited material spec extraction,
`voltage` attribute conflict detection, expanded elastomer aliases, per-field
invalid-`vat` pass-through matching `phone`, and case-folded exact equality
for `person_name`/`address`), re-running the exact 6 core `run.sql` queries on
`test/data/text/dedupe_heldout9/` with `bench/text/dedupe/reference.py::pair_counts`
produced:

| Scope (post-fix, non-blind) | TP | FP | FN | Precision | Recall | Abstained (sum) | Floor Status |
|---|---:|---:|---:|---:|---:|---:|---|
| **Overall** | 5,972 | 0 | 88 | **1.0000** | **0.9855** | 0 | PASS |
| **EN** | 2,970 | 0 | 60 | **1.0000** | **0.9802** | 0 | PASS |
| **DE** | 3,002 | 0 | 28 | **1.0000** | **0.9908** | 0 | PASS |
| `customers_EN` | 1,001 | 0 | 9 | 1.0000 | 0.9911 | 0 | PASS |
| `customers_DE` | 1,010 | 0 | 0 | 1.0000 | 1.0000 | 0 | PASS |
| `vendors_EN` | 959 | 0 | 51 | 1.0000 | 0.9495 | 0 | PASS |
| `vendors_DE` | 982 | 0 | 28 | 1.0000 | 0.9723 | 0 | PASS |
| `materials_EN` | 1,010 | 0 | 0 | 1.0000 | 1.0000 | 0 | PASS |
| `materials_DE` | 1,010 | 0 | 0 | 1.0000 | 1.0000 | 0 | PASS |

All 13 SHA-256 golden hashes in `test/sql/anofox_text_match_records_golden.test`
remain unchanged. This re-run is post-fix regression verification (not a new
blind confirmation).
