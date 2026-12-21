#!/usr/bin/env python3
"""Single blind confirmation evaluation of text_dedupe_clusters on heldout9.

Runs ONCE on frozen artifacts (freeze commit 61d4ed1fbb9a142b43bae491de8b78b9a5127379)
with frozen defaults (omitted block_k=20, threshold=0.93, retrieval='auto',
output := 'clusters') and exact mappings/execution_populations from bench/text/gates.json.
Scores final cluster membership with bench/text/dedupe/reference.py::pair_counts.
"""
from __future__ import annotations

import csv
import hashlib
import json
import os
import random
import re
import subprocess
import sys
import time
from collections import defaultdict
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "bench" / "text" / "dedupe"))
from reference import Counts, Row, pair_counts  # noqa: E402

DATA = ROOT / "test" / "data" / "text" / "dedupe_heldout9"
OUT = ROOT / "bench" / "text" / "dedupe" / "heldout9"
RUNS_DIR = OUT / "runs"

DUCKDB_BIN = ROOT / "build" / "release" / "duckdb"
EXT_BIN = ROOT / "build" / "release" / "extension" / "anofox_tabular" / "anofox_tabular.duckdb_extension"
GATES_PATH = ROOT / "bench" / "text" / "gates.json"

CORE_UNITS = [
    ("customers_EN", "customers", "EN", "m.cohort = 'customers' AND m.report_only = 'false' AND m.language = 'EN'"),
    ("customers_DE", "customers", "DE", "m.cohort = 'customers' AND m.report_only = 'false' AND m.language = 'DE'"),
    ("vendors_EN", "vendors", "EN", "m.cohort = 'vendors' AND m.report_only = 'false' AND m.language = 'EN'"),
    ("vendors_DE", "vendors", "DE", "m.cohort = 'vendors' AND m.report_only = 'false' AND m.language = 'DE'"),
    ("materials_EN", "materials", "EN", "m.cohort = 'materials' AND m.report_only = 'false' AND m.language = 'EN'"),
    ("materials_DE", "materials", "DE", "m.cohort = 'materials' AND m.report_only = 'false' AND m.language = 'DE'"),
]

REPORT_ONLY_UNITS = [
    ("customers_mixed_report", "customers", None, "m.cohort = 'customers' AND m.report_only = 'true' AND m.challenge = 'mixed_language'"),
    ("vendors_mixed_report", "vendors", None, "m.cohort = 'vendors' AND m.report_only = 'true' AND m.challenge = 'mixed_language'"),
    ("materials_mixed_report", "materials", None, "m.cohort = 'materials' AND m.report_only = 'true' AND m.challenge = 'mixed_language'"),
    ("customers_EN_stress60_report", "customers", "EN", "m.cohort = 'customers' AND m.report_only = 'true' AND m.challenge = 'stress60' AND m.language = 'EN'"),
    ("customers_DE_stress60_report", "customers", "DE", "m.cohort = 'customers' AND m.report_only = 'true' AND m.challenge = 'stress60' AND m.language = 'DE'"),
    ("vendors_EN_stress60_report", "vendors", "EN", "m.cohort = 'vendors' AND m.report_only = 'true' AND m.challenge = 'stress60' AND m.language = 'EN'"),
    ("vendors_DE_stress60_report", "vendors", "DE", "m.cohort = 'vendors' AND m.report_only = 'true' AND m.challenge = 'stress60' AND m.language = 'DE'"),
    ("materials_EN_stress60_report", "materials", "EN", "m.cohort = 'materials' AND m.report_only = 'true' AND m.challenge = 'stress60' AND m.language = 'EN'"),
    ("materials_DE_stress60_report", "materials", "DE", "m.cohort = 'materials' AND m.report_only = 'true' AND m.challenge = 'stress60' AND m.language = 'DE'"),
    ("customers_EN_controls_report", "customers", "EN", "m.cohort = 'customers' AND m.report_only = 'true' AND m.challenge LIKE 'ctl_%' AND m.language = 'EN'"),
    ("customers_DE_controls_report", "customers", "DE", "m.cohort = 'customers' AND m.report_only = 'true' AND m.challenge LIKE 'ctl_%' AND m.language = 'DE'"),
    ("vendors_EN_controls_report", "vendors", "EN", "m.cohort = 'vendors' AND m.report_only = 'true' AND m.challenge LIKE 'ctl_%' AND m.language = 'EN'"),
    ("vendors_DE_controls_report", "vendors", "DE", "m.cohort = 'vendors' AND m.report_only = 'true' AND m.challenge LIKE 'ctl_%' AND m.language = 'DE'"),
    ("materials_EN_controls_report", "materials", "EN", "m.cohort = 'materials' AND m.report_only = 'true' AND m.challenge LIKE 'ctl_%' AND m.language = 'EN'"),
    ("materials_DE_controls_report", "materials", "DE", "m.cohort = 'materials' AND m.report_only = 'true' AND m.challenge LIKE 'ctl_%' AND m.language = 'DE'"),
    ("customers_all_null_block_report", "customers", None, "m.cohort = 'customers' AND m.report_only = 'true' AND m.challenge = 'ctl_all_null_block'"),
    ("vendors_all_null_block_report", "vendors", None, "m.cohort = 'vendors' AND m.report_only = 'true' AND m.challenge = 'ctl_all_null_block'"),
    ("materials_all_null_block_report", "materials", None, "m.cohort = 'materials' AND m.report_only = 'true' AND m.challenge = 'ctl_all_null_block'"),
]


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def load_csv_map(path: Path, key: str) -> dict[str, dict[str, str]]:
    with path.open(newline="", encoding="utf-8") as handle:
        return {r[key]: r for r in csv.DictReader(handle)}


def counts_dict(c: Counts) -> dict[str, Any]:
    return {
        "tp": c.tp,
        "fp": c.fp,
        "fn": c.fn,
        "precision": c.precision,
        "recall": c.recall,
    }


def sum_counts(items: list[Counts]) -> Counts:
    return Counts(sum(c.tp for c in items), sum(c.fp for c in items), sum(c.fn for c in items))


def run_unit(
    unit: str,
    cohort: str,
    where_clause: str,
    mapping: dict[str, Any],
    threads: int = 8,
    memory_limit: str = "8GB",
) -> dict[str, Any]:
    target = RUNS_DIR / unit
    target.mkdir(parents=True, exist_ok=True)
    temp = target / "tmp"
    temp.mkdir(exist_ok=True)

    cols_sql = "[" + ", ".join(f"'{c}'" for c in mapping["columns"]) + "]"
    kinds_sql = "MAP {" + ", ".join(f"'{k}':'{v}'" for k, v in mapping["kinds"].items()) + "}"
    block_sql = "[" + ", ".join(f"'{b}'" for b in mapping["block_by"]) + "]"

    cohort_csv = DATA / f"{cohort}.csv"
    meta_csv = DATA / "metadata.csv"
    clusters_csv = target / "clusters.csv"

    # Frozen defaults: omit block_k, threshold, retrieval; explicit output := 'clusters'
    sql = f"""LOAD '{EXT_BIN}';
SET threads={threads};
SET memory_limit='{memory_limit}';
SET temp_directory='{temp}';
SET anofox_tab_text_auto_download=false;
SET anofox_tab_trace_level='info';
CREATE TABLE source AS
SELECT r.*
FROM read_csv('{cohort_csv}', header=true, all_varchar=true) r
JOIN read_csv('{meta_csv}', header=true, all_varchar=true) m
  ON r.row_id = m.row_id
WHERE {where_clause};
CREATE TABLE clusters_out AS
SELECT id, cluster_id, cluster_size, candidate_count, threshold
FROM text_dedupe_clusters(
  'source',
  'row_id',
  {cols_sql},
  kinds := {kinds_sql},
  block_by := {block_sql},
  output := 'clusters'
);
COPY clusters_out TO '{clusters_csv}' (HEADER, DELIMITER ',');
SELECT
  (SELECT count(*) FROM source) AS input_rows,
  (SELECT count(*) FROM clusters_out) AS output_rows,
  (SELECT count(DISTINCT cluster_id) FROM clusters_out) AS clusters,
  (SELECT count(*) FROM clusters_out WHERE cluster_size > 1) AS clustered_rows,
  (SELECT min(threshold) FROM clusters_out) AS min_threshold,
  (SELECT max(threshold) FROM clusters_out) AS max_threshold;
"""
    (target / "run.sql").write_text(sql, encoding="utf-8")
    log_path = target / "run.log"
    env = {**os.environ, "DATAZOO_DISABLE_TELEMETRY": "1"}
    cmd = [str(DUCKDB_BIN), "-no-agent", "-unsigned", "-json", "-no-stdin", "-c", sql]

    started = time.monotonic()
    with log_path.open("wb") as err_handle:
        proc = subprocess.run(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=err_handle, timeout=3600)
    elapsed = time.monotonic() - started
    if proc.returncode != 0:
        raise RuntimeError(f"DuckDB execution failed for {unit}; see {log_path}")

    summary_rows = json.loads(proc.stdout.decode("utf-8").strip().splitlines()[-1])
    summary = summary_rows[0]
    if summary["input_rows"] != summary["output_rows"]:
        raise RuntimeError(f"{unit}: input_rows {summary['input_rows']} != output_rows {summary['output_rows']}")
    if abs(float(summary["min_threshold"]) - 0.93) > 1e-9 or abs(float(summary["max_threshold"]) - 0.93) > 1e-9:
        raise RuntimeError(f"{unit}: unexpected default threshold {summary['min_threshold']}..{summary['max_threshold']}")

    log_text = log_path.read_text(encoding="utf-8", errors="replace")
    phases = {n: float(v) for n, v in re.findall(r"(\w+_seconds)=([0-9.]+)", log_text)}
    trace = re.search(
        r"candidates=(\d+) embedding=(\d+) strict=(\d+) abstained=(\d+) vetoed=(\d+) accepted=(\d+)",
        log_text,
    )

    for p in temp.iterdir():
        p.unlink()
    temp.rmdir()

    meta = {
        "unit": unit,
        "cohort": cohort,
        "input_rows": summary["input_rows"],
        "output_rows": summary["output_rows"],
        "clusters": summary["clusters"],
        "clustered_rows": summary["clustered_rows"],
        "threshold_used": summary["min_threshold"],
        "wall_seconds": elapsed,
        "phase_seconds": phases,
        "candidates": dict(zip(("total", "embedding", "strict", "abstained", "vetoed", "accepted"), map(int, trace.groups()))) if trace else None,
        "clusters_sha256": sha256_file(clusters_csv),
    }
    (target / "meta.json").write_text(json.dumps(meta, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return meta


def score_unit(
    unit: str,
    truth_map: dict[str, str],
    meta_map: dict[str, dict[str, str]],
) -> tuple[Counts, list[Row], dict[str, dict[str, Any]]]:
    clusters_path = RUNS_DIR / unit / "clusters.csv"
    with clusters_path.open(newline="", encoding="utf-8") as handle:
        pred_rows = list(csv.DictReader(handle))

    ref_rows = [
        Row(
            id=r["id"],
            entity=truth_map[r["id"]],
            cluster=r["cluster_id"],
            execution=unit,
            language=meta_map[r["id"]]["language"],
        )
        for r in pred_rows
    ]
    overall_c = pair_counts(ref_rows)

    # Challenge slices (projection of already computed components, no reclustering)
    slices: dict[str, dict[str, Any]] = {}
    for ch in sorted({meta_map[r.id]["challenge"] for r in ref_rows}):
        sub = [r for r in ref_rows if meta_map[r.id]["challenge"] == ch]
        sc = pair_counts(sub)
        slices[ch] = counts_dict(sc)

    return overall_c, ref_rows, slices


def pooled_bootstrap(refs: list[Row], replicates: int = 1000, seed: int = 20261225) -> dict[str, Any]:
    rng = random.Random(seed)
    by_entity: dict[tuple[Any, Any], list[Row]] = defaultdict(list)
    for row in refs:
        by_entity[(row.execution, row.entity)].append(row)
    entities = sorted(by_entity)
    buckets: dict[str, list[tuple[float, float]]] = {"overall": [], "EN": [], "DE": []}
    for _ in range(replicates):
        sampled = [
            row.__replace__(id=(j, row.id))
            for j, e in enumerate(rng.choice(entities) for _ in entities)
            for row in by_entity[e]
        ]
        c = pair_counts(sampled)
        if c.precision is not None and c.recall is not None:
            buckets["overall"].append((c.precision, c.recall))
        for lang in ("EN", "DE"):
            cl = pair_counts(sampled, language=lang)
            if cl.precision is not None and cl.recall is not None:
                buckets[lang].append((cl.precision, cl.recall))

    def ci95(vals: list[tuple[float, float]]) -> list[list[float]] | None:
        if not vals:
            return None
        p_sorted = sorted(v[0] for v in vals)
        r_sorted = sorted(v[1] for v in vals)
        lo = int(0.025 * len(vals))
        hi = int(0.975 * len(vals)) - 1
        return [[p_sorted[lo], p_sorted[hi]], [r_sorted[lo], r_sorted[hi]]]

    return {
        k: {"precision_recall_95": ci95(v), "replicates": replicates, "entities": len(entities)}
        for k, v in buckets.items()
    }


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    RUNS_DIR.mkdir(parents=True, exist_ok=True)

    gates = json.loads(GATES_PATH.read_text(encoding="utf-8"))
    td = gates["text_dedupe"]
    mappings = td["mappings"]
    p_floor = float(td["floors"]["pair_precision_min"])
    r_floor = float(td["floors"]["pair_recall_min"])

    truth_map = {r["row_id"]: r["entity_id"] for r in csv.DictReader((DATA / "truth.csv").open(encoding="utf-8"))}
    meta_map = load_csv_map(DATA / "metadata.csv", "row_id")

    core_runs: dict[str, Any] = {}
    core_counts: dict[str, Counts] = {}
    core_refs: list[Row] = []
    core_slices: dict[str, Any] = {}

    for unit, cohort, lang, where_clause in CORE_UNITS:
        meta = run_unit(unit, cohort, where_clause, mappings[cohort])
        c, refs, slices = score_unit(unit, truth_map, meta_map)
        core_runs[unit] = meta
        core_counts[unit] = c
        core_refs.extend(refs)
        core_slices[unit] = {"counts": counts_dict(c), "slices": slices}
        print(f"[CORE] {unit}: rows={meta['input_rows']} P={c.precision:.6f} R={c.recall:.6f} (TP={c.tp} FP={c.fp} FN={c.fn}) wall={meta['wall_seconds']:.2f}s", flush=True)

    overall_c = sum_counts(list(core_counts.values()))
    en_c = sum_counts([core_counts[u] for u, _, l, _ in CORE_UNITS if l == "EN"])
    de_c = sum_counts([core_counts[u] for u, _, l, _ in CORE_UNITS if l == "DE"])

    # Check all floors: overall, EN, DE, and every core cohort unit
    floor_checks = {
        "overall": overall_c,
        "EN": en_c,
        "DE": de_c,
        **core_counts,
    }
    passes_floors = all(
        (c.precision is not None and c.recall is not None and c.precision >= p_floor and c.recall >= r_floor)
        for c in floor_checks.values()
    )
    failing = [
        name for name, c in floor_checks.items()
        if c.precision is None or c.recall is None or c.precision < p_floor or c.recall < r_floor
    ]

    # Report-only units
    report_only_results: dict[str, Any] = {}
    for unit, cohort, lang, where_clause in REPORT_ONLY_UNITS:
        meta = run_unit(unit, cohort, where_clause, mappings[cohort])
        c, refs, slices = score_unit(unit, truth_map, meta_map)
        extra: dict[str, Any] = {}
        if "mixed" in unit:
            extra["same_language_EN"] = counts_dict(pair_counts(refs, language="EN"))
            extra["same_language_DE"] = counts_dict(pair_counts(refs, language="DE"))
            extra["cross_language_mixed"] = counts_dict(pair_counts(refs, mixed=True))
        report_only_results[unit] = {
            "counts": counts_dict(c),
            "slices": slices,
            "meta": {k: meta[k] for k in ("input_rows", "clusters", "clustered_rows", "wall_seconds", "clusters_sha256")},
            **extra,
        }
        print(f"[REPORT] {unit}: rows={meta['input_rows']} P={c.precision} R={c.recall} (TP={c.tp} FP={c.fp} FN={c.fn})", flush=True)

    boot = pooled_bootstrap(core_refs, replicates=1000, seed=20261225)

    results = {
        "partition": "heldout9",
        "freeze_commit": "61d4ed1fbb9a142b43bae491de8b78b9a5127379",
        "run_once": True,
        "tuned_after": False,
        "defaults_used": {
            "block_k": 20,
            "threshold": 0.93,
            "retrieval": "auto",
            "output": "clusters",
            "omitted_in_sql": ["block_k", "threshold", "retrieval"],
        },
        "floors": {"pair_precision_min": p_floor, "pair_recall_min": r_floor},
        "verdict": "PASS" if passes_floors else "FAIL",
        "passes_floors": passes_floors,
        "failing_units": failing,
        "overall": counts_dict(overall_c),
        "by_language": {"EN": counts_dict(en_c), "DE": counts_dict(de_c)},
        "per_unit": {u: counts_dict(core_counts[u]) for u, _, _, _ in CORE_UNITS},
        "core_slices": core_slices,
        "overall_bootstrap_95": boot,
        "report_only": report_only_results,
        "artifacts_sha256": {
            "duckdb_bin": sha256_file(DUCKDB_BIN),
            "anofox_tabular_extension": sha256_file(EXT_BIN),
            "reference_py": sha256_file(ROOT / "bench" / "text" / "dedupe" / "reference.py"),
            "gates_json": sha256_file(GATES_PATH),
            "manifest_json": sha256_file(DATA / "manifest.json"),
            "customers_csv": sha256_file(DATA / "customers.csv"),
            "vendors_csv": sha256_file(DATA / "vendors.csv"),
            "materials_csv": sha256_file(DATA / "materials.csv"),
            "truth_csv": sha256_file(DATA / "truth.csv"),
            "metadata_csv": sha256_file(DATA / "metadata.csv"),
        },
        "core_run_meta": core_runs,
    }
    (OUT / "results.json").write_text(json.dumps(results, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(f"\nVERDICT: {results['verdict']} | overall P={overall_c.precision:.6f} R={overall_c.recall:.6f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
