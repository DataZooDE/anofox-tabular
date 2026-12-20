"""Phase-synchronised CLI cancellation with a hard subprocess deadline."""
import argparse
import hashlib
import platform
import json
import os
from pathlib import Path
import selectors
import signal
import subprocess
import time

ROOT = Path(__file__).resolve().parents[3]


def cancel(phase, phase_timeout, retrieval="auto"):
    if phase == "embedding":
        fixture = "SELECT i id,repeat('word ',480)||i::VARCHAR a,CAST(i AS VARCHAR) b FROM range(1000) t(i)"
        kinds = "MAP {'a':'free_text','b':'identifier'}"
    elif phase == "retrieval":
        rows = 50000 if retrieval in ("duckir", "vss") else 10000
        fixture = f"SELECT i id,'blue industrial valve' a,'replacement metal part' b FROM range({rows}) t(i)"
        kinds = "MAP {'a':'free_text','b':'free_text'}"
    elif phase == "spill":
        fixture = "SELECT i id,'shared' a,CAST(i AS VARCHAR) b FROM range(1000) t(i)"
        kinds = "MAP {'a':'identifier','b':'identifier'}"
    else:
        fixture = "SELECT i id,'shared' a,CAST(i AS VARCHAR) b FROM range(1000) t(i)"
        kinds = "MAP {'a':'identifier','b':'identifier'}"
    sql = "SET threads=8; SET anofox_tab_trace_enabled=true; SET anofox_tab_trace_level='info'; SET anofox_tab_text_auto_download=false;"
    if phase == "spill":
        sql += "SET threads=1; SET memory_limit='128MB'; CREATE TEMP TABLE pressure AS SELECT repeat('x',4096)||i::VARCHAR payload FROM range(100000) t(i);"
    sql += f"CREATE TEMP TABLE d AS {fixture}; SELECT count(*) FROM text_dedupe_clusters('d','id',['a','b'],kinds := {kinds},retrieval := '{retrieval}',threshold := 1,output := 'pairs');"
    process = subprocess.Popen([str(ROOT / "scripts/duckdb-dev.sh"), "-c", sql], cwd=ROOT,
                               env={**os.environ, "DATAZOO_DISABLE_TELEMETRY": "1"},
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, start_new_session=True)
    observed = False
    captured = bytearray()
    try:
        selector = selectors.DefaultSelector()
        selector.register(process.stderr, selectors.EVENT_READ)
        deadline = time.monotonic() + phase_timeout
        while time.monotonic() < deadline and process.poll() is None:
            if not selector.select(timeout=0.1):
                continue
            line = os.read(process.stderr.fileno(),65536)
            captured.extend(line)
            if f"phase={phase}".encode() in line:
                observed = True
                break
        selector.close()
        if not observed:
            raise AssertionError(f"{phase} phase was not observed before the enforced deadline: {captured.decode(errors='replace')}")
        started = time.monotonic()
        os.killpg(process.pid, signal.SIGINT)
        stdout, stderr = process.communicate(timeout=10)
        latency = time.monotonic() - started
        assert not stdout.strip(), (phase, "partial query output", stdout)
        captured.extend(stderr)
        captured.extend(stdout)
        assert process.returncode != 0, (phase, "query completed instead of cancelling", stdout)
        # The shell suppresses the interrupted-query message on SIGINT, but
        # returns 1 after Connection::Interrupt (signal death would be negative).
        assert process.returncode == 1, (process.returncode, captured.decode(errors="replace"))
        return {"phase": phase, "retrieval": retrieval, "latency_seconds": latency, "exit_code": process.returncode}
    finally:
        if process.poll() is None:
            os.killpg(process.pid, signal.SIGKILL)
            process.communicate(timeout=5)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--phase", choices=["strict", "scoring", "embedding", "spill", "retrieval"], action="append")
    parser.add_argument("--retrieval", choices=["auto", "exact", "duckir", "vss"], default="auto")
    parser.add_argument("--samples", type=int, default=5)
    parser.add_argument("--phase-timeout", type=float, default=120)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    results = [cancel(phase, args.phase_timeout, retrieval=args.retrieval) for phase in (args.phase or ["strict", "scoring", "embedding", "spill", "retrieval"])
               for _ in range(args.samples)]
    report = {"retrieval": args.retrieval, "samples": results, "p99_seconds": {phase: max(r["latency_seconds"] for r in results if r["phase"] == phase)
                                                  for phase in sorted({r["phase"] for r in results})},
              "percentile_note": "With five samples per phase, nearest-rank p99 is the maximum."}
    report['metadata'] = {
        'platform': platform.platform(),
        'cpu': next(line.split(':',1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines() if line.startswith('model name')),
        'head': subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip(),
        'extension_sha256': hashlib.sha256((ROOT/'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension').read_bytes()).hexdigest(),
        'model': 'granite-embedding-278m-multilingual@a9cb5338491faf32b73dd17b714a31821c021bbf/granite-f32-v1',
        'model_registry_sha256': hashlib.sha256((ROOT/'src/anofox_text_embed_registry.inc').read_bytes()).hexdigest(),
        'spill_fixture': '128MB limit, a pre-existing pressure table has actual buffer-manager swap; cancellation at preparation under spill pressure.',
        'concurrency_note': 'Other verification and scale processes may run concurrently; this is a local cancellation measurement, not an isolated throughput benchmark.'
    }
    rendered = json.dumps(report, indent=2) + "\n"
    if args.output:
        args.output.write_text(rendered)
    print(rendered, end="")


if __name__ == "__main__":
    main()
