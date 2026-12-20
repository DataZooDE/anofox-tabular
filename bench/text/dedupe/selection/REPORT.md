# Threshold and block_k selection report (spent data)

Selection on rebuilt heldout7 (`123baaa`), historical single confirmation on
rebuilt heldout8 (`89ac2d3`), development on dev v3 (`0ee60b3`) + heldout6
(`44c24e0`). No heldout9 file was read, designed for or generated. Floors: pair
precision ≥ 0.95 and recall ≥ 0.85 over final cluster membership, overall, in EN
and DE, and (under Selection v2) in every core cohort unit.

## Verdict

- **Selection v1 (`block_k = 50, threshold = 0.89`)**: passed heldout7 overall/EN/DE
  but **FAILED** the single confirmation on heldout8 (materials precision
  0.6989 EN / 0.7237 DE).
- **Selection v2 (`block_k = 20, threshold = 0.93`)**: applied to the **spent
  `select` (`heldout7`) grid only** (`heldout8` remained untouched by selection
  and was not used for tuning). 12 of 204 configurations pass all floors
  including every core cohort unit. Selection v2 chooses **`block_k = 20,
  threshold = 0.93`** (`worst_floor_margin = 0.294336`, within the `0.001` band
  of `k = 50, t = 0.93` at `0.294773`). **Frozen defaults**: `block_k = 20`,
  `threshold = 0.93`, `retrieval = 'auto'`, `ann_block_threshold = 2048`.

## Selection v2 (`select` / heldout7)

Six core executions (customers/vendors/materials × EN/DE; 1,138 / 1,111 /
858 / 1,064 / 669 / 666 rows), one `pairs` run per `block_k` with threshold 0.0,
offline sweep 0.50–1.00 in 0.01 steps (204 grid points), edge rule
`record_status = 'ok' AND record_score >= t AND veto_reason IS NULL`,
union-find, `cluster_id` = smallest binary ID.

Selection v2 enforces `P >= 0.95` and `R >= 0.85` across `overall`, `EN`, `DE`,
and every core cohort unit (`per_unit`), and maximizes the normalized
worst-floor margin `min((P - 0.95)/0.05, (R - 0.85)/0.15)` across all checked
slices, with a `0.001` margin band favoring smaller `block_k`, then higher
margin, then higher `threshold`.

12 configurations pass all floors (at `k ∈ {20, 50}` and `t ∈ [0.90, 0.95]`).
The Selection v1 point `(50, 0.89)` is rejected under Selection v2 because
`materials_DE` falls below the 0.95 precision floor (`0.892`). Top Selection v2
candidates:

| k | t | Margin | Precision | Recall | EN P / R | DE P / R |
|---|---|---:|---:|---:|---|---|
| 50 | 0.93 | 0.294773 | 0.9785 | 0.9703 | 0.9898 / 0.9806 | 0.9699 / 0.9625 |
| **20** | **0.93** | **0.294336** | **0.9785** | **0.9702** | **0.9898 / 0.9806** | **0.9699 / 0.9623** |
| 50 | 0.94 | 0.291485 | 0.9784 | 0.9658 | 0.9898 / 0.9758 | 0.9698 / 0.9583 |
| 20 | 0.94 | 0.291045 | 0.9784 | 0.9657 | 0.9898 / 0.9758 | 0.9698 / 0.9581 |
| 20 | 0.92 | 0.218130 | 0.9740 | 0.9731 | 0.9822 / 0.9820 | 0.9678 / 0.9663 |
| 20 | 0.90 | 0.109859 | 0.9680 | 0.9877 | 0.9764 / 0.9896 | 0.9617 / 0.9862 |

At the chosen point **`(block_k = 20, threshold = 0.93)`**:
- Overall: `TP = 13,377`, `FP = 294`, `FN = 411`, precision `0.9785`, recall `0.9702`
- EN: `TP = 5,828`, `FP = 60`, `FN = 115`, precision `0.9898`, recall `0.9806`
- DE: `TP = 7,549`, `FP = 234`, `FN = 296`, precision `0.9699`, recall `0.9623`
- Pooled entity-bootstrap 95% intervals (1,000 replicates, 1,818 entities):
  overall P `[0.972, 1.000]` / R `[0.943, 0.991]`;
  EN P `[0.979, 1.000]` / R `[0.959, 0.995]`;
  DE P `[0.958, 1.000]` / R `[0.930, 0.992]`.

Per-cohort results at `(block_k = 20, threshold = 0.93)`:

| Cohort | TP | FP | FN | Precision | Recall | Bootstrap P 95% |
|---|---:|---:|---:|---:|---:|---|
| customers EN | 1,840 | 0 | 42 | 1.0000 | 0.9777 | [1.000, 1.000] |
| customers DE | 3,378 | 120 | 38 | 0.9657 | 0.9889 | [0.935, 1.000] |
| vendors EN | 2,956 | 60 | 73 | 0.9801 | 0.9759 | [0.961, 1.000] |
| vendors DE | 3,117 | 114 | 258 | 0.9647 | 0.9236 | [0.940, 1.000] |
| materials EN | 1,032 | 0 | 0 | 1.0000 | 1.0000 | [1.000, 1.000] |
| materials DE | 1,054 | 0 | 0 | 1.0000 | 1.0000 | [1.000, 1.000] |

Report-only executions (mixed-language materials, NULL/invalid/changed-contact/KIND
controls, NULL and inconsistent block keys) are not gated; their counts are in
`select_grid.json`.

### Parity checks

- Offline clusters equal the SQL `clusters` output (`parity.py`) at `k = 20` for
  `select_customers_EN` (`0.80, 0.93`; 1,138 rows), `select_materials_DE`
  (`0.89, 0.93`; 666 rows), and `select_vendors_DE` (`0.89, 0.93`; 1,064 rows);
  see the `parity.json` files under `runs/`.
- Explicit ANN retrieval parity on `select` core units (`k = 20, t = 0.93`):
  running all 6 core units with `retrieval := 'duckir'` and `retrieval := 'vss'`
  reproduces the exact same `TP / FP / FN` and `P / R` across overall, EN, DE,
  and all six core cohorts as `exact` (`overall 0.9785 / 0.9702`).

## Historical Selection v1 confirmation (heldout8, run once)

Preserved from the Selection v1 confirmation (`block_k = 50, threshold = 0.89`),
which failed on `materials`:

| Cohort | Precision | Recall | Bootstrap P 95% |
|---|---:|---:|---|
| customers EN | 0.9646 | 0.9825 | [0.946, 1.0] |
| customers DE | 0.9820 | 0.9919 | [0.967, 1.0] |
| vendors EN | 0.9810 | 0.9929 | [0.964, 1.0] |
| vendors DE | 0.9826 | 0.9918 | [0.970, 1.0] |
| materials EN | **0.6989** | 1.0000 | [0.718, 0.948] |
| materials DE | **0.7237** | 1.0000 | [0.749, 0.950] |
| overall | **0.9304** | 0.9919 | |
| EN | **0.9239** | 0.9905 | |
| DE | **0.9352** | 0.9930 | |

heldout8 was not used for Selection v2 tuning. Under Selection v2, raising the
threshold to `0.93` with `block_k = 20` eliminates the `0.89`–`0.91` false-positive
merges on `heldout7` materials (`materials_EN` and `materials_DE` both reach
`1.0000 / 1.0000`) while preserving healthy recall and worst-floor margin across
every core cohort.

## Reproduction

See `README.md` in this directory. Runs, pairs, SQL, logs and metadata are in
`runs/<unit>/k<k>/`; `select_grid.json`, `confirm_grid.json`, and `dev_grid.json`
hold the grid, slices and bootstrap intervals; `bench/text/gates.json`
(`text_dedupe`) pins the frozen parameters, data, model, source and metric hashes.
