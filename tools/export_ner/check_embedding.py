#!/usr/bin/env python3
"""Conditional q6_K embedding-only experiment using the adapter's vendored ggml reference.

Does not replace the q8_0 artifact: ExternalWeight currently cannot represent q6_K.
"""
import argparse
import ctypes
import gc
import json
from pathlib import Path
import numpy as np
from common import CACHE, MODELS, load_source, write_json
from check import session, agreement


def run(name, out, library):
    previous = json.loads((CACHE / name / "check.json").read_text())
    if previous["gates"]["size"] and previous["gates"]["labels"]:
        raise ValueError("Smaller embedding type is unnecessary; keep q8_0")
    model, _, _ = load_source(name)
    embedding = next(p.detach().numpy().copy() for n, p in model.named_parameters() if n.endswith("word_embeddings.weight"))
    del model
    gc.collect()
    if embedding.shape[1] % 256:
        raise ValueError("q6_K requires rows divisible by 256")
    lib = ctypes.CDLL(str(library.resolve()))
    ptr = ctypes.POINTER(ctypes.c_float)
    lib.ner_q6_bytes.argtypes = [ctypes.c_size_t]
    lib.ner_q6_bytes.restype = ctypes.c_size_t
    lib.ner_q6_roundtrip.argtypes = [ptr, ptr, ctypes.c_size_t]
    lib.ner_q6_roundtrip.restype = ctypes.c_int
    decoded = np.empty_like(embedding)
    if lib.ner_q6_roundtrip(embedding.ctypes.data_as(ptr), decoded.ctypes.data_as(ptr), embedding.size):
        raise ValueError("q6_K reference rejected shape")
    q6_bytes = lib.ner_q6_bytes(embedding.size)
    q8_bytes = embedding.size // 32 * 34
    del embedding
    refs = json.loads((CACHE / name / "references.json").read_text())
    records = refs["records"]
    id2label = {int(k): v for k, v in refs["id2label"].items()}
    inference = session(target=out/name, embedding_override=decoded)
    logits = [inference.run(None, {k: np.array(v, np.int64) for k, v in r["inputs"].items()})[0] for r in records]
    reference = [np.array(r["fp32_logits"], np.float32) for r in records]
    total = previous["size"]["total_bytes"] - q8_bytes + q6_bytes
    result = dict(model=name, type="q6_K embedding only; other weights unchanged",
        supported_by_adapter=False, selected=False, reason="WeightType/ExternalWeight have no q6_K",
        embedding_q8_bytes=q8_bytes, embedding_q6_bytes=q6_bytes,
        estimated_total_bytes=total, size_note="Exact tensor-byte delta; unchanged q8 container metadata assumed, no publishable q6 file",
        estimated_size_gate=total <= previous["size"]["baseline_bytes"] * 1.05)
    for key, sl in [("all", slice(None)), ("goldens", slice(0,30)), ("wikiann", slice(30,None))]:
        result[key] = agreement(reference[sl], logits[sl], records[sl], id2label)
    write_json(CACHE/name/"embedding_q6.json", result)
    print(json.dumps(result, indent=2), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, required=True)
    parser.add_argument("--out", type=Path, default=Path.home()/".cache/anofox-ner-models")
    parser.add_argument("--library", type=Path, required=True)
    args = parser.parse_args()
    run(args.model, args.out, args.library)
