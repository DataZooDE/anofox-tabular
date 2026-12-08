"""Matched default-thread A/B on the existing corpus and cache protocol."""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys

from corpus import prepare, sha256
from runtime import MODELS
from thread_scaling import machine


def compare(model, baseline, candidate, directory, repeats=3):
    if repeats < 3:
        raise ValueError("Interleaved A/B requires at least three repeats")
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    binaries = {"before": Path(baseline).resolve(), "after": Path(candidate).resolve()}
    binary_hashes = {name: sha256(path) for name, path in binaries.items()}
    corpus, _, _, digest = prepare(model)
    host = machine()
    samples = {name: [] for name in binaries}
    order = []
    for repeat in range(repeats):
        for name in (list(binaries) if repeat % 2 == 0 else list(reversed(binaries))):
            target = directory / f"{name}-{repeat}.json"
            env = dict(os.environ, ANOFOX_EXT_PATH=str(binaries[name]), ANOFOX_NER_PROFILE="0",
                       DATAZOO_DISABLE_TELEMETRY="1")
            for variable in ("ANOFOX_GGML_PROFILE", "TABFM_GGML_PROFILE", "ANOFOX_GGML_NO_POOL", "TABFM_GGML_NO_POOL"):
                env.pop(variable, None)
            command = [sys.executable, str(Path(__file__).with_name("run.py")), "--worker", "throughput",
                       "--model", model, "--threads", str(host["logical_cores"]), "--corpus", str(corpus),
                       "--out", str(target)]
            print(f"{model} repeat {repeat + 1}: {name}", flush=True)
            with target.with_suffix(".log").open("w") as log:
                subprocess.run(command, env=env, stdout=log, stderr=log, check=True, timeout=3600)
            log = target.with_suffix(".log").read_text()
            if "batch inference failed" in log or "Inference error" in log:
                raise RuntimeError(f"Inference fallback in {target.with_suffix('.log')}")
            samples[name].append(json.loads(target.read_text()))
            order.append(name)
    if binary_hashes != {name: sha256(path) for name, path in binaries.items()}:
        raise RuntimeError("An extension binary changed during A/B")
    rates = {name: statistics.median(sample["texts_per_second"] for sample in group)
             for name, group in samples.items()}
    result = dict(schema_version=1, model=model, repeats=repeats, order=order, machine=host,
                  protocol="bench/ner/run.py full corpus, throughput worker, cache=10000, fresh processes",
                  corpus_sha256=digest, binaries={name: str(path) for name, path in binaries.items()},
                  binary_sha256=binary_hashes, samples=samples, median_texts_per_second=rates,
                  after_over_before=rates["after"] / rates["before"],
                  passes=rates["after"] >= rates["before"])
    (directory / "summary.json").write_text(json.dumps(result, indent=2) + "\n")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", required=True, choices=MODELS)
    parser.add_argument("--baseline", required=True, type=Path)
    parser.add_argument("--candidate", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--repeats", type=int, default=3)
    args = parser.parse_args()
    result = compare(args.model, args.baseline, args.candidate, args.out, args.repeats)
    print(json.dumps({key: result[key] for key in ("model", "median_texts_per_second", "after_over_before", "passes")}, indent=2))
    sys.exit(0 if result["passes"] else 1)
