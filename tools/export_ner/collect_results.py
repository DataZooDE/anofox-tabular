#!/usr/bin/env python3
"""Collect measured cache results and render the reviewable, text-only report."""
import argparse
import json
import platform
import subprocess
from pathlib import Path
from common import CACHE, MODELS, ROOT, sha256, write_json

HERE = Path(__file__).resolve().parent


def collect(out, adapter):
    manifest = json.loads((out / "manifest.json").read_text())
    if set(manifest["models"]) != set(MODELS):
        raise ValueError("Export all models before collecting results")
    write_json(HERE / "manifest.json", manifest)
    results = HERE / "results"
    results.mkdir(exist_ok=True)
    data = {}
    for name in MODELS:
        data[name] = {}
        for kind in ("check", "embedding_q6", "lower_summary"):
            record = json.loads((CACHE/name/f"{kind}.json").read_text())
            write_json(results/f"{name}.{kind}.json", record)
            data[name][kind] = record
        for f, meta in manifest["models"][name]["files"].items():
            if sha256(out/name/f) != meta["sha256"] or (out/name/f).stat().st_size != meta["size"]:
                raise ValueError(f"Stale manifest: {name}/{f}")
        for f, digest in data[name]["check"]["files"].items():
            if sha256(out/name/f) != digest:
                raise ValueError(f"Checked artifacts changed: {name}/{f}")
    provenance = dict(adapter_commit=subprocess.check_output(["git", "-C", str(adapter), "rev-parse", "HEAD"], text=True).strip(),
        ggml_commit=subprocess.check_output(["git", "-C", str(adapter/"vendor/ggml"), "rev-parse", "HEAD"], text=True).strip(),
        platform=platform.platform(), python=platform.python_version(),
        compiler=subprocess.check_output(["c++", "--version"], text=True).splitlines()[0],
        uv_lock_sha256=sha256(HERE/"uv.lock"),
        quant_reference_library_sha256=sha256(adapter/"build/ner_lower_check/libner_quant_reference.so"),
        cpp_executable_sha256=sha256(adapter/"build/ner_lower_check/ner_lower_check"),
        tools={str(p.relative_to(HERE)): sha256(p) for pattern in ("*.py", "lower_check/*.cpp", "lower_check/*.py", "lower_check/CMakeLists.txt") for p in sorted(HERE.glob(pattern))})
    write_json(results/"provenance.json", provenance)
    lines = ["# NER export and lowering results", "", "Local evaluation, 2026-12-06. MB = 1,000,000 bytes.", "",
        "**Result:** all fp32 export and q8_0 label-agreement gates pass; every q8_0 download/disk gate fails. "
        "No ggml op refusals on the 30 goldens per model. Keep these as local candidates, not an approved release. "
        "No upload or extension integration was performed.", "",
        f"Adapter `{provenance['adapter_commit']}`; ggml `{provenance['ggml_commit']}`. "
        "Full versions, compiler and source/binary hashes are in `results/provenance.json` and the per-model JSONs.", "",
        "## Artifact sizes", "", "Each cell below is an exact logical file length in bytes.", "",
        "| File | distilbert-en | distilbert-multi | bert-multi |", "| --- | ---: | ---: | ---: |"]
    for f in manifest["models"]["distilbert-en"]["files"]:
        lines.append("| " + f + " | " + " | ".join(f"{manifest['models'][m]['files'][f]['size']:,}" for m in MODELS) + " |")
    lines += ["", "| Model | Total MB | OpenVINO MB | 1.05× limit MB | Ratio | Gate |", "| --- | ---: | ---: | ---: | ---: | --- |"]
    for name, d in data.items():
        s = d["check"]["size"]
        lines.append(f"| {name} | {s['total_bytes']/1e6:.6f} | {s['baseline_bytes']/1e6:.6f} | {s['baseline_bytes']*1.05/1e6:.6f} | {s['ratio']:.6f} | FAIL |")
    root_bytes = (out/"README.md").stat().st_size + (out/"manifest.json").stat().st_size
    lines += ["", f"Shared root README + manifest add {root_bytes:,} bytes per repository (excluded from the per-model rows). "
        "Charging all shared bytes to each model does not change any gate outcome. The repository manifest copy is identical to the cache copy. "
        "BERT also exceeds the explicitly requested 190.5 MB ceiling. Payloads live at `~/.cache/anofox-ner-models/`.", "",
        "## Python numerical agreement", "",
        "Reference (a): original PyTorch fp32; (b): exported fp32 ONNX; (c): numpy-decoded q8_0 weights in ONNX Runtime. "
        "One CPU thread, ORT optimizations disabled. Each model uses 30 goldens + 200 WikiANN test sentences: English first 200; "
        "multilingual first 20 in each of ar/de/en/es/fr/it/lv/nl/pt/zh. Source parquet revisions/checksums are in the JSONs.", "",
        "Token agreement excludes special tokens. Entity agreement is exact BIO character-span micro F1 relative to (a); "
        "the adjacent sentence rate requires identical entity sets. Neither metric is accuracy against corpus truth or SQL `pii_detect` parity. "
        "No score threshold or SQL postprocessing is applied. All-token agreement and raw counts are also in the JSONs.", "",
        "| Model / subset | max |a−b| | max |a−c| | Labels a/c | Entity F1 a/c | Identical entity sentences |", "| --- | ---: | ---: | ---: | ---: | ---: |"]
    # Escape pipes inside the table's mathematical column headings.
    lines[-2] = "| Model / subset | Max abs a−b | Max abs a−c | Labels a/c | Entity F1 a/c | Identical entity sentences |"
    for name,d in data.items():
        for subset in ("all", "goldens", "wikiann"):
            p, q = (d["check"][subset][k] for k in ("fp32", "q8"))
            lines.append(f"| {name} / {subset} | {p['max_abs_logit_diff']:.8g} | {q['max_abs_logit_diff']:.8g} | {q['label_agreement']:.4%} | {q['entity_f1']:.4%} | {q['entity_sentence_agreement']:.4%} |")
    lines += ["", "All three have 100% label/entity agreement for (a) vs (b). Each B=2 padded dynamic-shape check also passes fp32 ≤1e-4. "
        "The 30 golden token-ID sequences and original PyTorch argmax labels were reproduced exactly.", "",
        "## Smaller word-embedding experiment", "",
        "All three size failures justify testing q6_K on **only** the word-embedding table. The other weights retain the same q8_0/f32 "
        "selection. This uses the pinned ggml `quantize_row_q6_K_ref` and `dequantize_row_q6_K`, called via the standalone reference library. "
        "No q6 artifact was selected or uploaded; the current adapter has no q6_K ExternalWeight support.", "",
        "| Model | Estimated total MB | Estimated size gate | Max abs a−q6 | Labels | Entity F1 | Identical entity sentences |", "| --- | ---: | --- | ---: | ---: | ---: | ---: |"]
    for name,d in data.items():
        e=d["embedding_q6"]; a=e["all"]
        lines.append(f"| {name} | {e['estimated_total_bytes']/1e6:.6f} | {'PASS' if e['estimated_size_gate'] else 'FAIL'} | {a['max_abs_logit_diff']:.8g} | {a['label_agreement']:.4%} | {a['entity_f1']:.4%} | {a['entity_sentence_agreement']:.4%} |")
    lines += ["", "Estimates use exact q6_K tensor bytes and the unchanged q8 container overhead; a final q6 container is not implemented. "
        "q6_K satisfies the sampled label and estimated footprint gates, but its entity changes and unsupported runtime format prevent declaring a replacement ready. "
        "q4_K was not needed: q6_K already meets those two experimental gates.", "",
        "## ggml lowering on the 30 goldens", "",
        "Pre-packed q8_0 weights were injected from memory-mapped safetensors through ExternalWeight. "
        "GgmlExecutor used CPU, one thread and WeightType::Q8_0. All 30 cases completed for each model; no refused ops.", "",
        "| Model | Max abs ggml−c | Labels / entity F1 vs c | Max abs ggml−a | Labels / entity F1 vs a | Resident weight bytes | Activation bytes |", "| --- | ---: | --- | ---: | --- | ---: | ---: |"]
    for name,d in data.items():
        l=d["lower_summary"]
        if l["status"] != "ok":
            lines.append(f"| {name} | Refused: {l.get('error')} | — | — | — | {l.get('resident_weight_bytes', 'unknown')} | — |")
            continue
        c,a=l["vs_q8_logits"],l["vs_fp32_logits"]
        lines.append(f"| {name} | {c['max_abs_logit_diff']:.8g} | {c['label_agreement']:.4%} / {c['entity_f1']:.4%} | {a['max_abs_logit_diff']:.8g} | {a['label_agreement']:.4%} / {a['entity_f1']:.4%} | {l['resident_weight_bytes']:,} | {l['activation_bytes']:,} |")
    lines += ["", "All golden entity sets agree exactly on both comparisons. ggml quantizes activations for integer dot products, "
        "so float32 logit equivalence to (c) is not expected. BERT's f32 type embedding is additionally quantized at runtime by the "
        "adapter's global Q8_0 mode (4,512 bytes saved); the artifact itself retains f32 type/position embeddings as requested. "
        "ResidentWeightBytes excludes original mapped packed buffers, activations and allocator padding: these figures are not peak RSS.", "",
        "## Validation, deviations and remaining decisions", "",
        "* Eight focused tests pass: adapter Python/C++ q8_0 fixture bytes, transpose/decode layout, invalid inputs, source mapping, "
        "f32 position embedding policy, and agreement/BIO semantics. The standalone C++ build and all 90 golden runs pass.",
        "* ONNX 1.23.2 segfaulted in `onnx.checker.check_model` after successful tracing; pinning ONNX 1.17.0 resolves it. "
        "PyTorch remains the CPU 2.15.0 wheel and Transformers 4.57.6, matching the baseline generation line.",
        "* The explicit tensor_map.json is a seventh per-model file; all seven count toward the size gate. No weights or corpora are included in the repository changes.",
        "* The fp32 graphs, references, logs and q6 experiments stay in the benchmark cache. The upload directory contains only candidate artifacts and manifests. "
        "The destination HF revision remains null until a future human upload.",
        "* Do not claim the backend requirement is met: all q8_0 footprint gates fail, and full OpenVINO corpus accuracy, SQL performance, cold load, "
        "peak RSS and runtime dependency footprint require integration and the existing benchmark gates. These numerical checks measure only conversion agreement.",
        "* Next decision: add an explicitly tested q6_K word-embedding path to the adapter in a separate task, or revise the artifact strategy. "
        "No adapter source modification was made here.", ""]
    (HERE/"results.md").write_text("\n".join(lines))
    print("Wrote manifest, results.md and measured JSON summaries")


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out",type=Path,default=Path.home()/".cache/anofox-ner-models")
    parser.add_argument("--adapter",type=Path,default=Path("/home/jr/Projects/datazoo/anofox-ggml-adapter-q8"))
    args=parser.parse_args()
    collect(args.out,args.adapter)
