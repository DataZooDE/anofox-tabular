# NER export and lowering results

Local evaluation, 2026-12-06. MB = 1,000,000 bytes.

**Result:** all fp32 export and q8_0 label-agreement gates pass; every q8_0 download/disk gate fails. No ggml op refusals on the 30 goldens per model. Keep these as local candidates, not an approved release. No upload or extension integration was performed.

Adapter `80827c600a715c0d55d3d32cac2b9df13ccbc4e5`; ggml `d9fe7bff3d2bf4d077e25c654486d02c321734aa`. Full versions, compiler and source/binary hashes are in `results/provenance.json` and the per-model JSONs.

## Artifact sizes

Each cell below is an exact logical file length in bytes.

| File | distilbert-en | distilbert-multi | bert-multi |
| --- | ---: | ---: | ---: |
| LICENSE | 10,280 | 10,334 | 10,334 |
| README.md | 1,012 | 1,019 | 995 |
| config.json | 2,381 | 2,375 | 2,654 |
| graph.onnx | 126,664 | 126,664 | 215,299 |
| model.q8_0.safetensors | 70,632,548 | 144,522,236 | 189,911,804 |
| tensor_map.json | 33,313 | 33,314 | 63,319 |
| vocab.txt | 213,450 | 995,526 | 995,526 |

| Model | Total MB | OpenVINO MB | 1.05× limit MB | Ratio | Gate |
| --- | ---: | ---: | ---: | ---: | --- |
| distilbert-en | 71.019648 | 66.441657 | 69.763740 | 1.068902 | FAIL |
| distilbert-multi | 145.691468 | 138.279191 | 145.193151 | 1.053604 | FAIL |
| bert-multi | 191.199931 | 181.414785 | 190.485524 | 1.053938 | FAIL |

Shared root README + manifest add 4,765 bytes per repository (excluded from the per-model rows). Charging all shared bytes to each model does not change any gate outcome. The repository manifest copy is identical to the cache copy. BERT also exceeds the explicitly requested 190.5 MB ceiling. Payloads live at `~/.cache/anofox-ner-models/`.

## Python numerical agreement

Reference (a): original PyTorch fp32; (b): exported fp32 ONNX; (c): numpy-decoded q8_0 weights in ONNX Runtime. One CPU thread, ORT optimizations disabled. Each model uses 30 goldens + 200 WikiANN test sentences: English first 200; multilingual first 20 in each of ar/de/en/es/fr/it/lv/nl/pt/zh. Source parquet revisions/checksums are in the JSONs.

Token agreement excludes special tokens. Entity agreement is exact BIO character-span micro F1 relative to (a); the adjacent sentence rate requires identical entity sets. Neither metric is accuracy against corpus truth or SQL `pii_detect` parity. No score threshold or SQL postprocessing is applied. All-token agreement and raw counts are also in the JSONs.

| Model / subset | Max abs a−b | Max abs a−c | Labels a/c | Entity F1 a/c | Identical entity sentences |
| --- | ---: | ---: | ---: | ---: | ---: |
| distilbert-en / all | 2.1457672e-05 | 0.13519955 | 99.8298% | 99.0991% | 97.8261% |
| distilbert-en / goldens | 6.9141388e-06 | 0.13375211 | 100.0000% | 100.0000% | 100.0000% |
| distilbert-en / wikiann | 2.1457672e-05 | 0.13519955 | 99.8140% | 99.0113% | 97.5000% |
| distilbert-multi / all | 1.9788742e-05 | 0.28495145 | 99.9367% | 99.1690% | 99.1304% |
| distilbert-multi / goldens | 8.5234642e-06 | 0.084663391 | 100.0000% | 100.0000% | 100.0000% |
| distilbert-multi / wikiann | 1.9788742e-05 | 0.28495145 | 99.9307% | 98.9474% | 99.0000% |
| bert-multi / all | 2.7418137e-05 | 0.34988415 | 99.9684% | 99.8639% | 99.5652% |
| bert-multi / goldens | 1.1444092e-05 | 0.11560678 | 100.0000% | 100.0000% | 100.0000% |
| bert-multi / wikiann | 2.7418137e-05 | 0.34988415 | 99.9653% | 99.8279% | 99.5000% |

All three have 100% label/entity agreement for (a) vs (b). Each B=2 padded dynamic-shape check also passes fp32 ≤1e-4. The 30 golden token-ID sequences and original PyTorch argmax labels were reproduced exactly.

## Smaller word-embedding experiment

All three size failures justify testing q6_K on **only** the word-embedding table. The other weights retain the same q8_0/f32 selection. This uses the pinned ggml `quantize_row_q6_K_ref` and `dequantize_row_q6_K`, called via the standalone reference library. No q6 artifact was selected or uploaded; the current adapter has no q6_K ExternalWeight support.

| Model | Estimated total MB | Estimated size gate | Max abs a−q6 | Labels | Entity F1 | Identical entity sentences |
| --- | ---: | --- | ---: | ---: | ---: | ---: |
| distilbert-en | 65.626392 | PASS | 0.28363204 | 99.8298% | 99.2926% | 98.2609% |
| distilbert-multi | 123.455726 | PASS | 0.52873349 | 99.9367% | 99.0291% | 99.1304% |
| bert-multi | 168.964189 | PASS | 0.44408321 | 99.9684% | 99.4565% | 99.5652% |

Estimates use exact q6_K tensor bytes and the unchanged q8 container overhead; a final q6 container is not implemented. q6_K satisfies the sampled label and estimated footprint gates, but its entity changes and unsupported runtime format prevent declaring a replacement ready. q4_K was not needed: q6_K already meets those two experimental gates.

## ggml lowering on the 30 goldens

Pre-packed q8_0 weights were injected from memory-mapped safetensors through ExternalWeight. GgmlExecutor used CPU, one thread and WeightType::Q8_0. All 30 cases completed for each model; no refused ops.

| Model | Max abs ggml−c | Labels / entity F1 vs c | Max abs ggml−a | Labels / entity F1 vs a | Resident weight bytes | Activation bytes |
| --- | ---: | --- | ---: | --- | ---: | ---: |
| distilbert-en | 0.20748329 | 100.0000% / 100.0000% | 0.27169991 | 100.0000% / 100.0000% | 70,608,276 | 258,048 |
| distilbert-multi | 0.27349061 | 100.0000% / 100.0000% | 0.25278029 | 100.0000% / 100.0000% | 144,497,892 | 423,936 |
| bert-multi | 0.27539825 | 100.0000% / 100.0000% | 0.39100504 | 100.0000% / 100.0000% | 189,860,676 | 423,936 |

All golden entity sets agree exactly on both comparisons. ggml quantizes activations for integer dot products, so float32 logit equivalence to (c) is not expected. BERT's f32 type embedding is additionally quantized at runtime by the adapter's global Q8_0 mode (4,512 bytes saved); the artifact itself retains f32 type/position embeddings as requested. ResidentWeightBytes excludes original mapped packed buffers, activations and allocator padding: these figures are not peak RSS.

## Validation, deviations and remaining decisions

* Eight focused tests pass: adapter Python/C++ q8_0 fixture bytes, transpose/decode layout, invalid inputs, source mapping, f32 position embedding policy, and agreement/BIO semantics. The standalone C++ build and all 90 golden runs pass.
* ONNX 1.23.2 segfaulted in `onnx.checker.check_model` after successful tracing; pinning ONNX 1.17.0 resolves it. PyTorch remains the CPU 2.15.0 wheel and Transformers 4.57.6, matching the baseline generation line.
* The explicit tensor_map.json is a seventh per-model file; all seven count toward the size gate. No weights or corpora are included in the repository changes.
* The fp32 graphs, references, logs and q6 experiments stay in the benchmark cache. The upload directory contains only candidate artifacts and manifests. The destination HF revision remains null until a future human upload.
* Do not claim the backend requirement is met: all q8_0 footprint gates fail, and full OpenVINO corpus accuracy, SQL performance, cold load, peak RSS and runtime dependency footprint require integration and the existing benchmark gates. These numerical checks measure only conversion agreement.
* Next decision: add an explicitly tested q6_K word-embedding path to the adapter in a separate task, or revise the artifact strategy. No adapter source modification was made here.
