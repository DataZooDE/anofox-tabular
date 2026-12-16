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
Reads only an explicit allowlist of r4b development files; imports only the pinned Round-6/7 scoring_rules.py.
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
PIPELINE = "granite-tversky-beta0.25-weight0.75"
GAP_LIMIT = 0.0
SCORE_LIMIT = 1e-6
RULES_SHA256 = "7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511"
CONFIRM_SHA256 = "674b4b34523b1ab91e6580097b54fbb90b98ad044c54b4e9319ec8e641607809"
ALLOWED = frozenset({
    "dev-confirm.json", "embed/granite/dev-confirm/complete.json",
    "embed/granite/dev-confirm/scores.npy",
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


def run_sql(shell: Path, extension: Path, sql: str, threads: int, catalogue_memory: str | None = None, model_mirror: Path | None = None) -> list[dict]:
    env = dict(os.environ, DATAZOO_DISABLE_TELEMETRY="1", OMP_NUM_THREADS=str(threads))
    env.pop("AI_AGENT", None)  # v1.5.6 has no -no-agent; prevent 2.0 agent mode through its environment.
    setup = (
        f"LOAD {literal(str(extension))};\nSET threads={threads};\n"
        "SET anofox_tab_trace_level='warn';\n"
        "SET anofox_tab_text_auto_download=false;\n"
    )
    if model_mirror is not None:
        # Explicit local-only provisioning allows a genuinely empty HOME. No
        # installed extensions or startup files are inherited from the real HOME.
        setup += f"SET anofox_tab_text_model_base_url={literal(model_mirror.resolve().as_uri() + '/')};\n"
        setup += f"CREATE TEMP TABLE provision AS SELECT * FROM text_download_model({literal(GRANITE)});\n"
    setup += "SET enable_external_access=false;\n"
    if catalogue_memory is not None:
        setup += f"SET anofox_tab_text_catalogue_memory={literal(catalogue_memory)};\n"
    result = subprocess.run(
        [str(shell), "-unsigned", "-batch", "-bail", "-json"],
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
    parser.add_argument("--provision-from", type=Path, help="Local verified model mirror for an empty HOME (file:// only)")
    parser.add_argument("--catalogue-memory", help="Force the exact mapper budget, e.g. 1MB")
    parser.add_argument("--threads", type=int, choices=range(1, 9), default=4)
    args = parser.parse_args()
    build = args.build.resolve()
    shell = build / "duckdb"
    extension = build / "extension/anofox_tabular/anofox_tabular.duckdb_extension"
    need(shell.is_file() and extension.is_file(), "Build the extension and matching CLI first")

    # Fail before reading development inputs or doing inference if Granite has not landed.
    metadata = run_sql(shell, extension,
        "SELECT current_setting('anofox_tab_text_embed_model') AS model, version() AS duckdb_version;",
        args.threads, model_mirror=args.provision_from)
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

    embed_complete = read_json("embed/granite/dev-confirm/complete.json")
    need(embed_complete["input_sha256"] == hashes["dev-confirm.json"], "Embedding input changed")
    dense = np.load(source("embed/granite/dev-confirm/scores.npy"), allow_pickle=False)
    need(dense.shape == (len(rows), len(cats)) and np.isfinite(dense).all(), "Invalid dense scores")
    numeric_path = args.spike / "spike/text/round6/scoring_rules.py"
    hashes["round6/scoring_rules.py"] = digest(numeric_path)
    need(hashes["round6/scoring_rules.py"] == RULES_SHA256, "Frozen scoring rules changed")
    spec = importlib.util.spec_from_file_location("catalogue_reference_numeric", numeric_path)
    numeric = importlib.util.module_from_spec(spec)
    exec(compile(numeric_path.read_text(), str(numeric_path), "exec"), numeric.__dict__)
    catalogue_tokens = [numeric.tokens(text) for _, text in catalogue]
    request_tokens = [numeric.tokens(text) for _, _, text in requests]
    scores = np.asarray([[numeric.tversky_score(dense[i, j], request_tokens[i], c, .25, .75)
                          for j, c in enumerate(catalogue_tokens)] for i, (_, _, text) in enumerate(requests)])
    order = np.argsort(-scores, axis=1, kind="stable")
    winners = order[:, 0]
    margins = scores[np.arange(len(rows)), winners] - scores[np.arange(len(rows)), order[:, 1]]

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
    actual = run_sql(shell, extension, sql, args.threads, args.catalogue_memory)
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
        allowed_tie = False  # Development parity requires identical first hits, without exceptions.
        score_delta = abs(result["match_score"] - float(scores[i, key_index[result["match_id"]]]))
        need(result["match_runner_up_id"] in key_index and result["match_runner_up_id"] != result["match_id"]
             and isinstance(result["match_runner_up_score"], (int, float))
             and math.isfinite(result["match_runner_up_score"]), "Invalid runner-up key or score")
        runner = key_index[result["match_runner_up_id"]]
        runner_delta = abs(result["match_runner_up_score"] - float(scores[i, runner]))
        score_failure = max(score_delta, runner_delta) > SCORE_LIMIT
        mismatches += differs
        failures += differs or score_failure
        record = dict(result, score_delta=score_delta, runner_up_score_delta=runner_delta, expected_id=expected_key, gold_id=rows[i]["material_no"],
                            group=rows[i]["group"], cohort=rows[i]["cohort"],
                            spike_correct=expected_key == rows[i]["material_no"],
                            extension_correct=result["match_id"] == rows[i]["material_no"],
                            spike_top_score=float(scores[i, winners[i]]),
                            spike_gap=float(margins[i]), returned_key_spike_deficit=deficit,
                            verdict="near_tie" if allowed_tie else "failure" if differs or score_failure else "exact")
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
                expected_tversky=numeric.tversky(query_tokens, catalogue_tokens[int(winners[i])], .25),
                returned_tversky=numeric.tversky(query_tokens, catalogue_tokens[predicted_index], .25),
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
    report = dict(catalogue_memory=args.catalogue_memory or "25% (default)", status="FAIL" if failures else "PASS", model=metadata[0], pipeline=PIPELINE,
                  requests=len(rows), catalogue_keys=len(cats), bilingual_keys=sum(bool(c["canonical_en"] and c["canonical_de"]) for c in cats),
                  exact_hits=len(rows) - mismatches, allowed_near_ties=0,
                  failures=failures, gap_limit=GAP_LIMIT, threads=args.threads,
                  score_limit=SCORE_LIMIT, max_score_delta=max(max(r["score_delta"], r["runner_up_score_delta"]) for r in records),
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
