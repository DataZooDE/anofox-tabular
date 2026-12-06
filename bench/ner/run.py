#!/usr/bin/env python3
"""Measure the public NER SQL surface in isolated processes."""
import argparse
import gzip
import hashlib
import json
import math
import os
import platform
import random
import re
import resource
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

from corpus import CACHE, prepare, sha256
from metrics import evaluate
from runtime import MODELS, ROOT, connect, detect, entities, extension_path, require_loaded

WARMUP = "Angela Merkel met Barack Obama in Berlin."


def percentile(values, percentile):
    ordered = sorted(values)
    return ordered[max(0, math.ceil(len(values) * percentile) - 1)]


def peak_rss():
    return resource.getrusage(resource.RUSAGE_SELF).ru_maxrss * (1 if sys.platform == "darwin" else 1024)


def workload(count):
    rng = random.Random(20261206)
    people = ["Angela Merkel", "John Smith", "Marie Dupont", "María García", "张伟", "أحمد علي"]
    companies = ["Microsoft", "Siemens", "Google", "Airbus", "Toyota"]
    cities = ["Berlin", "Paris", "Madrid", "北京", "القاهرة"]
    templates = ["{p} works for {c} in {l}.", "{p} besucht {c} in {l}.",
                 "{p} travaille chez {c} à {l}.", "{p} trabaja para {c} en {l}.",
                 "{p} 在 {l} 为 {c} 工作。", "{p} يعمل في {c} في {l}."]
    return [(i, f"contact{i}@example.org", rng.choice(templates).format(
        p=rng.choice(people), c=rng.choice(companies), l=rng.choice(cities))) for i in range(count)]


def loaded_plugins():
    import psutil
    return sorted({m.path for m in psutil.Process().memory_maps()
                   if re.search(r"(openvino|libtbb).*\.so", m.path) and Path(m.path).is_file()})


def worker(args):
    # Imports and corpus preparation are outside cold timing; extension load is inside.
    import duckdb
    rows = [json.loads(line) for line in args.corpus.read_text().splitlines()] if args.corpus else []
    load_before = os.getloadavg()
    cache_size = 0 if args.worker == "latency" else 10000
    begin = time.perf_counter()
    connection = connect(args.model, args.threads, cache_size)
    if args.worker == "cold":
        prediction = detect(connection, WARMUP)
        result = dict(seconds=time.perf_counter() - begin, entities=prediction)
    else:
        detect(connection, WARMUP)
        require_loaded(connection)
        if args.worker == "throughput":
            connection.execute("CREATE TABLE corpus(id INTEGER, text VARCHAR)")
            connection.executemany("INSERT INTO corpus VALUES (?, ?)", [(i, r["text"]) for i, r in enumerate(rows)])
            begin = time.perf_counter()
            output = connection.execute("SELECT id, pii_detect(text) FROM corpus").fetchall()
            elapsed = time.perf_counter() - begin
            predictions = [None] * len(rows)
            for i, matches in output:
                predictions[i] = entities(rows[i]["text"], matches)
            result = dict(seconds=elapsed, texts=len(rows), texts_per_second=len(rows) / elapsed,
                          accuracy=evaluate(rows, predictions))
            raw = args.out.with_suffix(".jsonl.gz")
            with raw.open("wb") as stream:
                with gzip.GzipFile(filename="", fileobj=stream, mode="wb", mtime=0) as compressed:
                    for row, prediction in zip(rows, predictions):
                        compressed.write((json.dumps(dict(**row, predicted=prediction), ensure_ascii=False,
                                                     sort_keys=True) + "\n").encode())
            result["raw_predictions"] = dict(sha256=sha256(raw), format="jsonl.gz")
        elif args.worker == "latency":
            # Evenly spaced deterministic sample, avoiding a first-language-only sample.
            count = min(len(rows), 20 if args.quick else 200)
            selected = [rows[i * len(rows) // count] for i in range(count)]
            latencies = []
            for row in selected:
                begin = time.perf_counter()
                detect(connection, row["text"])
                latencies.append((time.perf_counter() - begin) * 1000)
            result = dict(p50_ms=percentile(latencies, .50), p95_ms=percentile(latencies, .95),
                          samples=count, sample_ms=latencies)
        else:
            connection.execute("SET anofox_pii_enabled_types=''")
            values = workload(100 if args.quick else 10000)
            connection.execute("CREATE TABLE pii_workload(id INTEGER, email VARCHAR, note VARCHAR)")
            connection.executemany("INSERT INTO pii_workload VALUES (?, ?, ?)", values)
            begin = time.perf_counter()
            cursor = connection.execute("SELECT * FROM pii_scan_table('pii_workload', 'email,note')")
            columns = [d[0] for d in cursor.description]
            scan = [dict(zip(columns, row)) for row in cursor.fetchall()]
            elapsed = time.perf_counter() - begin
            if not scan or any(r["status"] != "scanned" or r["values_scanned"] != len(values) for r in scan):
                raise RuntimeError(f"Incomplete PII scan: {scan}")
            result = dict(seconds=elapsed, rows=len(values), seed=20261206, scan=scan,
                          workload_sha256=hashlib.sha256(json.dumps(values, ensure_ascii=False).encode()).hexdigest())
    result.update(status=require_loaded(connection), peak_rss_bytes=peak_rss(), threads=args.threads,
                  loaded_plugins=loaded_plugins(), duckdb_version=duckdb.__version__,
                  ner_cache_size=cache_size, system_load_before=load_before, system_load_after=os.getloadavg())
    result["extension_version"] = connection.execute(
        "SELECT extension_version FROM duckdb_extensions() WHERE extension_name='anofox_tabular'").fetchone()[0]
    args.out.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")


def runtime_manifest(extension, plugins):
    # Exempt only the OS/compiler C/C++ runtime. A library under /usr/lib can
    # still be a deployment dependency (OpenVINO, TBB, libpostal, ...).
    system = re.compile(r"^(linux-vdso|ld-linux|lib(c|m|pthread|dl|rt|gcc_s|stdc\+\+|resolv|util)\.)")
    seen, pending, files = set(), [str(extension), *plugins], []
    while pending:
        path = Path(pending.pop()).resolve()
        if path in seen:
            continue
        seen.add(path)
        files.append(dict(path=str(path), bytes=path.stat().st_size, sha256=sha256(path)))
        proc = subprocess.run(["ldd", str(path)], capture_output=True, text=True, check=True)
        if "not found" in proc.stdout:
            raise RuntimeError(proc.stdout)
        for line in proc.stdout.splitlines():
            name = Path(line.strip().split()[0]).name
            if system.match(name):
                continue
            match = re.search(r"(?:=>\s+)?(/\S+)", line)
            if match:
                pending.append(match[1])
    return files


def main(args):
    import psutil
    CACHE.mkdir(parents=True, exist_ok=True)
    corpus, rows, provenance, digest = prepare(args.model, args.quick)
    cores = len(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else os.cpu_count()
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
    work = CACHE / "runs" / f"{stamp}-{args.model}"
    work.mkdir(parents=True)
    measurements = []

    def measure(phase, threads):
        path = work / f"{phase}-{threads}.json"
        command = [sys.executable, str(Path(__file__).resolve()), "--worker", phase, "--model", args.model,
                   "--threads", str(threads), "--corpus", str(corpus), "--out", str(path)]
        if args.quick:
            command.append("--quick")
        print(f"{args.model}: {phase}, threads={threads}", flush=True)
        with path.with_suffix(".log").open("w") as log:
            subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True)
        data = json.loads(path.read_text())
        measurements.append(data)
        return data

    cold = measure("cold", 1)
    performance, accuracy, reference = {}, None, None
    for name, threads in (("one", 1), ("all", cores)):
        throughput = measure("throughput", threads)
        latency = measure("latency", threads)
        performance[name] = {k: throughput[k] for k in ("threads", "seconds", "texts", "texts_per_second", "peak_rss_bytes")}
        performance[name].update({k: latency[k] for k in ("p50_ms", "p95_ms", "samples", "sample_ms")})
        performance[name]["latency_peak_rss_bytes"] = latency["peak_rss_bytes"]
        performance[name]["system_load_before"] = throughput["system_load_before"]
        performance[name]["system_load_after"] = throughput["system_load_after"]
        if accuracy is None:
            accuracy, reference = throughput["accuracy"], throughput["raw_predictions"]
        elif throughput["raw_predictions"] != reference:
            raise RuntimeError("Predictions differ between one/all threads; inspect cached references")
    pii = measure("pii", cores)
    model_dir = Path(cold["status"]["model_path"]).parent
    assets = [dict(name=p.name, bytes=p.stat().st_size, sha256=sha256(p)) for p in sorted(model_dir.iterdir()) if p.is_file()]
    required = ({"model.q8_0.safetensors", "vocab.txt", "config.json"}
                if cold["status"].get("backend") == "ggml" else {"model_quantized.onnx", "tokenizer.json"})
    if not required.issubset({a["name"] for a in assets}):
        raise RuntimeError("Model assets missing")
    libraries = runtime_manifest(extension_path(), sorted({p for m in measurements for p in m["loaded_plugins"]}))
    cpu_info = Path("/proc/cpuinfo").read_text() if Path("/proc/cpuinfo").exists() else ""
    cpu = next((line.split(":", 1)[1].strip() for line in cpu_info.splitlines() if line.startswith("model name")), platform.processor())
    result = dict(
        schema_version=1, model=args.model, backend_label=args.backend_label, created_at=stamp,
        protocol=dict(version=1, quick=args.quick, corpus_sha256=digest,
                      ner_cache_size=dict(cold=10000, throughput=10000, latency=0, pii=10000),
                      corpus_types="NAME,ORGANIZATION,LOCATION,MISC", pii_types="default",
                      min_confidence=.5, latency_samples=20 if args.quick else 200,
                      pii_rows=100 if args.quick else 10000, pii_seed=20261206, offsets="unicode_characters"),
        machine=dict(cpu=cpu, logical_cores=os.cpu_count(), available_cores=cores, physical_cores=psutil.cpu_count(logical=False),
                     ram_bytes=psutil.virtual_memory().total, os=platform.platform(), python=platform.python_version(),
                     duckdb_version=cold["duckdb_version"], extension_version=cold["extension_version"],
                     git_sha=subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
                     source_tree_sha=subprocess.check_output(["git", "rev-parse", "HEAD:src"], cwd=ROOT, text=True).strip(),
                     harness_files={p.name: sha256(p) for p in sorted(Path(__file__).parent.glob("*.py"))},
                     environment={k: os.environ[k] for k in ("OMP_NUM_THREADS", "DNNL_MAX_CPU_ISA", "OPENVINO_LOG_LEVEL") if k in os.environ}),
        corpus=provenance, accuracy=accuracy, performance=performance, cold=cold, pii=pii, raw_predictions=reference,
        resources=dict(peak_rss_bytes=max(m["peak_rss_bytes"] for m in measurements),
                       download_bytes=sum(a["bytes"] for a in assets if a["name"] in required),
                       downloaded_this_run_bytes=0, disk_bytes=sum(a["bytes"] for a in assets), model_assets=assets,
                       runtime_bytes=sum(f["bytes"] for f in libraries), runtime_files=libraries),
    )
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False) + "\n")
    print(f"Wrote {args.out}; raw predictions and measurement logs: {work}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, required=True)
    parser.add_argument("--backend-label", default="openvino")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--quick", action="store_true")
    parser.add_argument("--worker", choices=("cold", "throughput", "latency", "pii"), help=argparse.SUPPRESS)
    parser.add_argument("--threads", type=int, default=1, help=argparse.SUPPRESS)
    parser.add_argument("--corpus", type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.worker:
        worker(args)
    else:
        main(args)
