#!/usr/bin/env python3
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy>=1.26,<3"]
# ///
"""Development-only Granite catalogue parity gate (full-catalogue first hits).

After feat/text-embed's Granite default is integrated and its verified assets are cached:
  uv run tools/check_text_catalogue_parity.py --spike ../anofox-tabular-text-spike \
      --output bench/text/catalogue-granite-parity.json --threads 8

Uses the built DuckDB CLI/extension, not a separately versioned Python DuckDB package.
Reads only an explicit allowlist of r4b development files; imports only numeric.py.
No downloads, held-out data, reranker, thresholds, or embedding model override.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import subprocess
import sys

# The baseline check needs no BLAS parallelism. Cap before importing NumPy;
# extension inference separately uses the explicit 1..8 thread argument.
os.environ["OPENBLAS_NUM_THREADS"] = "1"
os.environ["MKL_NUM_THREADS"] = "1"
import numpy as np

GRANITE = "granite-embedding-278m-multilingual"
PIPELINE = "granite-True-None--retrieval"
GAP_LIMIT = 0.002
CONFIRM_SHA256 = "674b4b34523b1ab91e6580097b54fbb90b98ad044c54b4e9319ec8e641607809"
NUMERIC_SHA256 = "f1c0d874b33963aaa0e267b77ac1b63c1435b7a20b07866103e2a3bf8d7712bd"
ALLOWED = frozenset({
    "dev-confirm.json", "numeric.py", "numeric-selection.json", "selection.json",
    "embed/granite/dev-confirm/complete.json", "embed/granite/dev-confirm/scores.npy",
    *(f"finalists/{PIPELINE}/dev-confirm/{name}" for name in
      ("complete.json", "record-ids.json", "metrics.json", "scores.npy")),
})


def need(ok: bool, message: str) -> None:
    if not ok:
        raise ValueError(message)


def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def literal(value: str) -> str:
    need("\0" not in value, "NUL is not supported in these SQL fixture strings")
    return "'" + value.replace("'", "''") + "'"


def run_sql(shell: Path, extension: Path, sql: str, threads: int) -> list[dict]:
    env = dict(os.environ, DATAZOO_DISABLE_TELEMETRY="1", OMP_NUM_THREADS=str(threads))
    setup = (
        f"LOAD {literal(str(extension))};\nSET threads={threads};\n"
        "SET anofox_tab_trace_level='warn';\n"
        "SET anofox_tab_text_auto_download=false;\nSET enable_external_access=false;\n"
    )
    result = subprocess.run(
        [str(shell), "-unsigned", "-no-agent", "-batch", "-bail", "-json"],
        input=setup + sql, text=True, capture_output=True, env=env, check=False,
    )
    if result.returncode:
        raise RuntimeError(f"Built extension query failed:\n{result.stderr}")
    rows = json.loads(result.stdout)
    need(isinstance(rows, list), "Expected a JSON row array from the built CLI")
    return rows


def inserts(table: str, rows: list[tuple]) -> str:
    # Bounded INSERT statements, with exact strings and explicit request indices.
    statements = []
    for start in range(0, len(rows), 128):
        values = ["(" + ",".join(str(v) if isinstance(v, int) else literal(v) for v in row) + ")"
                  for row in rows[start:start + 128]]
        statements.append(f"INSERT INTO {table} VALUES " + ",".join(values) + ";")
    return "\n".join(statements)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--spike", type=Path, required=True)
    parser.add_argument("--build", type=Path, default=Path("build/release"))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--threads", type=int, choices=range(1, 9), default=4)
    args = parser.parse_args()
    build = args.build.resolve()
    shell = build / "duckdb"
    extension = build / "extension/anofox_tabular/anofox_tabular.duckdb_extension"
    need(shell.is_file() and extension.is_file(), "Build the extension and matching CLI first")

    # Fail before reading development inputs or doing inference if Granite has not landed.
    metadata = run_sql(shell, extension,
        "SELECT current_setting('anofox_tab_text_embed_model') AS model, version() AS duckdb_version;",
        args.threads)
    need(len(metadata) == 1 and metadata[0]["model"] == GRANITE,
         "Granite 278M must be the built extension's default. Do not run this gate before feat/text-embed lands.")

    root = (args.spike / "spike/text/round4/r4b").resolve()
    hashes = {}

    def source(name: str) -> Path:
        need(name in ALLOWED, f"Not an allowlisted development source: {name}")
        path = (root / name).resolve()
        need(path.is_relative_to(root) and not any(p.lower().startswith("heldout") for p in path.parts),
             f"Refusing a non-development path: {path}")
        hashes[name] = digest(path)
        return path

    def read_json(name: str):
        return json.loads(source(name).read_text(encoding="utf-8"))

    data = read_json("dev-confirm.json")
    need(hashes["dev-confirm.json"] == CONFIRM_SHA256, "Confirmation fixture changed; do not silently retune the gate")
    rows = data["truth"]["materials"]
    cats = sorted(data["truth"]["catalogue"], key=lambda c: c["material_no"])
    need(len(rows) == 1920 and len(cats) == 300, "Unexpected full v2-confirm population")
    need(all(r["dev_split"] == "dev-confirm" for r in rows), "Only v2-confirm requests are permitted")
    feed = {r["record_id"]: r for r in data["feed"]["records"]}
    need(len(feed) == len(data["feed"]["records"]) == len(rows) + len(cats), "Duplicate or missing feed records")
    request_ids = [r["record_id"] for r in rows]
    keys = [c["material_no"] for c in cats]
    need(len(set(keys)) == len(keys) and len(set(request_ids)) == len(rows), "Duplicate source keys/requests")

    catalogue = []
    for c in cats:
        record = feed["cat:" + c["material_no"]]
        joined = " | ".join(c[k] for k in ("canonical_en", "canonical_de") if c[k])
        need(record["kind"] == "passage" and record["text"] == joined, "Catalogue feed differs from canonical EN | DE layout")
        catalogue.append((c["material_no"], record["text"]))
    requests = []
    for i, row in enumerate(rows):
        record = feed["mat:" + row["record_id"]]
        need(record["kind"] == "query" and record["text"] == row["description"], "Request feed differs from source description")
        requests.append((i, row["record_id"], record["text"]))

    selection = read_json("numeric-selection.json")["selected"]["granite"]
    need(selection["mode"] == "jaccard" and selection["weight"] == 0.5, "Frozen Granite number selection changed")
    read_json("selection.json")
    prefix = f"finalists/{PIPELINE}/dev-confirm/"
    complete = read_json(prefix + "complete.json")
    need(complete["selection_sha256"] == hashes["selection.json"], "Saved predictions use a different selection")
    need(read_json(prefix + "record-ids.json") == request_ids, "Saved predictions are not in full confirmation request order")
    saved = read_json(prefix + "metrics.json")
    scores = np.load(source(prefix + "scores.npy"), allow_pickle=False)
    need(scores.shape == (len(rows), len(cats)) and np.isfinite(scores).all(), "Expected finite scores over the entire catalogue")
    order = np.argsort(-scores, axis=1, kind="stable")
    winners = np.asarray(saved["winners"], dtype=np.int64)
    need(winners.shape == (len(rows),) and np.array_equal(order[:, 0], winners), "Saved first hits disagree with saved scores")
    margins = scores[np.arange(len(rows)), order[:, 0]] - scores[np.arange(len(rows)), order[:, 1]]

    # Validate that the saved baseline is precisely dense + .5 Jaccard, not a
    # reranked/subset pipeline. Import no spike orchestration/inference modules.
    embed_complete = read_json("embed/granite/dev-confirm/complete.json")
    need(embed_complete["input_sha256"] == hashes["dev-confirm.json"], "Embedding scores use a different input feed")
    dense = np.load(source("embed/granite/dev-confirm/scores.npy"), allow_pickle=False)
    need(dense.shape == scores.shape and np.isfinite(dense).all(), "Invalid saved dense scores")
    numeric_path = source("numeric.py")
    need(hashes["numeric.py"] == NUMERIC_SHA256, "Frozen normalizer changed")
    spec = importlib.util.spec_from_file_location("catalogue_reference_numeric", numeric_path)
    numeric = importlib.util.module_from_spec(spec)
    # Avoid writing __pycache__ into the read-only reference spike checkout.
    exec(compile(numeric_path.read_text(encoding="utf-8"), str(numeric_path), "exec"), numeric.__dict__)
    catalogue_tokens = [numeric.tokens(text) for _, text in catalogue]
    for i, (_, _, text) in enumerate(requests):
        tokens = numeric.tokens(text)
        expected = dense[i] + 0.5 * np.asarray([numeric.agreement(tokens, t) for t in catalogue_tokens])
        need(np.allclose(scores[i], expected, rtol=0, atol=1e-12), f"Saved full-catalogue score formula differs at request {i}")

    sql = (
        "CREATE TEMP TABLE parity_guard AS SELECT CASE WHEN current_setting('anofox_tab_text_embed_model')="
        + literal(GRANITE) + " THEN true ELSE error('Granite default required') END;\n"
        "CREATE TEMP TABLE parity_requests(request_index INTEGER, request_id VARCHAR, description VARCHAR);\n"
        "CREATE TEMP TABLE parity_catalogue(id VARCHAR, description VARCHAR);\n"
        + inserts("parity_requests", requests) + "\n" + inserts("parity_catalogue", catalogue) + "\n"
        "SELECT request_index,request_id,match_id,match_score,match_score_method,"
        "match_runner_up_id,match_runner_up_score FROM text_map_to_catalogue("
        "'parity_requests','description','parity_catalogue','id','description',numbers:=true) ORDER BY request_index;"
    )
    actual = run_sql(shell, extension, sql, args.threads)
    need(len(actual) == len(rows), "Mapper did not retain every confirmation row")
    key_index = {key: i for i, key in enumerate(keys)}
    records, mismatches, failures = [], 0, 0
    for i, result in enumerate(actual):
        need(result["request_index"] == i and result["request_id"] == request_ids[i], "Mapper reordered or changed request identities")
        need(result["match_score_method"] == "embedding+numbers" and result["match_id"] in key_index,
             "Missing match or incorrect score method")
        need(isinstance(result["match_score"], (int, float)) and math.isfinite(result["match_score"]), "Invalid match score")
        expected_key = keys[int(winners[i])]
        differs = result["match_id"] != expected_key
        deficit = float(scores[i, winners[i]] - scores[i, key_index[result["match_id"]]])
        # A near top1/top2 tie cannot excuse selecting an unrelated, far-lower key.
        allowed_tie = differs and float(margins[i]) <= GAP_LIMIT and deficit <= GAP_LIMIT
        mismatches += differs
        failures += differs and not allowed_tie
        record = dict(result, expected_id=expected_key, gold_id=rows[i]["material_no"],
                            group=rows[i]["group"], cohort=rows[i]["cohort"],
                            spike_correct=expected_key == rows[i]["material_no"],
                            extension_correct=result["match_id"] == rows[i]["material_no"],
                            spike_top_score=float(scores[i, winners[i]]),
                            spike_gap=float(margins[i]), returned_key_spike_deficit=deficit,
                            verdict="near_tie" if allowed_tie else "failure" if differs else "exact")
        if differs:
            predicted_index = key_index[result["match_id"]]
            query_tokens = numeric.tokens(requests[i][2])
            record["comparison"] = dict(
                request_text=requests[i][2], expected_text=catalogue[int(winners[i])][1],
                returned_text=catalogue[predicted_index][1], query_tokens=sorted(query_tokens),
                expected_tokens=sorted(catalogue_tokens[int(winners[i])]),
                returned_tokens=sorted(catalogue_tokens[predicted_index]),
                spike_expected_cosine=float(dense[i, winners[i]]),
                spike_returned_cosine=float(dense[i, predicted_index]),
                expected_jaccard=numeric.agreement(query_tokens, catalogue_tokens[int(winners[i])]),
                returned_jaccard=numeric.agreement(query_tokens, catalogue_tokens[predicted_index]),
            )
        records.append(record)
    summaries = []
    for group in ("original", "messy"):
        for cohort in ("EN_to_DE", "DE_to_EN", "same_EN", "same_DE", "all"):
            subset = [r for r in records if r["group"] == group and (cohort == "all" or r["cohort"] == cohort)]
            need(bool(subset), f"Missing confirmation cohort {group}/{cohort}")
            summaries.append(dict(group=group, cohort=cohort, queries=len(subset),
                identical_first_hits=sum(r["verdict"] == "exact" for r in subset),
                differences_inside_near_tie=sum(r["verdict"] == "near_tie" for r in subset),
                differences_outside_near_tie=sum(r["verdict"] == "failure" for r in subset),
                spike_correct=sum(r["spike_correct"] for r in subset),
                extension_correct=sum(r["extension_correct"] for r in subset),
                spike_recall_at_1=sum(r["spike_correct"] for r in subset) / len(subset),
                extension_recall_at_1=sum(r["extension_correct"] for r in subset) / len(subset)))
    report = dict(status="FAIL" if failures else "PASS", model=metadata[0], pipeline=PIPELINE,
                  requests=len(rows), catalogue_keys=len(cats), bilingual_keys=sum(bool(c["canonical_en"] and c["canonical_de"]) for c in cats),
                  exact_hits=len(rows) - mismatches, allowed_near_ties=mismatches - failures,
                  failures=failures, gap_limit=GAP_LIMIT, threads=args.threads,
                  catalogue_layout="one row/key; nonempty canonical_en | canonical_de; one embedding and token set",
                  source_sha256=hashes, extension_sha256=digest(extension), summaries=summaries, records=records)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{report['status']}: {report['exact_hits']} exact, {report['allowed_near_ties']} near ties, {failures} failures; {args.output}")
    return 1 if failures else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, KeyError, OSError, RuntimeError) as error:
        sys.exit(f"Catalogue parity gate failed: {error}")
