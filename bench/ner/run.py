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
    """Lifetime high-water mark of this worker, never the parent's or current RSS."""
    try:
        if sys.platform == "win32":
            import psutil
            # psutil exposes PROCESS_MEMORY_COUNTERS.PeakWorkingSetSize in bytes.
            value = psutil.Process(os.getpid()).memory_info().peak_wset
        elif sys.platform in ("linux", "darwin"):
            import resource  # Unavailable on Windows; keep the import local.
            value = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
            if sys.platform == "linux":
                value *= 1024
        else:
            raise RuntimeError(f"Unsupported platform: {sys.platform}")
        if not math.isfinite(value) or value <= 0:
            raise ValueError(f"Invalid high-water mark: {value!r}")
        return value
    except Exception as exc:
        raise RuntimeError(f"Cannot measure worker peak RSS on {sys.platform}: {exc}") from exc


def system_load():
    if hasattr(os, "getloadavg"):
        return os.getloadavg()
    import psutil
    return psutil.getloadavg()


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


def loaded_library_paths():
    if sys.platform == "darwin":
        # psutil does not implement memory_maps on macOS. dyld includes images
        # loaded with dlopen, even when absent from the extension's load commands.
        import ctypes
        dyld = ctypes.CDLL(None)
        dyld._dyld_image_count.argtypes = []
        dyld._dyld_image_count.restype = ctypes.c_uint32
        dyld._dyld_get_image_name.argtypes = [ctypes.c_uint32]
        dyld._dyld_get_image_name.restype = ctypes.c_char_p
        paths = []
        for i in range(dyld._dyld_image_count()):
            name = dyld._dyld_get_image_name(i)
            if not name:
                raise RuntimeError(f"Cannot inventory dyld image {i}")
            paths.append(os.fsdecode(name))
        return paths
    import psutil
    return [m.path for m in psutil.Process(os.getpid()).memory_maps()]


def loaded_plugins():
    plugins = set()
    for path in loaded_library_paths():
        name = path.replace("\\", "/").rsplit("/", 1)[-1]
        if re.search(r"^(?:lib)?(?:openvino|tbb).*\.(?:so(?:\..*)?|dylib|dll)$", name, re.I):
            if not Path(path).is_file():
                raise RuntimeError(f"Loaded plugin missing from disk: {path}")
            plugins.add(path)
    return sorted(plugins)


def worker(args):
    # Imports and corpus preparation are outside cold timing; extension load is inside.
    import duckdb
    rows = [json.loads(line) for line in args.corpus.read_text(encoding="utf-8").splitlines()] if args.corpus else []
    load_before = system_load()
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
                  ner_cache_size=cache_size, system_load_before=load_before, system_load_after=system_load())
    result["extension_version"] = connection.execute(
        "SELECT extension_version FROM duckdb_extensions() WHERE extension_name='anofox_tabular'").fetchone()[0]
    args.out.write_text(json.dumps(result, indent=2, ensure_ascii=False, allow_nan=False) + "\n",
                        encoding="utf-8", newline="\n")


def inventory_output(command):
    try:
        return subprocess.run(command, capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as exc:
        raise RuntimeError(f"Runtime inventory failed ({command[0]}): {exc}") from exc


def linux_dependencies(path):
    # Preserve the Linux exemption list, including non-system libraries in /usr/lib.
    system = re.compile(r"^(linux-vdso|ld-linux|lib(c|m|pthread|dl|rt|gcc_s|stdc\+\+|resolv|util)\.)")
    output = inventory_output(["ldd", str(path)])
    if "not found" in output:
        raise RuntimeError(output)
    dependencies = []
    for line in output.splitlines():
        line = line.strip()
        if not line or system.match(Path(line.split()[0]).name):
            continue
        # Strip the trailing load address, not whitespace inside a library path.
        target = line.split("=>", 1)[-1].strip()
        target = re.sub(r"\s+\(0x[0-9a-fA-F]+\)\s*$", "", target)
        if Path(target).is_absolute():
            dependencies.append(Path(target))
        elif line != "statically linked":
            raise RuntimeError(f"Cannot resolve runtime dependency of {path}: {line}")
    if not output.strip():
        raise RuntimeError(f"Empty ldd inventory for {path}")
    return dependencies


def macos_expand(name, loader):
    if name == "@loader_path" or name.startswith("@loader_path/"):
        return loader.parent / name[len("@loader_path"):].lstrip("/")
    if name == "@executable_path" or name.startswith("@executable_path/"):
        return Path(sys.executable).resolve().parent / name[len("@executable_path"):].lstrip("/")
    return Path(name)


def macos_rpaths(path, inherited):
    output = inventory_output(["otool", "-l", str(path)])
    names = re.findall(r"cmd LC_RPATH\s+cmdsize \d+\s+path (.*?) \(offset \d+\)", output)
    return [macos_expand(name, path) for name in names] + list(inherited)


def macos_dependencies(path, rpaths):
    output = inventory_output(["otool", "-L", str(path)])
    lines = output.splitlines()
    if not lines or not lines[0].endswith(":"):
        raise RuntimeError(f"Invalid otool inventory for {path}: {output}")
    dependencies = []
    for line in lines[1:]:
        if not line.strip():
            continue
        name, separator, _ = line.strip().partition(" (compatibility version ")
        if not separator:
            raise RuntimeError(f"Cannot resolve runtime dependency of {path}: {line}")
        # These are macOS-provided libraries, often present only in the dyld cache.
        if name.startswith(("/usr/lib/", "/System/Library/")):
            continue
        candidates = ([base / name[len("@rpath/"):] for base in rpaths]
                      if name.startswith("@rpath/") else [macos_expand(name, path)])
        resolved = next((p for p in candidates if p.is_absolute() and p.is_file()), None)
        if resolved is None:
            raise RuntimeError(f"Cannot resolve runtime dependency {name} of {path}; rpaths={rpaths}")
        dependencies.append(resolved)
    return dependencies


def windows_dependencies(path, search_dirs):
    output = inventory_output(["dumpbin", "/DEPENDENTS", str(path)])
    if "Image has the following" not in output and "Summary" not in output:
        raise RuntimeError(f"Invalid dumpbin inventory for {path}: {output}")
    dependencies = []
    for name in re.findall(r"^[ \t]+([^\\/\r\n]+\.dll)[ \t]*$", output, re.I | re.M):
        name = name.strip()
        # Windows API sets are virtual DLLs; compiler runtimes match Linux's exemption.
        if re.match(r"^(?:api-ms-win-|ext-ms-win-|(?:vcruntime\d+[^.]*|msvcp\d+[^.]*|concrt\d+|ucrtbase)\.dll$)", name, re.I):
            continue
        resolved = None
        for directory in [path.parent, *search_dirs]:
            if not directory.is_dir():
                continue
            # Explicit case folding also lets the Windows contract run on Unix hosts.
            resolved = next((p for p in directory.iterdir() if p.name.casefold() == name.casefold() and p.is_file()), None)
            if resolved is not None:
                break
        if resolved is None:
            raise RuntimeError(f"Cannot resolve runtime dependency {name} of {path}; use the MSVC developer prompt and DLL PATH")
        system_root = os.environ.get("SystemRoot", os.environ.get("WINDIR"))
        if system_root and any(resolved.resolve().is_relative_to((Path(system_root) / part).resolve())
                               for part in ("System32", "SysWOW64", "WinSxS")):
            continue
        dependencies.append(resolved)
    return dependencies


def runtime_manifest(extension, plugins):
    extension = Path(extension).resolve()
    if sys.platform not in ("linux", "darwin", "win32"):
        raise RuntimeError(f"Unsupported runtime inventory platform: {sys.platform}")
    root_rpaths = macos_rpaths(extension, []) if sys.platform == "darwin" else []
    search_dirs = [extension.parent, *(Path(p).parent for p in plugins), Path(sys.executable).parent]
    if sys.platform == "win32":
        system_root = os.environ.get("SystemRoot", os.environ.get("WINDIR"))
        if system_root:
            search_dirs.append(Path(system_root) / "System32")
        search_dirs.extend(Path(p.strip('"')) for p in os.environ.get("PATH", "").split(";") if p)
    seen, pending, files = set(), [(p, root_rpaths) for p in [extension, *plugins]], []
    while pending:
        name, inherited = pending.pop()
        path = Path(name).resolve()
        if path in seen:
            continue
        seen.add(path)
        files.append(dict(path=str(path), bytes=path.stat().st_size, sha256=sha256(path)))
        rpaths = inherited
        if sys.platform == "linux":
            dependencies = linux_dependencies(path)
        elif sys.platform == "darwin":
            rpaths = macos_rpaths(path, inherited)
            dependencies = macos_dependencies(path, rpaths)
        else:
            dependencies = windows_dependencies(path, search_dirs)
        pending.extend((p, rpaths) for p in dependencies)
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
        data = json.loads(path.read_text(encoding="utf-8"))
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
    args.out.write_text(json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False) + "\n",
                        encoding="utf-8", newline="\n")
    print(f"Wrote {args.out}; raw predictions and measurement logs: {work}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, required=True)
    parser.add_argument("--backend-label", default="ggml")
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
