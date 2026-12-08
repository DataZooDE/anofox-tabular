#!/usr/bin/env python3
"""Portable single-pass NER accuracy collector for the shipped-platform CI matrix."""
import argparse
import json
import platform
from pathlib import Path

from corpus import prepare
from metrics import evaluate
from runtime import MODELS, NER_TYPES, connect, detect, entities, require_loaded


def run(model):
    import duckdb

    _, rows, provenance, digest = prepare(model)
    connection = connect(model, threads=1, cache_size=10000)
    try:
        # NAME is the public SQL spelling of PERSON. Require a real model and
        # confidence above the dictionary fallback's 0.5.
        warmup = detect(connection, "Angela Merkel met Barack Obama in Berlin.")
        state = require_loaded(connection)
        if state["backend"] != "ggml" or not any(e["type"] == "NAME" and e["confidence"] > .5 for e in warmup):
            raise RuntimeError(f"ggml PERSON smoke failed: {state}, {warmup}")
        connection.execute("CREATE TABLE corpus(id INTEGER, text VARCHAR)")
        connection.executemany("INSERT INTO corpus VALUES (?, ?)", [(i, r["text"]) for i, r in enumerate(rows)])
        predictions = [None] * len(rows)
        for i, matches in connection.execute("SELECT id, pii_detect(text) FROM corpus").fetchall():
            predictions[i] = entities(rows[i]["text"], matches)
        if any(p is None for p in predictions):
            raise RuntimeError("Incomplete corpus predictions")
        return dict(
            schema_version=1, model=model, backend_label="ggml", measurement="correctness-only",
            protocol=dict(version=1, quick=False, corpus_sha256=digest, corpus_types=NER_TYPES,
                          min_confidence=.5, offsets="unicode_characters"),
            machine=dict(os=platform.platform(), duckdb_version=duckdb.__version__),
            corpus=provenance, accuracy=evaluate(rows, predictions), status=require_loaded(connection),
        )
    finally:
        connection.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    result = run(args.model)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, indent=2, ensure_ascii=False, allow_nan=False) + "\n", encoding="utf-8")
    print(f"{args.model}: overall F1={result['accuracy']['overall']['f1']:.6f}; wrote {args.out}")
