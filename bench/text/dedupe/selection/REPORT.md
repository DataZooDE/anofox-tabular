# Threshold and block_k selection report (spent data)

Selection on rebuilt heldout7 (`123baaa`), one confirmation on rebuilt heldout8
(`89ac2d3`), development on dev v3 (`0ee60b3`) + heldout6 (`44c24e0`). No
heldout9 file was read, designed for or generated. Floors: pair precision
≥ 0.95 and recall ≥ 0.85 over final cluster membership, overall and in EN and DE.

## Verdict

**The selected configuration (block_k = 50, threshold = 0.89) passed selection
but FAILED the single confirmation on heldout8. Nothing is frozen.** The NULL
threshold keeps raising `threshold default not frozen yet`; `block_k` stays at
its pre-freeze default of 10. heldout8 was not used for tuning and must not be.

## Selection (heldout7)

Six core executions (customers/vendors/materials × EN/DE; 1,138 / 1,111 /
858 / 1,064 / 669 / 666 rows), one `pairs` run per block_k with threshold 0.0,
offline sweep 0.50–1.00 in 0.01 steps (204 grid points), edge rule
`record_status = 'ok' AND record_score >= t AND veto_reason IS NULL`,
union-find, `cluster_id` = smallest binary ID. Offline clusters equal the SQL
`clusters` output on `select_customers_EN` (k=10; t=0.80, 0.95; 1,138 rows) and
`select_materials_DE` (k=50; t=0.89, 0.95; 666 rows); see the `parity.json`
files under `runs/`.

24 configurations pass all floors. The rule (maximize minimum language recall,
then precision, then smaller k, then higher threshold) selects:

| k | t | Precision | Recall | EN P / R | DE P / R |
|---|---|---:|---:|---|---|
| 50 | 0.89 | 0.9573 | 0.9940 | 0.9663 / 0.9939 | 0.9506 / 0.9940 |
| 50 | 0.90 | 0.9675 | 0.9919 | 0.9764 / 0.9896 | 0.9608 / 0.9938 |
| 20 | 0.89 | 0.9589 | 0.9897 | 0.9663 / 0.9939 | 0.9533 / 0.9865 |
| 10 | 0.93 | 0.9803 | 0.9164 | 0.9898 / 0.9806 | 0.9723 / 0.8678 |

The selected point's DE precision (0.9506) is only 0.0006 above the floor, and
its entity-bootstrap 95% interval is [0.947, 0.984] (1,000 replicates, 1,818
entities pooled over the six executions; overall precision [0.962, 0.994],
overall recall [0.987, 0.998]). Selection therefore already signalled a thin
margin. k=10 cannot reach the recall floor in DE (0.868 at best); k≥20 is needed
for the 60-row stress groups and chains, which reach recall 1.0 at k=50.

Per-slice precision at the selected point: customers EN 0.959 / DE 0.956,
vendors EN 0.980 / DE 0.965, materials EN 0.940 / DE 0.892. False merges
concentrate in `family_members` (same surname and address, different first
names; precision 0.61–0.73) and in material siblings that differ in one
attribute. Report-only executions (mixed-language materials, NULL/invalid/
changed-contact/KIND controls, NULL and inconsistent block keys) are not gated;
their counts are in `select_grid.json`.

## Development evidence (dev v3 + heldout6, k=50, t=0.89)

Not a gate: the development partition evaluated at the selected configuration
gives precision 0.963 / recall 0.989 (EN 0.957 / 0.994, DE 0.973 / 0.983).
Materials score 0.931–0.975 here because the dev v3 and heldout6 surfaces keep
the series token, which isolates the heldout8 surface change as the cause of
the confirmation failure. Counts: `dev_grid.json`.

## Confirmation (heldout8, run once)

| Cohort | Precision | Recall | Bootstrap P 95% |
|---|---:|---:|---|
| customers EN | 0.9646 | 0.9825 | [0.946, 1.0] |
| customers DE | 0.9820 | 0.9919 | [0.967, 1.0] |
| vendors EN | 0.9810 | 0.9929 | [0.964, 1.0] |
| vendors DE | 0.9826 | 0.9918 | [0.970, 1.0] |
| materials EN | **0.6989** | 1.0 | [0.718, 0.948] |
| materials DE | **0.7237** | 1.0 | [0.749, 0.950] |
| overall | **0.9304** | 0.9919 | |
| EN | **0.9239** | 0.9905 | |
| DE | **0.9352** | 0.9930 | |

Customers and vendors pass. Materials fail: 777 false-positive pairs. The
heldout8 spent material surfaces omit the series token in many descriptions
(for example `SACKENTLEERER  DN25 PN10 200 mm 1.4404 EPDM QX12` versus
`BACKENBRECHER  DN25 PN10 200 mm 1.4404 EPDM QX12`), so different equipment
families with identical attributes score 0.89–0.91 and merge. The `family` and
`series` columns differ but carry too little weight to separate them at 0.89.
heldout7 surfaces keep the series token, which is why selection did not see
this.

## What this means

- The record scorer's material_text kind does not separate equipment families
  reliably when the series token is absent; the shared vocabulary
  (`DN50 PN15 325 mm 1.4404 EPDM`) dominates the fuzzy score.
- Per design section 8, the next step is a revision on spent data only
  (dev v3 + heldout6 + heldout7) with a new documented selection version.
  heldout8 is now spent and must not tune the revision. The floors stay.

## Reproduction

See `README.md` in this directory. Runs, pairs, SQL, logs and metadata are in
`runs/<unit>/k<k>/`; `select_grid.json` and `confirm_grid.json` hold the grid,
slices and bootstrap intervals; `bench/text/gates.json` (`text_dedupe`) pins
the data, model, source and metric hashes.
