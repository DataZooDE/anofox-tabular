"""Opt-in NER scaling measurement. Each sample runs in a fresh process."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import statistics
import subprocess
import sys
import time

import psutil

from runtime import MODELS, ROOT, connect, detect, extension_path, require_loaded

ROWS = 2000
PARTITIONS = 32
TEXTS = (
    "Angela Merkel works in Berlin.",
    "John Smith works for Microsoft in Seattle.",
    "Marie Dupont travaille chez Airbus à Paris.",
    "Jürgen Müller besucht München.",
    "Maria Garcia met John Smith at Microsoft in Seattle to discuss the documents.",
    "Angela Merkel visited Berlin. " + "The documents are ready for review. " * 3,
    "John Smith works in London. " + "Please review the documents before Friday. " * 6,
    "Marie Dupont works in Paris. " + "The documents are ready for review. " * 12,
)


def machine():
    affinity = sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else list(range(os.cpu_count() or 1))
    physical = psutil.cpu_count(logical=False)
    if sys.platform == "linux":
        topology = Path("/sys/devices/system/cpu")
        physical = len({((topology / f"cpu{cpu}/topology/physical_package_id").read_text().strip(),
                        (topology / f"cpu{cpu}/topology/core_id").read_text().strip()) for cpu in affinity})
    return dict(platform=platform.platform(), affinity=affinity, logical_cores=len(affinity),
                physical_cores=physical, python=sys.version, load=os.getloadavg() if hasattr(os, "getloadavg") else None)


def query(layout, table="scaling_texts"):
    if layout == "plain":
        return f"SELECT id, pii_detect(text) FROM {table}"
    # Identical SQL in both thread modes. A plain 2k-row scan is only one task;
    # independent branches make concurrent NER callers possible without padding
    # the table with rows that the benchmark never processes.
    return " UNION ALL ".join(
        f"SELECT id, pii_detect(text) FROM {table} WHERE id % {PARTITIONS} = {part}"
        for part in range(PARTITIONS))


def peak_rss():
    if sys.platform == "win32":
        return psutil.Process().memory_info().peak_wset
    import resource
    return resource.getrusage(resource.RUSAGE_SELF).ru_maxrss * (1 if sys.platform == "darwin" else 1024)


def worker(args):
    rows = args.rows
    connection = connect(args.model, args.threads, cache_size=0)
    if args.layout == "partitioned":
        # Otherwise the materialized result collector orders UNION branches:
        # many workers can visit them in succession without any overlapping NER.
        connection.execute("SET preserve_insertion_order = false")
    assert detect(connection, "John Smith works for Microsoft in Seattle.")
    assert require_loaded(connection)["backend"] == "ggml"
    connection.execute("CREATE TABLE scaling_texts(id INTEGER, text VARCHAR)")
    values = [(i, TEXTS[(i // PARTITIONS) % len(TEXTS)] + f" Record {i}.") for i in range(rows)]
    connection.executemany("INSERT INTO scaling_texts VALUES (?, ?)", values)
    connection.execute("CREATE TABLE warmup_texts AS SELECT * FROM scaling_texts WHERE id < 256")
    connection.execute(query(args.layout, "warmup_texts")).fetchall()
    print("anofox_ner_profile BEGIN_MEASURE", file=sys.stderr, flush=True)
    system_before = psutil.cpu_times()
    before_cpu = time.process_time()
    before = time.perf_counter()
    output = connection.execute(query(args.layout)).fetchall()
    seconds = time.perf_counter() - before
    cpu_seconds = time.process_time() - before_cpu
    system_after = psutil.cpu_times()
    print("anofox_ner_profile END_MEASURE", file=sys.stderr, flush=True)
    assert len(output) == rows and {row[0] for row in output} == set(range(rows))
    # Confidence rounding may differ between batch layouts. Entity identity is
    # the unchanged SQL concurrency test's type/text/byte-span contract.
    identities = [(i, sorted((m["type"], m["text"], m["start_pos"], m["end_pos"]) for m in matches))
                  for i, matches in sorted(output)]
    result = dict(model=args.model, threads=args.threads, layout=args.layout, rows=rows,
                  preserve_insertion_order=args.layout != "partitioned",
                  peak_rss_bytes=peak_rss(),
                  seconds=seconds, cpu_seconds=cpu_seconds, texts_per_second=rows / seconds,
                  system_cpu_seconds={name: after - before for name, before, after in
                                      zip(system_before._fields, system_before, system_after)},
                  entity_sha256=hashlib.sha256(json.dumps(identities, ensure_ascii=False).encode()).hexdigest(),
                  input_sha256=hashlib.sha256(json.dumps(values, ensure_ascii=False).encode()).hexdigest(),
                  status=require_loaded(connection), machine=machine())
    Path(args.out).write_text(json.dumps(result, indent=2) + "\n")


def summarize_trace(path):
    events, active = [], False
    phases_ms = Counter()
    for line in path.read_text().splitlines():
        if line == "anofox_ner_profile BEGIN_MEASURE":
            active = True
        elif line == "anofox_ner_profile END_MEASURE":
            active = False
        elif active and line.startswith("anofox_ner_profile {"):
            events.append(json.loads(line.removeprefix("anofox_ner_profile ")))
        elif active and (phase := re.fullmatch(r"\[ggml\]\s+(.+?)\s+([0-9.]+) ms", line)):
            phases_ms[phase[1]] += float(phase[2])
    executor = [e for e in events if e["event"] == "executor"]
    tokenize = [e for e in events if e["event"] == "tokenize"]
    if not executor or not tokenize:
        raise RuntimeError("No NER profiling events; rebuild with Stage 1 instrumentation")
    boundaries = []
    for e in executor:
        boundaries.extend([(e["start_us"], 1), (e["start_us"] + e["wait_us"] + e["execute_us"], -1)])
    callers = peak = 0
    for _, delta in sorted(boundaries):
        callers += delta
        peak = max(peak, callers)
    return dict(calls=len(executor), windows=sum(e["batch"] for e in executor),
                compiles=sum(e["compiles"] for e in executor),
                adapter_phase_seconds={phase: ms / 1000 for phase, ms in sorted(phases_ms.items())},
                full_batch_calls=sum(e["batch"] == e.get("batch_limit", min(32, 1024 // e["tokens"])) for e in executor),
                native_budgets=sorted({e["budget"] for e in executor if "budget" in e}),
                max_active_native_threads=max((e.get("active_threads", 0) for e in executor), default=0),
                workers=len({e["worker"] for e in executor}), peak_callers=peak,
                batch_histogram=dict(sorted(Counter(e["batch"] for e in executor).items())),
                shape_histogram=dict(sorted(Counter(f'{e["batch"]}x{e["tokens"]}' for e in executor).items())),
                ggml_threads=sorted({e["threads"] for e in executor}),
                executor_seconds=sum(e["execute_us"] for e in executor) / 1e6,
                wait_seconds=sum(e["wait_us"] for e in executor) / 1e6,
                tokenization_seconds=sum(e["elapsed_us"] for e in tokenize) / 1e6,
                tokenizations=len(tokenize),
                token_slot_utilization=sum(e["valid_tokens"] for e in executor) /
                                       sum(e["batch"] * e["tokens"] for e in executor))


def measure(model, directory, repeats=3, profile=False, layout="partitioned", rows=ROWS):
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    host = machine()
    modes = {"one": 1, "all": host["logical_cores"]}
    samples = {mode: [] for mode in modes}
    for repeat in range(repeats):
        for mode in (list(modes) if repeat % 2 == 0 else list(reversed(modes))):
            stem = directory / f"{model}-{layout}-{mode}-{repeat}"
            env = dict(os.environ, ANOFOX_NER_PROFILE="1" if profile else "0", DATAZOO_DISABLE_TELEMETRY="1")
            # Adapter profiling/no-pool experiments must not silently change a gate.
            for name in ("ANOFOX_GGML_PROFILE", "TABFM_GGML_PROFILE", "ANOFOX_GGML_NO_POOL", "TABFM_GGML_NO_POOL"):
                env.pop(name, None)
            if profile:
                env["ANOFOX_GGML_PROFILE"] = "1"  # existing adapter phase timers; not per-op profiling (2)
            command = [sys.executable, str(Path(__file__).resolve()), "--worker", "--model", model,
                       "--threads", str(modes[mode]), "--layout", layout, "--rows", str(rows),
                       "--out", str(stem.with_suffix(".json"))]
            with stem.with_suffix(".log").open("w") as log:
                # threads=1 now really has one native thread. Allow a complete
                # 2k pass even on the shared, heavily contended benchmark host.
                subprocess.run(command, env=env, stdout=log, stderr=log, check=True, timeout=3600)
            log_text = stem.with_suffix(".log").read_text()
            if "batch inference failed" in log_text or "Inference error" in log_text:
                raise RuntimeError(f"Inference fallback during benchmark: {stem}.log")
            result = json.loads(stem.with_suffix(".json").read_text())
            if profile:
                result["trace"] = summarize_trace(stem.with_suffix(".log"))
                if layout == "partitioned" and modes[mode] > 1 and result["trace"]["peak_callers"] < 2:
                    raise RuntimeError("Partitioned diagnostic did not exercise concurrent NER callers")
            samples[mode].append(result)
    hashes = {s["entity_sha256"] for group in samples.values() for s in group}
    if len(hashes) != 1:
        raise AssertionError("Entity identities changed across thread modes/repetitions")
    rates = {mode: rows / statistics.median(s["seconds"] for s in group) for mode, group in samples.items()}
    with extension_path().open("rb") as binary:
        extension_sha256 = hashlib.file_digest(binary, "sha256").hexdigest()
    result = dict(schema_version=1, model=model, layout=layout, rows=rows, partitions=PARTITIONS,
                  preserve_insertion_order=layout != "partitioned",
                  repeats=repeats, profile=profile, cache_size=0, machine=host, samples=samples,
                  median_texts_per_second=rates, speedup=rates["all"] / rates["one"],
                  extension_sha256=extension_sha256,
                  git_sha=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
                  harness_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                  source_sha256={path: hashlib.sha256((ROOT / path).read_bytes()).hexdigest() for path in
                                 ("src/anofox_ner.cpp", "src/anofox_ner_ggml.cpp", "src/include/anofox_ner_profile.hpp",
                                  "vendor/anofox-ggml-adapter/src/ggml_lower.cpp")})
    (directory / f"{model}-{layout}-summary.json").write_text(json.dumps(result, indent=2) + "\n")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, default="distilbert-en")
    parser.add_argument("--layout", choices=("plain", "partitioned"), default="partitioned")
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--rows", type=int, default=ROWS, help="Diagnostic workload size; pytest always uses 2000")
    parser.add_argument("--profile", action="store_true")
    parser.add_argument("--out", required=True, help="Result directory, or worker JSON path")
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--threads", type=int, default=1, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.rows < 1:
        parser.error("--rows must be positive")
    if args.worker:
        worker(args)
    else:
        if args.repeats < 1:
            parser.error("--repeats must be positive")
        result = measure(args.model, args.out, args.repeats, args.profile, args.layout, args.rows)
        print(json.dumps({key: result[key] for key in ("model", "layout", "median_texts_per_second", "speedup")}, indent=2))


if __name__ == "__main__":
    main()
