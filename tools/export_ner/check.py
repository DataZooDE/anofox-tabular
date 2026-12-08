#!/usr/bin/env python3
"""Compare original fp32, exported fp32 and numpy-dequantized packed weights."""
import argparse
import gc
import json
import sys
from pathlib import Path
from common import CACHE, MODELS, ROOT, load_source, sha256, write_json
import numpy as np


def entities(labels, offsets, special):
    """Raw BIO character spans, no SQL confidence floor or word widening; orphan I starts a span."""
    result, active = set(), None
    for label, (start, end), skip in zip(labels, offsets, special):
        if skip or start == end:
            continue
        prefix, _, kind = label.partition("-")
        if active and (not kind or prefix == "B" or kind != active[0]):
            result.add(tuple(active))
            active = None
        if kind:
            if active is None:
                active = [kind, start, end]
            else:
                active[2] = end
    if active:
        result.add(tuple(active))
    return result


def agreement(reference, candidate, records, id2label):
    counts = dict(tokens=0, matching_tokens=0, all_tokens=0, matching_all_tokens=0,
                  reference_entities=0, candidate_entities=0, matching_entities=0, exact_entity_sentences=0)
    max_diff = 0.0
    for a, b, record in zip(reference, candidate, records, strict=True):
        if a.shape != b.shape or not np.isfinite(a).all() or not np.isfinite(b).all():
            raise ValueError(f"Invalid logits for {record['id']}")
        max_diff = max(max_diff, float(np.max(np.abs(a-b))))
        x, y = a.argmax(-1).ravel(), b.argmax(-1).ravel()
        selected = np.array(record["special_tokens_mask"]) == 0
        counts["tokens"] += int(selected.sum())
        counts["matching_tokens"] += int((x[selected] == y[selected]).sum())
        counts["all_tokens"] += len(x)
        counts["matching_all_tokens"] += int((x == y).sum())
        spans = [entities([id2label[int(t)] for t in labels], record["offsets"], record["special_tokens_mask"]) for labels in (x, y)]
        counts["reference_entities"] += len(spans[0])
        counts["candidate_entities"] += len(spans[1])
        counts["matching_entities"] += len(spans[0] & spans[1])
        counts["exact_entity_sentences"] += spans[0] == spans[1]
    denom = counts["reference_entities"] + counts["candidate_entities"]
    return dict(max_abs_logit_diff=max_diff, label_agreement=counts["matching_tokens"] / counts["tokens"],
                all_token_agreement=counts["matching_all_tokens"] / counts["all_tokens"],
                entity_f1=2 * counts["matching_entities"] / denom if denom else 1.0,
                entity_sentence_agreement=counts["exact_entity_sentences"] / len(records), **counts)


def session(full=None, target=None):
    import onnxruntime as ort
    opts = ort.SessionOptions()
    opts.intra_op_num_threads = 1
    opts.inter_op_num_threads = 1
    opts.graph_optimization_level = ort.GraphOptimizationLevel.ORT_DISABLE_ALL
    if full:
        return ort.InferenceSession(str(full), opts, providers=["CPUExecutionProvider"])
    from safetensors import safe_open
    from quantize import dequantize_q8_0, dequantize_q6_k
    tensor_map = json.loads((target / "tensor_map.json").read_text())
    if tensor_map["format_version"] != 2:
        raise ValueError("Expected mixed-format tensor map version 2")
    mapping = tensor_map["initializers"]
    names, values = [], []
    with safe_open(target / "model.q8_0.safetensors", framework="numpy") as weights:
        if weights.metadata()["format"] != "anofox-ner-weights-v2":
            raise ValueError("Expected mixed-format safetensors version 2")
        for name, entry in mapping.items():
            metadata = json.loads(weights.metadata()["tensor:" + entry["key"]])
            for k in ("logical_shape", "ggml_type", "transposed"):
                if metadata[k] != entry[k]:
                    raise ValueError(f"{name}: metadata mismatch: {k}")
            a = weights.get_tensor(entry["key"])
            expected = np.float32 if entry["ggml_type"] == "f32" else np.uint8
            if a.dtype != expected:
                raise ValueError(f"{name}: unexpected safetensors dtype")
            if entry["ggml_type"] == "q8_0":
                a = dequantize_q8_0(a, entry["logical_shape"], entry["transposed"])
            elif entry["ggml_type"] == "q6_K":
                a = dequantize_q6_k(a, entry["logical_shape"], entry["transposed"])
            elif entry["ggml_type"] != "f32":
                raise ValueError(f"{name}: unsupported ggml_type")
            if list(a.shape) != entry["logical_shape"]:
                raise ValueError(f"{name}: logical shape mismatch")
            names.append(name)
            values.append(ort.OrtValue.ortvalue_from_numpy(a))
    opts.add_external_initializers(names, values)
    result = ort.InferenceSession((target / "graph.onnx").read_bytes(), opts, providers=["CPUExecutionProvider"])
    result._keepalive = (opts, values)
    return result


def corpus(name):
    golden = [json.loads(line) for line in (ROOT / f"test/data/ner_goldens/{name}.jsonl").read_text().splitlines()]
    sys.path.insert(0, str(ROOT / "bench/ner"))
    from corpus import prepare
    _, rows, provenance, _ = prepare(name)
    count = 200 if name == "distilbert-en" else 20
    wiki = [r for r in rows if r["dataset"] == "wikiann" and int(r["id"].split("/")[-1]) < count]
    assert len(wiki) == 200 and len(golden) == 30
    return golden, wiki, [p for p in provenance if p["dataset"] == "wikiann"]


def run(name, out):
    import torch
    import transformers
    import onnxruntime as ort
    model, tokenizer, _ = load_source(name)
    golden, wiki, provenance = corpus(name)
    records, pytorch_logits = [], []
    names = ["input_ids", "attention_mask"] + (["token_type_ids"] if name == "bert-multi" else [])
    for row in golden + wiki:
        enc = tokenizer(row["text"], return_tensors="pt", return_offsets_mapping=True, return_special_tokens_mask=True,
                        truncation=True, max_length=model.config.max_position_embeddings)
        offsets = enc.pop("offset_mapping")[0].tolist()
        special = enc.pop("special_tokens_mask")[0].tolist()
        if "reference" in row:
            assert enc["input_ids"][0].tolist() == row["reference"]["token_ids"]
        inputs = {n: enc[n].numpy() for n in names}
        with torch.inference_mode():
            logits = model(**{n: enc[n] for n in names}).logits.numpy()
        if "reference" in row:
            assert [model.config.id2label[int(i)] for i in logits.argmax(-1)[0]] == row["reference"]["argmax_labels"]
        records.append(dict(id=row["id"], inputs={n: a.tolist() for n, a in inputs.items()},
                            offsets=offsets, special_tokens_mask=special))
        pytorch_logits.append(logits)
    # Exercise B=2 and a padded mask, separately from the agreement corpus.
    batch = tokenizer([golden[0]["text"], "Berlin."], padding=True, return_tensors="pt")
    with torch.inference_mode():
        batch_ref = model(**{n: batch[n] for n in names}).logits.numpy()
    id2label = model.config.id2label
    del model
    gc.collect()
    fp32 = session(full=CACHE / name / "fp32.onnx")
    fp32_logits = [fp32.run(None, {n: np.array(v, np.int64) for n, v in r["inputs"].items()})[0] for r in records]
    dynamic_diff = float(np.max(np.abs(batch_ref - fp32.run(None, {n: batch[n].numpy() for n in names})[0])))
    del fp32
    gc.collect()
    quantized = session(target=out / name)
    q_logits = [quantized.run(None, {n: np.array(v, np.int64) for n, v in r["inputs"].items()})[0] for r in records]
    q_batch = quantized.run(None, {n: batch[n].numpy() for n in names})[0]
    if q_batch.shape != batch_ref.shape or not np.isfinite(q_batch).all():
        raise ValueError("Invalid dynamic-batch quantized output")
    del quantized
    result = dict(model=name, weight_format="q6_K word embeddings + q8_0 projections + f32 rest", versions=dict(torch=torch.__version__, transformers=transformers.__version__,
        onnxruntime=ort.__version__, numpy=np.__version__), corpus=provenance,
        golden_sha256=sha256(ROOT / f"test/data/ner_goldens/{name}.jsonl"), sentences=len(records),
        dynamic_batch_fp32_max_abs_diff=dynamic_diff, dynamic_batch_quantized_max_abs_diff=float(np.max(np.abs(batch_ref-q_batch))),
        files={f: sha256(out / name / f) for f in ("graph.onnx", "model.q8_0.safetensors", "tensor_map.json")})
    for subset, selection in [("all", slice(None)), ("goldens", slice(0, 30)), ("wikiann", slice(30, None))]:
        result[subset] = dict(fp32=agreement(pytorch_logits[selection], fp32_logits[selection], records[selection], id2label),
                             quantized=agreement(pytorch_logits[selection], q_logits[selection], records[selection], id2label))
    baseline = json.loads((ROOT / f"bench/ner/results/baseline_openvino_{name}.json").read_text())["resources"]
    manifest = json.loads((out / "manifest.json").read_text())
    total = manifest["models"][name]["total_bytes"]
    result["size"] = dict(total_bytes=total, baseline_bytes=baseline["download_bytes"],
                           ratio=total/baseline["download_bytes"], gate_pass=total <= 1.05 * baseline["download_bytes"])
    result["gates"] = dict(fp32=result["all"]["fp32"]["max_abs_logit_diff"] <= 1e-4 and dynamic_diff <= 1e-4,
                           labels=result["all"]["quantized"]["label_agreement"] >= .995, size=result["size"]["gate_pass"])
    write_json(CACHE / name / "check.json", result)
    # Use the same 30 goldens + 200 WikiANN cases for both Python and C++ paths.
    for r, a, c in zip(records, pytorch_logits, q_logits):
        r.update(fp32_logits=a.tolist(), quantized_logits=c.tolist())
    write_json(CACHE / name / "references.json", dict(id2label=id2label, records=records))
    write_json(CACHE / name / "lower_inputs.json", dict(id2label=id2label, records=records, golden_sentences=30))
    print(json.dumps({k: result[k] for k in ("model", "all", "gates", "size")}, indent=2), flush=True)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, required=True)
    parser.add_argument("--out", type=Path, default=Path.home() / ".cache/anofox-ner-models")
    args = parser.parse_args()
    result = run(args.model, args.out)
    raise SystemExit(0 if all(result["gates"].values()) else 1)
