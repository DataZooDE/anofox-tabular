# NER mixed q6_K/q8_0 export results

Local evaluation, 2026-12-06. MB = 1,000,000 bytes.

**Gates:** download/disk PASS; Python fp32/label checks PASS; ggml token-label agreement PASS. This verifies conversion and sampled agreement, not full SQL accuracy, speed or peak RSS versus OpenVINO.

Adapter `416d5a114293d2dd4cf30c6fb82a6d2f45372c12`; ggml `d9fe7bff3d2bf4d077e25c654486d02c321734aa`. Each model uses one pre-packed q6_K word table, q8_0 Linear weights, and f32 remaining weights. Artifacts are local at `~/.cache/anofox-ner-models/`; nothing was uploaded.

## Exact artifact sizes

| File (bytes) | distilbert-en | distilbert-multi | bert-multi |
| --- | ---: | ---: | ---: |
| LICENSE | 10,280 | 10,334 | 10,334 |
| README.md | 1,027 | 1,034 | 1,010 |
| config.json | 2,381 | 2,375 | 2,654 |
| graph.onnx | 126,664 | 126,664 | 215,299 |
| model.q8_0.safetensors | 65,239,292 | 122,286,462 | 167,676,022 |
| tensor_map.json | 33,313 | 33,314 | 63,319 |
| vocab.txt | 213,450 | 995,526 | 995,526 |

| Model | Download/disk MB | OpenVINO MB | 1.05× ceiling MB | Ratio | Gate |
| --- | ---: | ---: | ---: | ---: | --- |
| distilbert-en | 65.626407 | 66.441657 | 69.763740 | 0.987730 | PASS |
| distilbert-multi | 123.455709 | 138.279191 | 145.193151 | 0.892800 | PASS |
| bert-multi | 168.964164 | 181.414785 | 190.485524 | 0.931369 | PASS |

Shared root README and manifest add 4,766 bytes. Charging all shared bytes to each model still passes the size gates. The manifest in this directory matches the cache copy.

## Numerical checks on matching samples

Both Python and ggml use 30 golden sentences plus 200 WikiANN test sentences per model. English uses the first 200 English rows; multilingual models use the first 20 rows of each of ar/de/en/es/fr/it/lv/nl/pt/zh. Dataset revisions, checksums and counts are in the check JSONs. Python reproduces the golden token IDs and original PyTorch argmax labels and also checks B=2 padded dynamic inputs.

(a) is original PyTorch fp32, (b) exported fp32 ONNX, and (c) mixed q6_K/q8_0 weights decoded independently with numpy and injected into ONNX Runtime. ORT uses one CPU thread with optimizations disabled. Primary token agreement excludes special tokens; the JSONs also include all-token agreement. Entity agreement is exact BIO `(type, start, end)` micro F1 relative to PyTorch predictions, not corpus truth. No SQL confidence filters, word widening or dictionary fallback are applied.

| Model / subset | Max abs a−b | Max abs a−c | Python labels vs a | Entity F1 vs a | Identical entity sentences |
| --- | ---: | ---: | ---: | ---: | ---: |
| distilbert-en / all | 2.1457672e-05 | 0.28363204 | 99.8298% | 99.2926% | 98.2609% |
| distilbert-en / goldens | 6.9141388e-06 | 0.17393136 | 100.0000% | 100.0000% | 100.0000% |
| distilbert-en / wikiann | 2.1457672e-05 | 0.28363204 | 99.8140% | 99.2237% | 98.0000% |
| distilbert-multi / all | 1.9788742e-05 | 0.52873349 | 99.9367% | 99.0291% | 99.1304% |
| distilbert-multi / goldens | 8.5234642e-06 | 0.24442601 | 100.0000% | 100.0000% | 100.0000% |
| distilbert-multi / wikiann | 1.9788742e-05 | 0.52873349 | 99.9307% | 98.7698% | 99.0000% |
| bert-multi / all | 2.7418137e-05 | 0.44408321 | 99.9684% | 99.4565% | 99.5652% |
| bert-multi / goldens | 1.1444092e-05 | 0.11663067 | 100.0000% | 100.0000% | 100.0000% |
| bert-multi / wikiann | 2.7418137e-05 | 0.44408321 | 99.9653% | 99.3127% | 99.5000% |

## ggml lowering

The C++ loader memory-maps the container and injects `ExternalWeight::Q6_K` for the word table. `weight_type=Q8_0` retains quantized matmuls; `gather_weight_type=F32` keeps automatic conversion off for the other Gather tables. Explicit packed types take precedence, so the word table remains q6_K. No adapter source files were changed.

| Model / subset | Max abs ggml−a | Labels vs a | Entity F1 vs a | Identical entity sentences | Max abs ggml−c |
| --- | ---: | ---: | ---: | ---: | ---: |
| distilbert-en / all | 0.3626163 | 99.6937% | 98.7766% | 96.9565% | 0.27533007 |
| distilbert-en / goldens | 0.26747274 | 100.0000% | 100.0000% | 100.0000% | 0.18055677 |
| distilbert-en / wikiann | 0.3626163 | 99.6652% | 98.6572% | 96.5000% | 0.27533007 |
| distilbert-multi / all | 0.6797626 | 99.9051% | 98.6188% | 98.6957% | 0.32584 |
| distilbert-multi / goldens | 0.40986776 | 100.0000% | 100.0000% | 100.0000% | 0.26853913 |
| distilbert-multi / wikiann | 0.6797626 | 99.8960% | 98.2517% | 98.5000% | 0.32584 |
| bert-multi / all | 0.63032103 | 99.9051% | 99.3197% | 99.1304% | 0.26991725 |
| bert-multi / goldens | 0.21727467 | 100.0000% | 100.0000% | 100.0000% | 0.18115807 |
| bert-multi / wikiann | 0.63032103 | 99.8960% | 99.1394% | 99.0000% | 0.26991725 |

| Model | Completed cases | Resident weight bytes | Activation bytes | Refusal |
| --- | ---: | ---: | ---: | --- |
| distilbert-en | 230 | 65,215,020 | 17,669,952 | None |
| distilbert-multi | 230 | 122,262,150 | 9,903,488 | None |
| bert-multi | 230 | 167,629,446 | 6,879,424 | None |

ResidentWeightBytes counts the actual prepared formats and caller-backed f32 weights. It excludes the original mapped packed buffers, activation arena and allocator padding, so it is not peak RSS. ggml quantizes matmul activations too; it need not match dequantized float32 ORT logits to 1e-4.

## Format and validation decisions

* Format version 2 adds `ggml_type=q6_K`, U8 storage with 210 bytes per 256 values, logical shape and `transposed=false`. The legacy filename `model.q8_0.safetensors` is retained; per-tensor metadata determines the format.
* `q6_k.py` is vendored unchanged from adapter commit 416d5a1 (MIT). The bulk packer uses the adapter’s public `QuantizeQ6_K` helper after byte-checking its output against the Python reference. The Python encoder is the fallback when the native library is absent. Independent numpy decoding matches the ggml reference decoder exactly on test fixtures.
* All 400 non-word tensors remain byte-identical to the prior export. Position embeddings are 512×768 and BERT type embeddings are 2×768: both are 256-aligned, but the size gates already pass. Keeping them f32 avoids unnecessary loss. The maximum extra savings would be 1,250,304 bytes per position table and 4,884 bytes for the type table. The new explicit F32 Gather setting also preserves the type table at runtime.
* Tests were written first: the old exporter emitted q8_0 instead of q6_K, and the old C++ loader refused format version 2. After implementation, 12 project tests pass without skips; the rebuilt adapter passes 14,693 assertions in six q6_K cases. See `results/format_validation.json` for evidence hashes.
* The former q6-only experiment script/results are superseded by actual packed artifacts and matching Python/ggml runs. The previous measurements remain in Git history. `results/provenance.json` pins the adapter, ggml, compiler, libraries and tools.
* Speed, peak RSS, full-corpus F1 against annotations and public SQL parity remain integration gates. Entity agreement is reported without inventing an additional pass threshold. No upload, push, commit or Git escalation was attempted.
