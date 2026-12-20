# Threshold and block_k selection for `text_dedupe_clusters`

Spent-data selection per `docs/dev/text-dedupe-design.md` section 8. Development
used `dev` (dev v3 + heldout6); selection ran on `select` (heldout7); the chosen
configuration was confirmed once on `confirm` (heldout8). No tuning happened
after the confirmation. heldout9 was never read, designed for or generated.

## Data

`test/data/text/dedupe_dev/` (data card there) provides cluster-shaped rebuilds
of the spent entities with per-row provenance, seeds and hashes. Core rows are
clustered per cohort and language in six executions per partition; report-only
rows (mixed-language materials, NULL/invalid/changed-contact/KIND controls,
NULL and inconsistent block keys) run in separate executions.

## Procedure

```sh
# 1. one pairs run per execution unit and block_k (about 80 s each on this machine)
uv run --script bench/text/dedupe/selection/run.py --partitions select
# 2. offline sweep 0.50..1.00 step 0.01 with the documented edge rule
uv run --script bench/text/dedupe/selection/sweep.py select
# 3. prove offline clusters equal the SQL clusters output at two thresholds
uv run --script bench/text/dedupe/selection/parity.py select_customers_EN 10 0.80 0.95
# 4. confirm the chosen configuration once (no tuning afterwards)
uv run --script bench/text/dedupe/selection/run.py --partitions confirm --ks <chosen k>
uv run --script bench/text/dedupe/selection/confirm.py <threshold> <k>
```

`run.py` calls `text_dedupe_clusters(..., output := 'pairs', threshold := 0.0)`
once per unit and k and stores every scored candidate. The sweep derives edges
offline: edge iff `record_status = 'ok' AND record_score >= t AND
veto_reason IS NULL`, union-find over edges, `cluster_id` = smallest binary ID.
Metrics are `bench/text/dedupe/reference.py::pair_counts` over final cluster
membership (choose(n,2) counts), pooled TP/FP/FN over the six core executions;
no cross-execution pair enters a denominator. Language slices project the
same executions. `parity.py` reruns the SQL `clusters` output and requires the
identical `(id, cluster_id, cluster_size)` triples.

Choice rule (section 8): meet precision ≥ 0.95 and recall ≥ 0.85 overall and in
EN and DE; maximize the minimum language recall, then precision, then smaller
k, then higher threshold. If nothing passes, `select_grid.json` records
`chosen: null` and nothing is frozen.

## Results

See `select_grid.json` (full grid, per-slice and report-only results, counts,
entity-bootstrap intervals), `confirm_grid.json` and `REPORT.md`.

## Artifacts

`runs/<unit>/k<k>/` keeps `run.sql`, `run.log`, `clusters.csv`, `meta.json`
(row/pair/edge counts, phase seconds, extension, source and pairs SHA-256) and
`parity.json`. The `pairs.csv` files (46 MB) are reproducible from `run.sql`,
the data and the pinned binary and are not committed; `meta.json` records their
hashes so a rerun can be checked. `red/anofox_text_dedupe_threshold_default.test`
is the prepared red test for the future NULL-threshold default; it stays red
until a configuration passes confirmation and is frozen.
