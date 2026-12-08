#!/usr/bin/env python3
"""Original pinned PyTorch fp32 predictions through the compiled public span path.

Run with the locked tools/export_ner uv project (CPU PyTorch). The ordinary bench
project and gates do not need torch. Raw corpora/predictions remain in the cache.
"""
import argparse
import gzip
import hashlib
import json
import os
import subprocess
import sys
import time
from contextlib import contextmanager
from datetime import datetime, timezone
from pathlib import Path

from corpus import CACHE, sha256
from metrics import evaluate
from runtime import ROOT, entities


def agreement(reference_rows, candidate_rows):
    """Entity micro F1: treat fp32 public predictions as gold, ignore confidence."""
    fields = ("id", "dataset", "language", "text", "gold")
    if len(reference_rows) != len(candidate_rows) or any(
        any(r[field] != c[field] for field in fields) for r, c in zip(reference_rows, candidate_rows)
    ):
        raise ValueError("Corpus mismatch in fidelity predictions (ids, order, text or gold)")
    return evaluate([dict(row, gold=row["predicted"]) for row in reference_rows],
                    [row["predicted"] for row in candidate_rows])


def read_raw(result, cache):
    """Locate by checksum; paths alone are not evidence of comparable predictions."""
    expected = result["raw_predictions"]["sha256"]
    hint = result["raw_predictions"].get("cache_relative_path")
    paths = ([cache / hint] if hint else []) + sorted((cache / "runs").glob("**/*.jsonl.gz"))
    for path in paths:
        if path.is_file() and sha256(path) == expected:
            with gzip.open(path, "rt", encoding="utf-8") as stream:
                rows = [json.loads(line) for line in stream]
            corpus = [{k: v for k, v in row.items() if k != "predicted"} for row in rows]
            digest = hashlib.sha256("".join(json.dumps(row, ensure_ascii=False, sort_keys=True) + "\n"
                                            for row in corpus).encode()).hexdigest()
            if digest != result["protocol"]["corpus_sha256"]:
                raise ValueError(f"Corpus hash mismatch: {path}")
            if len({row["id"] for row in rows}) != len(rows):
                raise ValueError(f"Duplicate sentence ids: {path}")
            return rows
    raise ValueError(f"Raw predictions with SHA-256 {expected} missing from {cache}; restore the run cache")


def write_raw(path, rows):
    with path.open("wb") as stream:
        with gzip.GzipFile(filename="", fileobj=stream, mode="wb", mtime=0) as compressed:
            for row in rows:
                compressed.write((json.dumps(row, ensure_ascii=False, sort_keys=True, allow_nan=False) + "\n").encode())


@contextmanager
def replay_process(helper, source, model_name, weights, log):
    command = [str(helper), str(source / "vocab.txt"), str(source / "config.json")]
    if weights:
        command.extend([model_name, str(weights)])
    with log.open("w") as errors:
        process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                   stderr=errors, text=True, encoding="utf-8")
        def request(row):
            process.stdin.write(json.dumps(row, ensure_ascii=False, allow_nan=False) + "\n")
            process.stdin.flush()
            line = process.stdout.readline()
            if not line:
                raise RuntimeError(f"Reference replay terminated; see {log}")
            output = json.loads(line)
            if output["id"] != row["id"]:
                raise ValueError("Replay sentence id mismatch")
            return output
        try:
            yield request
            process.stdin.close()
            if process.wait(timeout=30):
                raise RuntimeError(f"Reference replay failed; see {log}")
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=30)
            process.stdout.close()
            if not process.stdin.closed:
                process.stdin.close()


def validate_metadata(baseline, other):
    for key in ("schema_version", "model", "protocol"):
        if baseline[key] != other[key]:
            raise ValueError(f"Incomparable {key} in reference inputs")


def generate(args, baseline, baseline_rows, candidates):
    # The exporter owns source revisions and deterministic CPU fp32 setup.
    sys.path.insert(0, str(ROOT / "tools/export_ner"))
    from common import MODELS, load_source
    import torch
    import transformers

    model_name = baseline["model"]
    model, tokenizer, source = load_source(model_name)
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
    work = args.cache_dir / "runs" / f"{stamp}-reference-fp32-{model_name}"
    work.mkdir(parents=True)
    control = next(((data, rows) for data, rows in candidates if data.get("backend_label") == "ggml"), None)
    weights = None
    if control:
        weights = args.weights or Path.home() / ".cache/anofox-ner-models" / model_name / "model.q8_0.safetensors"
        expected = next(asset["sha256"] for asset in control[0]["resources"]["model_assets"]
                        if asset["name"] == "model.q8_0.safetensors")
        if sha256(weights) != expected:
            raise ValueError("Control weights differ from candidate benchmark weights")
    start = time.monotonic()
    predictions = []
    tokenizer_checks = 0
    tokenizer_differences = []
    with replay_process(args.helper, source, model_name, weights, work / "replay.log") as replay:
        for i, row in enumerate(baseline_rows):
            request = {"id": row["id"], "text": row["text"]}
            prepared = replay(request)
            # Compare tokenization for provenance, but feed the extension's IDs:
            # its existing splitting rules are part of the public output contract.
            if len(prepared["windows"]) == 1:
                source_ids = tokenizer(row["text"], truncation=False)["input_ids"]
                if source_ids != prepared["windows"][0]["ids"]:
                    tokenizer_differences.append(row["id"])
                tokenizer_checks += 1
            logits = []
            for window in prepared["windows"]:
                ids = torch.tensor([window["ids"]], dtype=torch.long)
                inputs = dict(input_ids=ids, attention_mask=torch.ones_like(ids))
                if model.config.model_type == "bert":
                    inputs["token_type_ids"] = torch.zeros_like(ids)
                with torch.inference_mode():
                    logits.append(model(**inputs).logits.flatten().tolist())
            output = replay(dict(request, logits=logits))
            predictions.append(dict(row, predicted=entities(row["text"], output["predicted_bytes"])))
            if control:
                output = replay(dict(request, control=True))
                actual = entities(row["text"], output["predicted_bytes"])
                keys = lambda es: {(e["type"], e["start"], e["end"]) for e in es}
                if keys(actual) != keys(control[1][i]["predicted"]):
                    raise ValueError(f"Public span replay does not reproduce ggml candidate: {row['id']}")
            if (i + 1) % 500 == 0:
                print(f"{model_name}: {i + 1}/{len(baseline_rows)}, {time.monotonic() - start:.1f}s", flush=True)
    raw = work / "predictions.jsonl.gz"
    write_raw(raw, predictions)
    sources = [ROOT / "src/anofox_ner.cpp", ROOT / "src/include/anofox_ner.hpp",
               *sorted((ROOT / "src").glob("anofox_pii*.cpp")), ROOT / "src/include/anofox_pii.hpp",
               Path(__file__), Path(__file__).with_name("reference_replay.cpp"), ROOT / "tools/export_ner/common.py"]
    result = dict(
        schema_version=1, model=model_name, backend_label="pytorch-fp32", created_at=stamp,
        protocol=baseline["protocol"], corpus=baseline["corpus"],
        accuracy=evaluate(predictions, [row["predicted"] for row in predictions]),
        raw_predictions=dict(sha256=sha256(raw), format="jsonl.gz", cache_relative_path=str(raw.relative_to(args.cache_dir))),
        source=dict(repository=MODELS[model_name][0], revision=MODELS[model_name][1],
                    files={p.name: sha256(p) for p in sorted(source.iterdir()) if p.is_file()}),
        replay=dict(helper_sha256=sha256(args.helper), files={str(p.relative_to(ROOT)): sha256(p) for p in sources},
                    ggml_control_sentences=len(predictions) if control else 0,
                    ggml_control_sha256=control[0]["raw_predictions"]["sha256"] if control else None,
                    original_tokenizer_checks=tokenizer_checks,
                    original_tokenizer_differences=tokenizer_differences),
        execution=dict(torch_version=torch.__version__, transformers_version=transformers.__version__,
                       device="cpu", dtype="float32", attention="eager", threads=1,
                       deterministic=True, seconds=time.monotonic() - start),
        agreements={},
    )
    return result, predictions


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", type=Path, required=True)
    parser.add_argument("--candidate", type=Path, action="append", default=[])
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--cache-dir", type=Path, default=CACHE)
    parser.add_argument("--helper", type=Path, default=ROOT / "build/release/extension/anofox_tabular/anofox_ner_reference")
    parser.add_argument("--weights", type=Path, help="Cached ggml weights for the full-corpus replay control")
    parser.add_argument("--reuse", action="store_true", help="Reuse --out's fp32 predictions; compute agreement for new candidate hashes")
    args = parser.parse_args()
    os.environ["DATAZOO_DISABLE_TELEMETRY"] = "1"
    os.environ["HF_HUB_OFFLINE"] = "1"
    os.environ["TRANSFORMERS_OFFLINE"] = "1"
    try:
        baseline = json.loads(args.baseline.read_text())
        baseline_rows = read_raw(baseline, args.cache_dir)
        candidates = []
        for path in args.candidate:
            data = json.loads(path.read_text())
            validate_metadata(baseline, data)
            candidates.append((data, read_raw(data, args.cache_dir)))
            agreement(baseline_rows, candidates[-1][1])  # validates alignment before inference
        if args.reuse:
            result = json.loads(args.out.read_text())
            validate_metadata(baseline, result)
            if result["backend_label"] != "pytorch-fp32":
                raise ValueError("Cannot reuse a non-fp32 reference")
            predictions = read_raw(result, args.cache_dir)
        else:
            result, predictions = generate(args, baseline, baseline_rows, candidates)
        for data, rows in [(baseline, baseline_rows), *candidates]:
            result["agreements"][data["raw_predictions"]["sha256"]] = dict(
                reference_sha256=result["raw_predictions"]["sha256"], backend_label=data.get("backend_label"),
                **agreement(predictions, rows))
        args.out.parent.mkdir(parents=True, exist_ok=True)
        temporary = args.out.with_suffix(".tmp")
        temporary.write_text(json.dumps(result, indent=2, ensure_ascii=False, allow_nan=False) + "\n")
        temporary.replace(args.out)
        print(f"Wrote {args.out}; fp32 F1={result['accuracy']['overall']['f1']:.12f}", flush=True)
    except (ValueError, KeyError, OSError, RuntimeError) as error:
        parser.exit(2, f"Reference generation failed: {error}\n")


if __name__ == "__main__":
    main()
