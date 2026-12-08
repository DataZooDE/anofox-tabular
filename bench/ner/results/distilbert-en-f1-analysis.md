# distilbert-en exact-F1 investigation

Analysis only; repository code, registered models, thresholds, gold labels and benchmark results were not modified. The sole repository output is this uncommitted report. Scratch scripts, helper binaries, logits and disposable precision variants are under `/tmp/ner-f1-investigation/`.

## Finding

**There are 191 differing entity sets among 3,953 sentences (4.83%), not a handful.** Confidence-only differences between otherwise identical entity sets are excluded. Both compressed raw prediction files were verified against the SHA-256 recorded in their benchmark JSONs.

ggml gains **13 true positives**, but makes **37 additional predictions**: false positives increase by 24 and false negatives decrease by 13. Exact F1 changes from **0.852025653058 to 0.851594790611**, a **−0.043086 percentage-point** change. This still fails the unchanged strict overall gate.

**Original PyTorch fp32, measured on the entire same corpus through the same compiled span logic, scores 0.851395602682.** ggml is 0.019919 pp above this fp32 score; OpenVINO is 0.063005 pp above it. Matching the original network more closely therefore does not guarantee a higher score against these annotations.

| Execution | TP | FP | FN | Predicted | Precision | Recall | Exact F1 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| OpenVINO int8 (recorded) | 5447 | 930 | 962 | 6377 | 0.854163400 | 0.849898580 | 0.852025653058 |
| ggml q8_0/q6_K (recorded) | 5460 | 954 | 949 | 6414 | 0.851262862 | 0.851926978 | 0.851594790611 |
| Original PyTorch fp32 | 5460 | 957 | 949 | 6417 | 0.850864890 | 0.851926978 | 0.851395602682 |
| Python decoded q8_0/q6_K (export check) | 5460 | 954 | 949 | 6414 | 0.851262862 | 0.851926978 | 0.851594790611 |

## Classification

Classes compare **public entities in the regions changed between the saved backends**, including any alternative fp32 boundaries overlapping those regions. (a) ggml agrees with fp32 there and OpenVINO differs; (b) OpenVINO agrees with fp32 there and ggml differs; (c) both differ, including mixed improvements/regressions within one sentence. Unrelated fp32 changes elsewhere do not change the classification. This is entity-level fidelity, not a claim that every subtoken argmax is identical. In particular, nine (a) sentences have a subtoken label change that the span logic absorbs.

| Class | Meaning | Sentences | Same affected argmax labels in ggml/fp32 | ggml exactly matches all gold | OpenVINO exactly matches all gold | Neither exactly matches all gold |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| (a) | ggml follows fp32 public spans; OpenVINO deviates | 176 | 167 | 34 | 30 | 112 |
| (b) | ggml deviates from fp32; OpenVINO matches | 8 | 6 | 3 | 1 | 4 |
| (c) | both deviate / mixed | 7 | 4 | 0 | 0 | 7 |

Thus 37 sentences exactly match gold only with ggml, 31 only with OpenVINO, and 123 with neither. Per-case TP/FP/FN below also describe partial matches. Agreement with fp32 and agreement with annotated gold are separate questions.

For the 15 (b)/(c) cases, the Python weight-only quantized oracle reproduces the changed ggml public behavior in 12 cases (7 b, 5 c). In the other three (b: `conll2003/en/1487`; c: `conll2003/en/878`, `conll2003/en/1596`), Python agrees with fp32 in the affected region but native ggml differs. Those three implicate executor/activation-quantization arithmetic rather than proving a q6_K stored-weight error. They are **not all embedding errors**. Six b cases and four c cases keep the affected argmax labels unchanged: probability shifts across the 0.7 entity floor, averaging, or overlap ordering change public output.

Across the complete corpus, fp32 differs from ggml on 25 sentence entity sets and from OpenVINO on 192. The Python decoded-weight oracle differs from native ggml on 14 sentences, despite identical aggregate TP/prediction counts. The latter is expected to be possible: ggml also quantizes matmul activations; the Python check dequantizes stored weights and performs float32 arithmetic.

## Method and provenance

- Corpus: first 500 WikiANN English test sentences plus all 3,453 CoNLL-2003 test sentences, 6,409 gold entities; pinned revisions and parquet checksums are those in the committed baseline/candidate JSONs.
- Baseline raw file: `~/.cache/anofox-ner-bench/runs/20261206T112512.261160Z-distilbert-en/throughput-1.jsonl.gz`, SHA-256 `9a167ea4d5ee66eb15d0fd38b6c353203c7d9388909fc6073e1b642af94dbf28`.
- Candidate raw file: `~/.cache/anofox-ner-bench/runs/20261206T131933.284224Z-distilbert-en/throughput-1.jsonl.gz`, SHA-256 `6511111ab4b1d68b76682650c72d22ef65f211f5a3b540617093d10e19f77d63`.
- Original model: `elastic/distilbert-base-cased-finetuned-conll03-english`, revision `ac68e05b23b29ba32563ab18b633bb1423d859f8`, matching `tools/export_ner/common.py`. Loaded locally with both HF/Transformers offline flags; no model downloads. CPU fp32, eval/inference mode, eager attention, one thread, deterministic algorithms and highest float32 matmul precision, as in the exporter.
- Inference uses the extension’s exact vocabulary, token IDs, 256-token windows and 64-token overlap. HF fast-tokenizer IDs match every single-window differing sentence; long inputs deliberately use the extension’s window boundaries for comparable public scoring.
- A disposable C++ helper links the existing static extension and DuckDB libraries. It calls the existing tokenizer, window planner, `NERModelManager::PostProcess`, window combiner, and `PIIEngine::Detect` after injecting the raw NER results into the normal cache. This retains confidence averaging, the 0.7 NER floor, word widening, filters, name-dictionary fallback, and overlap rules. No repository sources or constants were edited. UTF-8 bytes are converted back to half-open Unicode character offsets for scoring.
- Control: native ggml plus this helper exactly reproduced all 191 differing saved sentence entity sets. A one-thread native adapter control reproduced all **3,953** saved ggml entity sets, including aggregate and overlap F1. The original PyTorch fp32 full run took about 170 seconds; this is a measured full-corpus F1, not a substitution estimate.
- Python quantized oracle: directly calls `tools/export_ner/check.py:session(target=...)`, which independently decodes the original packed q8_0/q6_K safetensors in NumPy and injects them into the weight-free ONNX graph. ORT uses one thread and disables graph optimizations. All 3,953 sentences were measured; affected token labels/probabilities are shown below.
- Native variant execution uses the existing lower-check runner and adapter revision `416d5a114293d2dd4cf30c6fb82a6d2f45372c12`, identical to the pinned submodule, with one thread and the same public replay. Float-preserving variants use a disposable runner with automatic weight type F32; explicitly packed q8_0/q6_K still override this. No production binary was rebuilt.
- An additional ORT run of the cached OpenVINO ONNX artifact failed to reproduce the saved OpenVINO entities on 39/191 differing sentences. It is **not** used as a substitute for OpenVINO token evidence. OpenVINO columns below always contain the actual saved benchmark output.

## Options (measured unless explicitly marked otherwise)

Size is the exact sum of the three downloadable files (`model.q8_0.safetensors`, `vocab.txt`, `config.json`), including safetensors metadata. The baseline is 66,441,657 bytes; its ×1.05 limit is **69,763,739.85 bytes**. The current payload leaves 4,308,616.85 bytes of headroom.

| Option | Download bytes | Exact F1, native ggml + same public span logic | Size gate | F1 gate |
| --- | ---: | ---: | --- | --- |
| Accept current | 65,455,123 | 0.851594790611 | PASS | FAIL |
| q8_0 word embeddings (instead of q6_K) | 70,848,379 | 0.851395602682 | FAIL | FAIL |
| Keep classifier.weight f32 | 65,475,427 | 0.851594790611 | PASS | FAIL |
| Keep layer 0 attention.out_lin.weight f32 | 67,187,731 | 0.851817189206 | PASS | FAIL |
| Keep layers 0 and 1 attention.out_lin.weight f32 | 68,920,339 | 0.852108832931 | PASS | PASS |
| q8 words + q8 position embeddings | 69,693,131 | **Not runnable with current adapter** | Fits arithmetically | Unknown |

**(1) Accept:** retains the 65.455 MB payload and all measured Stage B speed/resource gains, at −0.043086 pp versus OpenVINO but +0.019919 pp versus original fp32. This requires an explicit exception or a revised, justified accuracy acceptance criterion; the strict gate must not silently be called passed. The score change is +13 TP / +24 FP, not simply three lost entities.

**(2) q8 word embeddings:** the measured three-file download is **70.848 MB** (approximately the proposed 71.0 MB), **1,084,639.15 bytes above** the 69.764 MB limit. F1 is **0.851395602682**, 0.019919 pp *below* current ggml; 24 sentence entity sets change. The weight-only Python estimate is 0.851528384279, illustrating why native execution must be checked. This option costs 5,393,256 bytes and does not fix accuracy.

**(3) Targeted precision:** classifier f32 adds **20,304 bytes** and changes **zero** public entity sets. A single 768×768 attention matrix restored to f32 adds **1,732,608 bytes**; two add 3,465,216 and fit the size budget, while three add 5,197,824 and fail it. A 768×3072 FFN matrix alone adds **6,930,432 bytes**, exceeding the current headroom. Existing biases/layer norms/position embeddings are already f32; already-q8 projection matrices cannot be upgraded “to q8” again.

The layer-0-only native candidate reaches **0.851817189206** (5,461 TP, 952 FP, 948 FN), still below OpenVINO. Restoring both layer 0 and layer 1 attention output matrices reaches **0.852108832931** (5,465 TP, 953 FP, 944 FN): **+0.008318 pp over OpenVINO** and +0.051404 pp over current ggml. Its **68,920,339-byte** payload fits the limit with **843,400.85 bytes** to spare. These are the exact tensors `model.distilbert.transformer.layer.0.attention.out_lin.weight` and `model.distilbert.transformer.layer.1.attention.out_lin.weight`. This passes the measured overall exact-F1 and download checks; speed, peak RAM, and cross-platform behavior were not benchmarked for this variant.

Selective f32 is not an artifact-only switch today: `src/anofox_ner_ggml.cpp` sets automatic matmul weights to Q8_0, so float tensors are requantized by `PrepareCpuWeight`. The disposable f32 tests instead set automatic weight type F32 while retaining explicitly packed tensors. A future implementation would need this behavior, matching embedded tensor-map metadata, manifest/hashes, and validation; no such changes were made here.

A q8 word + q8 position-table size tradeoff would fit by 70,608.85 bytes, but the current graph/adapter refuses the packed position tensor with `incompatible consumers or inner dimension`. There is no measured F1 for that configuration; it is not a ready fix.

The attention choices were screened with the Python oracle on the 191 changed sentences, then the listed native candidates were tested on the **full** corpus. That screen is exploratory and selected on this benchmark: even a passing candidate needs independent held-out validation and new resource/performance measurements before adoption. It is not evidence that these exact layers are universally optimal.

## Recommendation

**Prefer an explicit, documented acceptance of the current model over upgrading word embeddings or tuning tensor choices to this one benchmark.** The current output is substantially closer to original fp32 than OpenVINO’s output, and its full-corpus F1 is already above fp32. Keep the failed strict gate visible. If the strict OpenVINO gate is non-negotiable, the measured two-output-matrix f32 candidate is the best next experiment: it passes overall F1 and download size here. Freeze that choice before evaluating independent data and all performance/resource gates; do not hard-code sentence/token fixes or lower confidence thresholds just to improve this corpus.

## Sentence index

“Gold exact” means the entire entity set equals gold. The detailed sections list every gold/OpenVINO/ggml entity and TP/FP/FN, so partial matches are also explicit. Delta columns are ggml minus OpenVINO. All offsets are Unicode characters, end-exclusive.

| # | Sentence | Class | Gold exact | ΔTP | Δpredictions |
| ---: | --- | --- | --- | ---: | ---: |
| 1 | [wikiann/en/3](#case-1) | (a) | neither | +0 | +1 |
| 2 | [wikiann/en/5](#case-2) | (a) | neither | +0 | +2 |
| 3 | [wikiann/en/9](#case-3) | (a) | neither | +0 | -1 |
| 4 | [wikiann/en/10](#case-4) | (a) | neither | -1 | +0 |
| 5 | [wikiann/en/12](#case-5) | (a) | neither | +0 | -1 |
| 6 | [wikiann/en/16](#case-6) | (a) | neither | +0 | +1 |
| 7 | [wikiann/en/22](#case-7) | (a) | neither | +0 | +1 |
| 8 | [wikiann/en/40](#case-8) | (a) | neither | +0 | +1 |
| 9 | [wikiann/en/60](#case-9) | (a) | neither | +0 | -1 |
| 10 | [wikiann/en/68](#case-10) | (c) | neither | +0 | -1 |
| 11 | [wikiann/en/79](#case-11) | (a) | neither | +0 | +1 |
| 12 | [wikiann/en/87](#case-12) | (a) | neither | +0 | +0 |
| 13 | [wikiann/en/91](#case-13) | (a) | neither | +0 | -1 |
| 14 | [wikiann/en/98](#case-14) | (a) | neither | +0 | +0 |
| 15 | [wikiann/en/100](#case-15) | (a) | neither | +0 | +1 |
| 16 | [wikiann/en/101](#case-16) | (a) | neither | +0 | +0 |
| 17 | [wikiann/en/111](#case-17) | (a) | neither | +0 | +1 |
| 18 | [wikiann/en/128](#case-18) | (a) | neither | +0 | +0 |
| 19 | [wikiann/en/140](#case-19) | (a) | neither | +0 | +1 |
| 20 | [wikiann/en/173](#case-20) | (c) | neither | +0 | -1 |
| 21 | [wikiann/en/194](#case-21) | (a) | neither | +0 | +1 |
| 22 | [wikiann/en/205](#case-22) | (a) | neither | +0 | +0 |
| 23 | [wikiann/en/214](#case-23) | (a) | neither | +0 | +0 |
| 24 | [wikiann/en/220](#case-24) | (a) | neither | +0 | +1 |
| 25 | [wikiann/en/222](#case-25) | (a) | neither | +0 | +0 |
| 26 | [wikiann/en/224](#case-26) | (a) | ggml | +1 | +0 |
| 27 | [wikiann/en/226](#case-27) | (a) | neither | +0 | +1 |
| 28 | [wikiann/en/232](#case-28) | (a) | neither | +2 | +2 |
| 29 | [wikiann/en/253](#case-29) | (a) | neither | +0 | +0 |
| 30 | [wikiann/en/261](#case-30) | (a) | neither | +0 | +1 |
| 31 | [wikiann/en/272](#case-31) | (a) | neither | +0 | +1 |
| 32 | [wikiann/en/303](#case-32) | (a) | ggml | +0 | -1 |
| 33 | [wikiann/en/307](#case-33) | (a) | neither | +0 | -1 |
| 34 | [wikiann/en/316](#case-34) | (a) | neither | +0 | +1 |
| 35 | [wikiann/en/318](#case-35) | (a) | neither | +0 | +0 |
| 36 | [wikiann/en/319](#case-36) | (a) | neither | +0 | -1 |
| 37 | [wikiann/en/322](#case-37) | (a) | neither | +0 | +1 |
| 38 | [wikiann/en/338](#case-38) | (a) | OpenVINO | -1 | -1 |
| 39 | [wikiann/en/344](#case-39) | (a) | ggml | +1 | +1 |
| 40 | [wikiann/en/355](#case-40) | (a) | neither | +0 | +1 |
| 41 | [wikiann/en/363](#case-41) | (a) | neither | +0 | -1 |
| 42 | [wikiann/en/375](#case-42) | (a) | ggml | +1 | +0 |
| 43 | [wikiann/en/377](#case-43) | (a) | neither | +1 | +1 |
| 44 | [wikiann/en/386](#case-44) | (a) | neither | +1 | +0 |
| 45 | [wikiann/en/392](#case-45) | (a) | neither | +0 | -1 |
| 46 | [wikiann/en/433](#case-46) | (a) | ggml | +1 | +0 |
| 47 | [wikiann/en/434](#case-47) | (a) | neither | +0 | +1 |
| 48 | [wikiann/en/438](#case-48) | (a) | neither | +0 | +0 |
| 49 | [wikiann/en/439](#case-49) | (a) | neither | +0 | +1 |
| 50 | [wikiann/en/442](#case-50) | (a) | neither | +1 | +1 |
| 51 | [wikiann/en/453](#case-51) | (a) | ggml | +1 | +1 |
| 52 | [wikiann/en/455](#case-52) | (a) | neither | +0 | +1 |
| 53 | [wikiann/en/460](#case-53) | (a) | neither | +0 | +1 |
| 54 | [wikiann/en/463](#case-54) | (a) | neither | +0 | +1 |
| 55 | [wikiann/en/482](#case-55) | (b) | neither | +0 | -1 |
| 56 | [wikiann/en/499](#case-56) | (a) | neither | +0 | -1 |
| 57 | [conll2003/en/0](#case-57) | (a) | neither | +0 | +1 |
| 58 | [conll2003/en/34](#case-58) | (a) | neither | +0 | +1 |
| 59 | [conll2003/en/152](#case-59) | (a) | OpenVINO | -1 | -1 |
| 60 | [conll2003/en/165](#case-60) | (a) | OpenVINO | -1 | +0 |
| 61 | [conll2003/en/184](#case-61) | (a) | neither | +0 | +1 |
| 62 | [conll2003/en/274](#case-62) | (a) | OpenVINO | -1 | -1 |
| 63 | [conll2003/en/297](#case-63) | (a) | OpenVINO | -1 | -1 |
| 64 | [conll2003/en/335](#case-64) | (a) | neither | -1 | +0 |
| 65 | [conll2003/en/347](#case-65) | (a) | neither | +0 | +1 |
| 66 | [conll2003/en/421](#case-66) | (a) | neither | -1 | -1 |
| 67 | [conll2003/en/422](#case-67) | (a) | ggml | +0 | -1 |
| 68 | [conll2003/en/485](#case-68) | (a) | neither | +0 | +1 |
| 69 | [conll2003/en/552](#case-69) | (a) | neither | +0 | -1 |
| 70 | [conll2003/en/557](#case-70) | (a) | neither | +0 | +1 |
| 71 | [conll2003/en/559](#case-71) | (a) | neither | -1 | +0 |
| 72 | [conll2003/en/560](#case-72) | (a) | neither | +1 | +1 |
| 73 | [conll2003/en/607](#case-73) | (b) | ggml | +1 | +0 |
| 74 | [conll2003/en/700](#case-74) | (a) | neither | +1 | +1 |
| 75 | [conll2003/en/727](#case-75) | (a) | OpenVINO | -1 | +0 |
| 76 | [conll2003/en/758](#case-76) | (a) | ggml | +0 | -1 |
| 77 | [conll2003/en/822](#case-77) | (b) | OpenVINO | -1 | +0 |
| 78 | [conll2003/en/841](#case-78) | (a) | OpenVINO | -1 | +0 |
| 79 | [conll2003/en/878](#case-79) | (c) | neither | +1 | +2 |
| 80 | [conll2003/en/901](#case-80) | (a) | neither | +0 | +1 |
| 81 | [conll2003/en/906](#case-81) | (a) | neither | +0 | +1 |
| 82 | [conll2003/en/908](#case-82) | (a) | ggml | +1 | -1 |
| 83 | [conll2003/en/936](#case-83) | (a) | OpenVINO | -1 | -1 |
| 84 | [conll2003/en/944](#case-84) | (a) | neither | +0 | +1 |
| 85 | [conll2003/en/962](#case-85) | (c) | neither | +0 | -1 |
| 86 | [conll2003/en/998](#case-86) | (a) | OpenVINO | +0 | +1 |
| 87 | [conll2003/en/1027](#case-87) | (a) | neither | +1 | +2 |
| 88 | [conll2003/en/1034](#case-88) | (a) | OpenVINO | +0 | +1 |
| 89 | [conll2003/en/1056](#case-89) | (a) | ggml | +1 | +1 |
| 90 | [conll2003/en/1066](#case-90) | (b) | neither | +0 | +0 |
| 91 | [conll2003/en/1068](#case-91) | (a) | ggml | +1 | +1 |
| 92 | [conll2003/en/1103](#case-92) | (c) | neither | +0 | +1 |
| 93 | [conll2003/en/1130](#case-93) | (b) | neither | +0 | +1 |
| 94 | [conll2003/en/1132](#case-94) | (a) | neither | +0 | +1 |
| 95 | [conll2003/en/1150](#case-95) | (a) | neither | +0 | +0 |
| 96 | [conll2003/en/1157](#case-96) | (a) | ggml | +1 | +1 |
| 97 | [conll2003/en/1159](#case-97) | (a) | neither | +0 | +0 |
| 98 | [conll2003/en/1161](#case-98) | (a) | neither | -1 | +0 |
| 99 | [conll2003/en/1173](#case-99) | (a) | neither | +1 | +0 |
| 100 | [conll2003/en/1174](#case-100) | (a) | ggml | +1 | +1 |
| 101 | [conll2003/en/1187](#case-101) | (a) | OpenVINO | +0 | +1 |
| 102 | [conll2003/en/1245](#case-102) | (a) | neither | +1 | +1 |
| 103 | [conll2003/en/1254](#case-103) | (a) | ggml | +1 | +1 |
| 104 | [conll2003/en/1255](#case-104) | (a) | neither | +0 | +1 |
| 105 | [conll2003/en/1259](#case-105) | (a) | OpenVINO | +0 | +1 |
| 106 | [conll2003/en/1297](#case-106) | (a) | OpenVINO | +0 | +1 |
| 107 | [conll2003/en/1309](#case-107) | (a) | neither | +0 | +1 |
| 108 | [conll2003/en/1324](#case-108) | (a) | OpenVINO | -1 | -1 |
| 109 | [conll2003/en/1355](#case-109) | (a) | ggml | +1 | +0 |
| 110 | [conll2003/en/1360](#case-110) | (a) | ggml | +1 | +0 |
| 111 | [conll2003/en/1383](#case-111) | (a) | neither | +0 | +1 |
| 112 | [conll2003/en/1387](#case-112) | (a) | OpenVINO | -1 | -1 |
| 113 | [conll2003/en/1390](#case-113) | (a) | neither | +0 | +1 |
| 114 | [conll2003/en/1433](#case-114) | (a) | neither | +0 | +1 |
| 115 | [conll2003/en/1438](#case-115) | (a) | OpenVINO | +0 | +1 |
| 116 | [conll2003/en/1487](#case-116) | (b) | ggml | +0 | -1 |
| 117 | [conll2003/en/1498](#case-117) | (a) | neither | +0 | +0 |
| 118 | [conll2003/en/1502](#case-118) | (a) | ggml | +1 | +0 |
| 119 | [conll2003/en/1571](#case-119) | (a) | neither | +0 | -1 |
| 120 | [conll2003/en/1572](#case-120) | (a) | OpenVINO | -1 | +0 |
| 121 | [conll2003/en/1596](#case-121) | (c) | neither | +1 | +2 |
| 122 | [conll2003/en/1598](#case-122) | (a) | OpenVINO | -1 | -1 |
| 123 | [conll2003/en/1602](#case-123) | (a) | ggml | +0 | -1 |
| 124 | [conll2003/en/1627](#case-124) | (a) | neither | +0 | +1 |
| 125 | [conll2003/en/1628](#case-125) | (a) | neither | +0 | +1 |
| 126 | [conll2003/en/1634](#case-126) | (a) | neither | +0 | +0 |
| 127 | [conll2003/en/1637](#case-127) | (a) | ggml | +1 | +1 |
| 128 | [conll2003/en/1686](#case-128) | (a) | neither | +0 | -1 |
| 129 | [conll2003/en/1688](#case-129) | (a) | OpenVINO | +0 | +1 |
| 130 | [conll2003/en/1689](#case-130) | (a) | neither | +0 | -1 |
| 131 | [conll2003/en/1690](#case-131) | (a) | neither | +0 | +1 |
| 132 | [conll2003/en/1700](#case-132) | (a) | neither | +0 | +0 |
| 133 | [conll2003/en/1710](#case-133) | (a) | neither | +0 | +0 |
| 134 | [conll2003/en/1713](#case-134) | (a) | OpenVINO | +0 | +1 |
| 135 | [conll2003/en/1721](#case-135) | (a) | ggml | +0 | -1 |
| 136 | [conll2003/en/1723](#case-136) | (a) | ggml | +0 | -1 |
| 137 | [conll2003/en/1750](#case-137) | (a) | ggml | +0 | -1 |
| 138 | [conll2003/en/1752](#case-138) | (a) | neither | +1 | +1 |
| 139 | [conll2003/en/1753](#case-139) | (a) | neither | +0 | -1 |
| 140 | [conll2003/en/1807](#case-140) | (a) | neither | +0 | +0 |
| 141 | [conll2003/en/1812](#case-141) | (a) | ggml | +1 | +0 |
| 142 | [conll2003/en/1834](#case-142) | (a) | OpenVINO | +0 | +1 |
| 143 | [conll2003/en/1867](#case-143) | (a) | neither | +0 | +0 |
| 144 | [conll2003/en/1879](#case-144) | (a) | ggml | +1 | +1 |
| 145 | [conll2003/en/1898](#case-145) | (a) | OpenVINO | +0 | +1 |
| 146 | [conll2003/en/1909](#case-146) | (a) | neither | +1 | +1 |
| 147 | [conll2003/en/1926](#case-147) | (a) | OpenVINO | -1 | -1 |
| 148 | [conll2003/en/1928](#case-148) | (a) | neither | +0 | -1 |
| 149 | [conll2003/en/1940](#case-149) | (a) | neither | +0 | +1 |
| 150 | [conll2003/en/2011](#case-150) | (a) | ggml | +0 | -1 |
| 151 | [conll2003/en/2012](#case-151) | (a) | neither | +0 | -1 |
| 152 | [conll2003/en/2028](#case-152) | (a) | ggml | +0 | -1 |
| 153 | [conll2003/en/2060](#case-153) | (a) | neither | +0 | +1 |
| 154 | [conll2003/en/2068](#case-154) | (a) | ggml | +1 | +1 |
| 155 | [conll2003/en/2081](#case-155) | (a) | OpenVINO | -1 | -1 |
| 156 | [conll2003/en/2095](#case-156) | (a) | ggml | +0 | -1 |
| 157 | [conll2003/en/2098](#case-157) | (a) | ggml | +1 | +1 |
| 158 | [conll2003/en/2101](#case-158) | (a) | ggml | +1 | +1 |
| 159 | [conll2003/en/2124](#case-159) | (a) | neither | +0 | +1 |
| 160 | [conll2003/en/2174](#case-160) | (a) | OpenVINO | -1 | +0 |
| 161 | [conll2003/en/2248](#case-161) | (a) | neither | +0 | -1 |
| 162 | [conll2003/en/2268](#case-162) | (a) | neither | -1 | -1 |
| 163 | [conll2003/en/2270](#case-163) | (c) | neither | -1 | +0 |
| 164 | [conll2003/en/2273](#case-164) | (a) | neither | +0 | +1 |
| 165 | [conll2003/en/2300](#case-165) | (b) | ggml | +1 | +1 |
| 166 | [conll2003/en/2314](#case-166) | (a) | neither | +0 | -1 |
| 167 | [conll2003/en/2350](#case-167) | (a) | neither | +0 | +0 |
| 168 | [conll2003/en/2367](#case-168) | (a) | OpenVINO | -1 | -1 |
| 169 | [conll2003/en/2379](#case-169) | (b) | neither | +0 | -1 |
| 170 | [conll2003/en/2595](#case-170) | (a) | neither | +0 | +0 |
| 171 | [conll2003/en/2597](#case-171) | (a) | neither | +0 | +0 |
| 172 | [conll2003/en/2598](#case-172) | (a) | neither | +0 | -1 |
| 173 | [conll2003/en/2614](#case-173) | (a) | OpenVINO | -1 | +0 |
| 174 | [conll2003/en/2618](#case-174) | (a) | neither | +0 | -1 |
| 175 | [conll2003/en/2652](#case-175) | (a) | OpenVINO | -1 | +0 |
| 176 | [conll2003/en/2778](#case-176) | (a) | OpenVINO | -1 | -1 |
| 177 | [conll2003/en/2790](#case-177) | (a) | neither | +0 | -1 |
| 178 | [conll2003/en/2791](#case-178) | (a) | ggml | +1 | +1 |
| 179 | [conll2003/en/2796](#case-179) | (a) | neither | +0 | +1 |
| 180 | [conll2003/en/2799](#case-180) | (a) | neither | +0 | -1 |
| 181 | [conll2003/en/2860](#case-181) | (a) | neither | +1 | +0 |
| 182 | [conll2003/en/2923](#case-182) | (a) | neither | +0 | -1 |
| 183 | [conll2003/en/3016](#case-183) | (a) | ggml | +1 | +1 |
| 184 | [conll2003/en/3157](#case-184) | (a) | OpenVINO | -1 | +0 |
| 185 | [conll2003/en/3172](#case-185) | (a) | neither | +0 | +1 |
| 186 | [conll2003/en/3233](#case-186) | (a) | neither | -1 | -1 |
| 187 | [conll2003/en/3315](#case-187) | (a) | ggml | +1 | +0 |
| 188 | [conll2003/en/3382](#case-188) | (a) | neither | +0 | +0 |
| 189 | [conll2003/en/3387](#case-189) | (a) | ggml | +1 | +1 |
| 190 | [conll2003/en/3388](#case-190) | (a) | neither | +0 | +1 |
| 191 | [conll2003/en/3411](#case-191) | (a) | neither | +1 | +1 |

## Every differing sentence and affected-token evidence

Each token cell shows the top two labels and softmax probabilities. “Context” marks one adjacent token outside the changed spans; window numbers are zero-based. The native ggml column is from the actual executor before post-processing. Confidence-threshold changes can occur without an argmax flip. The fp32 and Python quantized-reference public outputs are included to make boundary/threshold classification auditable.

<a id="case-1"></a>
### 1. wikiann/en/3 — (a)

'' Mycalesis perseus lalassis '' ( Hewitson , 1864 )

- **Gold:** LOCATION "Mycalesis perseus lalassis" [3,29)
- **OpenVINO:** ∅
- **ggml:** NAME "Hewitson" [35,43)
- **fp32 public:** NAME "Hewitson" [35,43)
- **Python q8_0/q6_K public:** NAME "Hewitson" [35,43)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ( (context) | [33,34) | 0 | O 0.999919; B-PER 0.000020 | O 0.999919; B-PER 0.000020 | O 0.999919; B-PER 0.000020 |
| He | [35,37) | 0 | B-PER 0.887052; B-ORG 0.058068 | B-PER 0.874898; B-ORG 0.064982 | B-PER 0.883888; B-ORG 0.060289 |
| ##wi | [37,39) | 0 | B-PER 0.816658; B-ORG 0.141097 | B-PER 0.795197; B-ORG 0.157986 | B-PER 0.804582; B-ORG 0.149231 |
| ##ts | [39,41) | 0 | B-PER 0.768842; B-ORG 0.172223 | B-PER 0.744311; B-ORG 0.190883 | B-PER 0.753027; B-ORG 0.184125 |
| ##on | [41,43) | 0 | B-PER 0.624863; B-ORG 0.257294 | B-PER 0.590775; B-ORG 0.281313 | B-PER 0.598129; B-ORG 0.275207 |
| , (context) | [44,45) | 0 | O 0.999793; I-ORG 0.000089 | O 0.999791; I-ORG 0.000091 | O 0.999801; I-ORG 0.000085 |

<a id="case-2"></a>
### 2. wikiann/en/5 — (a)

Tambourissa cocottensis '' Lorence

- **Gold:** LOCATION "Tambourissa cocottensis" [0,23)
- **OpenVINO:** ∅
- **ggml:** NAME "Tambourissa cocottensis" [0,23); NAME "Lorence" [27,34)
- **fp32 public:** NAME "Tambourissa cocottensis" [0,23); NAME "Lorence" [27,34)
- **Python q8_0/q6_K public:** NAME "Tambourissa cocottensis" [0,23); NAME "Lorence" [27,34)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Tam | [0,3) | 0 | B-PER 0.608103; B-ORG 0.179500 | B-PER 0.611894; B-ORG 0.182302 | B-PER 0.623568; B-ORG 0.173959 |
| ##bo | [3,5) | 0 | B-PER 0.779792; B-ORG 0.117448 | B-PER 0.773955; B-ORG 0.123138 | B-PER 0.773278; B-ORG 0.121811 |
| ##uri | [5,8) | 0 | B-PER 0.814189; B-ORG 0.115497 | B-PER 0.807698; B-ORG 0.120729 | B-PER 0.808794; B-ORG 0.118766 |
| ##ssa | [8,11) | 0 | B-PER 0.784506; B-ORG 0.117170 | B-PER 0.772238; B-ORG 0.124124 | B-PER 0.772079; B-ORG 0.123664 |
| co | [12,14) | 0 | I-PER 0.564657; O 0.365054 | I-PER 0.568285; O 0.359270 | I-PER 0.586812; O 0.340867 |
| ##cott | [14,18) | 0 | I-PER 0.932950; O 0.041917 | I-PER 0.934366; O 0.039819 | I-PER 0.936450; O 0.037512 |
| ##ensis | [18,23) | 0 | I-PER 0.559938; O 0.388574 | I-PER 0.544100; O 0.403097 | I-PER 0.546131; O 0.400109 |
| ' (context) | [24,25) | 0 | O 0.994897; I-MISC 0.002190 | O 0.994662; I-MISC 0.002278 | O 0.994371; I-MISC 0.002397 |
| ' (context) | [25,26) | 0 | O 0.995854; B-PER 0.001005 | O 0.995611; B-PER 0.001054 | O 0.995434; B-PER 0.001090 |
| Lo | [27,29) | 0 | B-PER 0.709070; B-LOC 0.092666 | B-PER 0.701357; B-LOC 0.096196 | B-PER 0.679523; B-LOC 0.104800 |
| ##ren | [29,32) | 0 | B-PER 0.870175; B-LOC 0.048730 | B-PER 0.863937; B-LOC 0.052193 | B-PER 0.850971; B-LOC 0.057689 |
| ##ce | [32,34) | 0 | B-PER 0.732452; O 0.114688 | B-PER 0.723496; O 0.122149 | B-PER 0.701840; O 0.131273 |

<a id="case-3"></a>
### 3. wikiann/en/9 — (a)

List of The O.C. characters

- **Gold:** NAME "List of The O.C. characters" [0,27)
- **OpenVINO:** ORGANIZATION "O.C." [12,16)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| The (context) | [8,11) | 0 | B-MISC 0.480007; O 0.454795 | B-MISC 0.490138; O 0.446998 | O 0.509900; B-MISC 0.441363 |
| O | [12,13) | 0 | B-LOC 0.511415; B-ORG 0.475603 | B-LOC 0.531562; B-ORG 0.456582 | B-LOC 0.505083; B-ORG 0.484067 |
| . | [13,14) | 0 | B-ORG 0.686937; B-LOC 0.305889 | B-ORG 0.672490; B-LOC 0.320538 | B-ORG 0.686005; B-LOC 0.307443 |
| C | [14,15) | 0 | B-LOC 0.555644; B-ORG 0.425761 | B-LOC 0.570689; B-ORG 0.412273 | B-LOC 0.548815; B-ORG 0.435679 |
| . | [15,16) | 0 | B-ORG 0.667766; B-LOC 0.316617 | B-ORG 0.662017; B-LOC 0.323341 | B-ORG 0.675032; B-LOC 0.311584 |
| characters (context) | [17,27) | 0 | O 0.999764; I-MISC 0.000068 | O 0.999767; I-MISC 0.000067 | O 0.999765; I-MISC 0.000069 |

<a id="case-4"></a>
### 4. wikiann/en/10 — (a)

Cardiff Royal Infirmary , Roath , Cardiff

- **Gold:** ORGANIZATION "Cardiff Royal Infirmary" [0,23); LOCATION "Roath , Cardiff" [26,41)
- **OpenVINO:** ORGANIZATION "Cardiff Royal Infirmary" [0,23); LOCATION "Roath" [26,31); LOCATION "Cardiff" [34,41)
- **ggml:** ORGANIZATION "Cardiff" [0,7); LOCATION "Roath" [26,31); LOCATION "Cardiff" [34,41)
- **fp32 public:** ORGANIZATION "Cardiff" [0,7); LOCATION "Roath" [26,31); LOCATION "Cardiff" [34,41)
- **Python q8_0/q6_K public:** ORGANIZATION "Cardiff" [0,7); LOCATION "Roath" [26,31); LOCATION "Cardiff" [34,41)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 2, 1); ggml TP/FP/FN=(0, 3, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Cardiff | [0,7) | 0 | B-ORG 0.779299; B-LOC 0.216349 | B-ORG 0.787107; B-LOC 0.208608 | B-ORG 0.771762; B-LOC 0.223832 |
| Royal | [8,13) | 0 | I-LOC 0.779733; I-ORG 0.188194 | I-LOC 0.782686; I-ORG 0.185650 | I-LOC 0.777200; I-ORG 0.191352 |
| In | [14,16) | 0 | I-LOC 0.847494; I-ORG 0.120803 | I-LOC 0.843413; I-ORG 0.123968 | I-LOC 0.842761; I-ORG 0.124825 |
| ##firmary | [16,23) | 0 | I-ORG 0.481121; I-LOC 0.447466 | I-ORG 0.489624; I-LOC 0.437908 | I-ORG 0.498775; I-LOC 0.430582 |
| , (context) | [24,25) | 0 | O 0.999390; I-ORG 0.000241 | O 0.999387; I-ORG 0.000243 | O 0.999375; I-ORG 0.000249 |

<a id="case-5"></a>
### 5. wikiann/en/12 — (a)

List of Oz ( TV series ) characters

- **Gold:** NAME "List of Oz ( TV series ) characters" [0,35)
- **OpenVINO:** NAME "Oz" [8,10)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| of (context) | [5,7) | 0 | O 0.999912; I-MISC 0.000026 | O 0.999913; I-MISC 0.000026 | O 0.999914; I-MISC 0.000025 |
| Oz | [8,10) | 0 | B-PER 0.669558; B-MISC 0.301677 | B-PER 0.640556; B-MISC 0.327557 | B-PER 0.660730; B-MISC 0.309401 |
| ( (context) | [11,12) | 0 | O 0.999810; I-MISC 0.000082 | O 0.999811; I-MISC 0.000081 | O 0.999805; I-MISC 0.000084 |

<a id="case-6"></a>
### 6. wikiann/en/16 — (a)

1st Foreign Legion Cavalry Regiment

- **Gold:** ORGANIZATION "1st Foreign Legion Cavalry Regiment" [0,35)
- **OpenVINO:** ORGANIZATION "Foreign Legion Cavalry Regiment" [4,35)
- **ggml:** ORGANIZATION "1st" [0,3); ORGANIZATION "Foreign Legion Cavalry Regiment" [4,35)
- **fp32 public:** ORGANIZATION "1st" [0,3); ORGANIZATION "Foreign Legion Cavalry Regiment" [4,35)
- **Python q8_0/q6_K public:** ORGANIZATION "1st" [0,3); ORGANIZATION "Foreign Legion Cavalry Regiment" [4,35)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 1st | [0,3) | 0 | B-ORG 0.783384; O 0.199691 | B-ORG 0.751902; O 0.230214 | B-ORG 0.767692; O 0.214981 |
| Foreign (context) | [4,11) | 0 | B-ORG 0.993152; I-ORG 0.005726 | B-ORG 0.993841; I-ORG 0.005062 | B-ORG 0.992651; I-ORG 0.006165 |

<a id="case-7"></a>
### 7. wikiann/en/22 — (a)

C]] ) ' '' Akritas Chlorakas '' '

- **Gold:** ORGANIZATION "Akritas Chlorakas" [11,28)
- **OpenVINO:** ∅
- **ggml:** NAME "Akritas Chlorakas" [11,28)
- **fp32 public:** NAME "Akritas Chlorakas" [11,28)
- **Python q8_0/q6_K public:** NAME "Akritas Chlorakas" [11,28)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [9,10) | 0 | O 0.999828; I-MISC 0.000048 | O 0.999828; I-MISC 0.000047 | O 0.999832; I-MISC 0.000046 |
| A | [11,12) | 0 | B-PER 0.955042; B-ORG 0.025934 | B-PER 0.950667; B-ORG 0.029076 | B-PER 0.947762; B-ORG 0.032787 |
| ##k | [12,13) | 0 | B-PER 0.954053; B-ORG 0.025707 | B-PER 0.948740; B-ORG 0.029448 | B-PER 0.945110; B-ORG 0.033337 |
| ##rita | [13,17) | 0 | B-PER 0.955211; B-ORG 0.031968 | B-PER 0.950523; B-ORG 0.035580 | B-PER 0.946534; B-ORG 0.039916 |
| ##s | [17,18) | 0 | B-PER 0.971564; B-ORG 0.018976 | B-PER 0.969916; B-ORG 0.020137 | B-PER 0.968390; B-ORG 0.021932 |
| Ch | [19,21) | 0 | I-PER 0.947837; I-ORG 0.022117 | I-PER 0.945633; I-ORG 0.023576 | I-PER 0.939556; I-ORG 0.027247 |
| ##lora | [21,25) | 0 | I-PER 0.973950; I-ORG 0.012661 | I-PER 0.972766; I-ORG 0.013541 | I-PER 0.970447; I-ORG 0.015093 |
| ##kas | [25,28) | 0 | I-PER 0.904571; I-ORG 0.049746 | I-PER 0.901964; I-ORG 0.052468 | I-PER 0.890779; I-ORG 0.059554 |
| ' (context) | [29,30) | 0 | O 0.999469; I-MISC 0.000238 | O 0.999483; I-MISC 0.000231 | O 0.999519; I-MISC 0.000210 |

<a id="case-8"></a>
### 8. wikiann/en/40 — (a)

Gates-Chili High School , Gates

- **Gold:** ORGANIZATION "Gates-Chili High School" [0,23); LOCATION "Gates" [26,31)
- **OpenVINO:** LOCATION "Gates" [26,31)
- **ggml:** LOCATION "Gates-Chili" [0,11); LOCATION "Gates" [26,31)
- **fp32 public:** LOCATION "Gates-Chili" [0,11); LOCATION "Gates" [26,31)
- **Python q8_0/q6_K public:** LOCATION "Gates-Chili" [0,11); LOCATION "Gates" [26,31)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Gates | [0,5) | 0 | O 0.547917; B-LOC 0.325599 | O 0.550584; B-LOC 0.332243 | O 0.548735; B-LOC 0.333766 |
| - | [5,6) | 0 | O 0.863943; B-LOC 0.084362 | O 0.872742; B-LOC 0.078599 | O 0.873924; B-LOC 0.078252 |
| Chi | [6,9) | 0 | B-LOC 0.740728; B-ORG 0.156566 | B-LOC 0.749123; B-ORG 0.149027 | B-LOC 0.758168; B-ORG 0.141287 |
| ##li | [9,11) | 0 | B-LOC 0.799753; B-ORG 0.128808 | B-LOC 0.807354; B-ORG 0.122852 | B-LOC 0.816920; B-ORG 0.114670 |
| High (context) | [12,16) | 0 | O 0.811986; I-ORG 0.129800 | O 0.816572; I-ORG 0.124065 | O 0.820472; I-ORG 0.122844 |

<a id="case-9"></a>
### 9. wikiann/en/60 — (a)

'' Heliothis nubigera '' Herrich-Schäffer , 1851

- **Gold:** LOCATION "Heliothis nubigera" [3,21)
- **OpenVINO:** NAME "Herrich-Schäffer" [25,41)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [23,24) | 0 | O 0.999547; I-MISC 0.000124 | O 0.999550; I-MISC 0.000125 | O 0.999522; I-MISC 0.000132 |
| Herr | [25,29) | 0 | B-PER 0.691396; B-ORG 0.152984 | B-PER 0.692910; B-LOC 0.151753 | B-PER 0.642820; B-LOC 0.189478 |
| ##ich | [29,32) | 0 | B-PER 0.407304; B-ORG 0.353704 | B-PER 0.400152; B-ORG 0.349312 | B-PER 0.365970; B-ORG 0.350160 |
| - | [32,33) | 0 | B-PER 0.626410; B-LOC 0.294481 | B-PER 0.610901; B-LOC 0.310756 | B-PER 0.553356; B-LOC 0.366940 |
| Sc | [33,35) | 0 | B-PER 0.843419; B-LOC 0.079853 | B-PER 0.833099; B-LOC 0.085954 | B-PER 0.833176; B-LOC 0.091298 |
| ##h | [35,36) | 0 | B-PER 0.765058; B-LOC 0.106888 | B-PER 0.756853; B-LOC 0.109960 | B-PER 0.750175; B-LOC 0.118549 |
| ##ä | [36,37) | 0 | B-PER 0.488899; B-LOC 0.245710 | B-PER 0.476396; B-LOC 0.256423 | B-PER 0.475188; B-LOC 0.282660 |
| ##ffer | [37,41) | 0 | B-PER 0.934831; B-LOC 0.027769 | B-PER 0.930842; B-LOC 0.029691 | B-PER 0.931346; B-LOC 0.031423 |
| , (context) | [42,43) | 0 | O 0.999476; I-ORG 0.000175 | O 0.999475; I-ORG 0.000176 | O 0.999421; I-ORG 0.000195 |

<a id="case-10"></a>
### 10. wikiann/en/68 — (c)

Conrad Aiken - W. H. Auden - George Barker - John Berryman - Robert Bly - Hart Crane - E. E. Cummings - Donald Davie - James Dickey - H. D . - Keith Douglas - Richard Eberhart - T. S. Eliot - William Empson - David Gascoyne - W. S. Graham - Robert Graves - Thom Gunn - John Heath-Stubbs - Geoffrey Hill - Gerard Manley Hopkins - Ted Hughes - T. E. Hulme - David Jones - Philip Larkin - D. H. Lawrence - Denise Levertov - C. Day Lewis - Robert Lowell - Norman MacCaig - Hugh MacDiarmid - Louis MacNeice - Charles Madge - W. S. Merwin - Christopher Middleton - Harold Monro - Marianne Moore - Edwin Muir - Howard Nemerov - Charles Olson - Wilfred Owen - Sylvia Plath - Ezra Pound - F. T. Prince - Kathleen Raine - John Crowe Ransom - Herbert Read - Laura Riding - Anne Ridler - Michael Roberts - Theodore Roethke - Isaac Rosenberg - Louis Simpson - Edith Sitwell - W. D. Snodgrass - Stephen Spender - Wallace Stevens - Allen Tate - Dylan Thomas - R. S. Thomas - Charles Tomlinson - Vernon Watkins - Richard Wilbur - William Carlos Williams - James Wright - W. B. Yeats

- **Gold:** NAME "Conrad Aiken" [0,12); NAME "W. H. Auden" [15,26); NAME "George Barker" [29,42); NAME "John Berryman" [45,58); NAME "Robert Bly" [61,71); NAME "Hart Crane" [74,84); NAME "E." [87,89); NAME "E. Cummings" [90,101); NAME "Donald Davie" [104,116); NAME "James Dickey" [119,131); ORGANIZATION "H. D ." [134,140); NAME "Keith Douglas" [143,156); NAME "Richard Eberhart" [159,175); NAME "T. S. Eliot" [178,189); NAME "William Empson" [192,206); NAME "David Gascoyne" [209,223); NAME "W. S. Graham" [226,238); NAME "Robert Graves" [241,254); NAME "Thom Gunn" [257,266); NAME "John Heath-Stubbs" [269,286); NAME "Geoffrey Hill" [289,302); NAME "Gerard Manley Hopkins" [305,326); NAME "Ted Hughes" [329,339); NAME "T. E. Hulme" [342,353); NAME "David Jones" [356,367); NAME "Philip Larkin" [370,383); NAME "D. H. Lawrence" [386,400); NAME "Denise Levertov" [403,418); ORGANIZATION "C. Day Lewis" [421,433); NAME "Robert Lowell" [436,449); NAME "Norman MacCaig" [452,466); NAME "Hugh MacDiarmid" [469,484); NAME "Louis MacNeice" [487,501); NAME "Charles Madge" [504,517); NAME "W. S. Merwin" [520,532); NAME "Christopher Middleton" [535,556); NAME "Harold Monro" [559,571); NAME "Marianne Moore" [574,588); NAME "Edwin Muir" [591,601); NAME "Howard Nemerov" [604,618); NAME "Charles Olson" [621,634); NAME "Wilfred Owen" [637,649); NAME "Sylvia Plath" [652,664); NAME "Ezra Pound" [667,677); NAME "F. T. Prince" [680,692); NAME "Kathleen Raine" [695,709); NAME "John Crowe Ransom" [712,729); NAME "Herbert Read" [732,744); NAME "Laura Riding" [747,759); NAME "Anne Ridler" [762,773); NAME "Michael Roberts" [776,791); NAME "Theodore Roethke" [794,810); NAME "Isaac Rosenberg" [813,828); NAME "Louis Simpson" [831,844); NAME "Edith Sitwell" [847,860); NAME "W. D. Snodgrass" [863,878); NAME "Stephen Spender" [881,896); NAME "Wallace Stevens" [899,914); NAME "Allen Tate" [917,927); NAME "Dylan Thomas" [930,942); NAME "R. S. Thomas" [945,957); NAME "Charles Tomlinson" [960,977); NAME "Vernon Watkins" [980,994); NAME "Richard Wilbur" [997,1011); NAME "William Carlos Williams" [1014,1037); NAME "James Wright" [1040,1052); NAME "W. B. Yeats" [1055,1066)
- **OpenVINO:** NAME "Conrad Aiken" [0,12); NAME "W." [15,17); NAME "H. Auden" [18,26); NAME "George Barker" [29,42); NAME "John Berryman" [45,58); NAME "Robert Bly" [61,71); NAME "Hart Crane" [74,84); NAME "E." [87,89); NAME "E. Cummings" [90,101); NAME "Donald Davie" [104,116); NAME "James Dickey" [119,131); LOCATION "H" [134,135); NAME "Keith Douglas" [143,156); NAME "Richard Eberhart" [159,175); LOCATION "T." [178,180); LOCATION "S" [181,182); NAME "William Empson" [192,206); NAME "David Gascoyne" [209,223); NAME "W." [226,228); NAME "S. Graham" [229,238); NAME "Robert Graves" [241,254); NAME "Thom Gunn" [257,266); NAME "John Heath-Stubbs" [269,286); NAME "Geoffrey Hill" [289,302); NAME "Gerard Manley Hopkins" [305,326); NAME "Ted Hughes" [329,339); NAME "T." [342,344); NAME "E. Hulme" [345,353); NAME "David Jones" [356,367); NAME "Philip Larkin" [370,383); NAME "D." [386,388); NAME "H. Lawrence" [389,400); NAME "Denise Levertov" [403,418); NAME "C. Day Lewis" [421,433); NAME "Robert Lowell" [436,449); NAME "Norman MacCaig" [452,466); NAME "Hugh MacDiarmid" [469,484); NAME "Louis MacNeice" [487,501); NAME "Charles Madge" [504,517); NAME "S. Merwin" [523,532); NAME "Christopher Middleton" [535,556); NAME "Harold Monro" [559,571); NAME "Marianne Moore" [574,588); NAME "Edwin Muir" [591,601); NAME "Howard Nemerov" [604,618); NAME "Charles Olson" [621,634); NAME "Wilfred Owen" [637,649); NAME "Sylvia Plath" [652,664); NAME "Ezra Pound" [667,677); NAME "Kathleen Raine" [695,709); NAME "John Crowe Ransom" [712,729); NAME "Herbert Read" [732,744); NAME "Laura Riding" [747,759); NAME "Anne Ridler" [762,773); NAME "Michael Roberts" [776,791); NAME "Theodore Roethke" [794,810); NAME "Isaac Rosenberg" [813,828); NAME "Louis Simpson" [831,844); NAME "Edith Sitwell" [847,860); NAME "W." [863,865); NAME "D. Snodgrass" [866,878); NAME "Stephen Spender" [881,896); NAME "Wallace Stevens" [899,914); NAME "Allen Tate" [917,927); NAME "Dylan Thomas" [930,942); NAME "R." [945,947); NAME "S. Thomas" [948,957); NAME "Charles Tomlinson" [960,977); NAME "Vernon Watkins" [980,994); NAME "Richard Wilbur" [997,1011); NAME "William Carlos Williams" [1014,1037); NAME "James Wright" [1040,1052); NAME "W. B. Yeats" [1055,1066)
- **ggml:** NAME "Conrad Aiken" [0,12); NAME "W." [15,17); NAME "H. Auden" [18,26); NAME "George Barker" [29,42); NAME "John Berryman" [45,58); NAME "Robert Bly" [61,71); NAME "Hart Crane" [74,84); NAME "E." [87,89); NAME "E. Cummings" [90,101); NAME "Donald Davie" [104,116); NAME "James Dickey" [119,131); LOCATION "H" [134,135); NAME "Keith Douglas" [143,156); NAME "Richard Eberhart" [159,175); LOCATION "S" [181,182); NAME "William Empson" [192,206); NAME "David Gascoyne" [209,223); NAME "W." [226,228); NAME "S. Graham" [229,238); NAME "Robert Graves" [241,254); NAME "Thom Gunn" [257,266); NAME "John Heath-Stubbs" [269,286); NAME "Geoffrey Hill" [289,302); NAME "Gerard Manley Hopkins" [305,326); NAME "Ted Hughes" [329,339); NAME "T." [342,344); NAME "E. Hulme" [345,353); NAME "David Jones" [356,367); NAME "Philip Larkin" [370,383); NAME "D." [386,388); NAME "H. Lawrence" [389,400); NAME "Denise Levertov" [403,418); NAME "C. Day Lewis" [421,433); NAME "Robert Lowell" [436,449); NAME "Norman MacCaig" [452,466); NAME "Hugh MacDiarmid" [469,484); NAME "Louis MacNeice" [487,501); NAME "Charles Madge" [504,517); NAME "S. Merwin" [523,532); NAME "Christopher Middleton" [535,556); NAME "Harold Monro" [559,571); NAME "Marianne Moore" [574,588); NAME "Edwin Muir" [591,601); NAME "Howard Nemerov" [604,618); NAME "Charles Olson" [621,634); NAME "Wilfred Owen" [637,649); NAME "Sylvia Plath" [652,664); NAME "Ezra Pound" [667,677); NAME "Kathleen Raine" [695,709); NAME "John Crowe Ransom" [712,729); NAME "Herbert Read" [732,744); NAME "Laura Riding" [747,759); NAME "Anne Ridler" [762,773); NAME "Michael Roberts" [776,791); NAME "Theodore Roethke" [794,810); NAME "Isaac Rosenberg" [813,828); NAME "Louis Simpson" [831,844); NAME "Edith Sitwell" [847,860); NAME "W." [863,865); NAME "D. Snodgrass" [866,878); NAME "Stephen Spender" [881,896); NAME "Wallace Stevens" [899,914); NAME "Allen Tate" [917,927); NAME "Dylan Thomas" [930,942); NAME "R." [945,947); NAME "S. Thomas" [948,957); NAME "Charles Tomlinson" [960,977); NAME "Vernon Watkins" [980,994); NAME "Richard Wilbur" [997,1011); NAME "William Carlos Williams" [1014,1037); NAME "James Wright" [1040,1052); NAME "W. B. Yeats" [1055,1066)
- **fp32 public:** NAME "Conrad Aiken" [0,12); NAME "W." [15,17); NAME "H. Auden" [18,26); NAME "George Barker" [29,42); NAME "John Berryman" [45,58); NAME "Robert Bly" [61,71); NAME "Hart Crane" [74,84); NAME "E." [87,89); NAME "E. Cummings" [90,101); NAME "Donald Davie" [104,116); NAME "James Dickey" [119,131); LOCATION "H" [134,135); NAME "Keith Douglas" [143,156); NAME "Richard Eberhart" [159,175); LOCATION "T" [178,179); LOCATION "S" [181,182); NAME "William Empson" [192,206); NAME "David Gascoyne" [209,223); NAME "W." [226,228); NAME "S. Graham" [229,238); NAME "Robert Graves" [241,254); NAME "Thom Gunn" [257,266); NAME "John Heath-Stubbs" [269,286); NAME "Geoffrey Hill" [289,302); NAME "Gerard Manley Hopkins" [305,326); NAME "Ted Hughes" [329,339); NAME "T." [342,344); NAME "E. Hulme" [345,353); NAME "David Jones" [356,367); NAME "Philip Larkin" [370,383); NAME "D." [386,388); NAME "H. Lawrence" [389,400); NAME "Denise Levertov" [403,418); NAME "C. Day Lewis" [421,433); NAME "Robert Lowell" [436,449); NAME "Norman MacCaig" [452,466); NAME "Hugh MacDiarmid" [469,484); NAME "Louis MacNeice" [487,501); NAME "Charles Madge" [504,517); NAME "S. Merwin" [523,532); NAME "Christopher Middleton" [535,556); NAME "Harold Monro" [559,571); NAME "Marianne Moore" [574,588); NAME "Edwin Muir" [591,601); NAME "Howard Nemerov" [604,618); NAME "Charles Olson" [621,634); NAME "Wilfred Owen" [637,649); NAME "Sylvia Plath" [652,664); NAME "Ezra Pound" [667,677); NAME "Kathleen Raine" [695,709); NAME "John Crowe Ransom" [712,729); NAME "Herbert Read" [732,744); NAME "Laura Riding" [747,759); NAME "Anne Ridler" [762,773); NAME "Michael Roberts" [776,791); NAME "Theodore Roethke" [794,810); NAME "Isaac Rosenberg" [813,828); NAME "Louis Simpson" [831,844); NAME "Edith Sitwell" [847,860); NAME "W." [863,865); NAME "D. Snodgrass" [866,878); NAME "Stephen Spender" [881,896); NAME "Wallace Stevens" [899,914); NAME "Allen Tate" [917,927); NAME "Dylan Thomas" [930,942); NAME "R." [945,947); NAME "S. Thomas" [948,957); NAME "Charles Tomlinson" [960,977); NAME "Vernon Watkins" [980,994); NAME "Richard Wilbur" [997,1011); NAME "William Carlos Williams" [1014,1037); NAME "James Wright" [1040,1052); NAME "W. B. Yeats" [1055,1066)
- **Python q8_0/q6_K public:** NAME "Conrad Aiken" [0,12); NAME "W." [15,17); NAME "H. Auden" [18,26); NAME "George Barker" [29,42); NAME "John Berryman" [45,58); NAME "Robert Bly" [61,71); NAME "Hart Crane" [74,84); NAME "E." [87,89); NAME "E. Cummings" [90,101); NAME "Donald Davie" [104,116); NAME "James Dickey" [119,131); LOCATION "H" [134,135); NAME "Keith Douglas" [143,156); NAME "Richard Eberhart" [159,175); LOCATION "S" [181,182); NAME "William Empson" [192,206); NAME "David Gascoyne" [209,223); NAME "W." [226,228); NAME "S. Graham" [229,238); NAME "Robert Graves" [241,254); NAME "Thom Gunn" [257,266); NAME "John Heath-Stubbs" [269,286); NAME "Geoffrey Hill" [289,302); NAME "Gerard Manley Hopkins" [305,326); NAME "Ted Hughes" [329,339); NAME "T." [342,344); NAME "E. Hulme" [345,353); NAME "David Jones" [356,367); NAME "Philip Larkin" [370,383); NAME "D." [386,388); NAME "H. Lawrence" [389,400); NAME "Denise Levertov" [403,418); NAME "C. Day Lewis" [421,433); NAME "Robert Lowell" [436,449); NAME "Norman MacCaig" [452,466); NAME "Hugh MacDiarmid" [469,484); NAME "Louis MacNeice" [487,501); NAME "Charles Madge" [504,517); NAME "S. Merwin" [523,532); NAME "Christopher Middleton" [535,556); NAME "Harold Monro" [559,571); NAME "Marianne Moore" [574,588); NAME "Edwin Muir" [591,601); NAME "Howard Nemerov" [604,618); NAME "Charles Olson" [621,634); NAME "Wilfred Owen" [637,649); NAME "Sylvia Plath" [652,664); NAME "Ezra Pound" [667,677); NAME "Kathleen Raine" [695,709); NAME "John Crowe Ransom" [712,729); NAME "Herbert Read" [732,744); NAME "Laura Riding" [747,759); NAME "Anne Ridler" [762,773); NAME "Michael Roberts" [776,791); NAME "Theodore Roethke" [794,810); NAME "Isaac Rosenberg" [813,828); NAME "Louis Simpson" [831,844); NAME "Edith Sitwell" [847,860); NAME "W." [863,865); NAME "D. Snodgrass" [866,878); NAME "Stephen Spender" [881,896); NAME "Wallace Stevens" [899,914); NAME "Allen Tate" [917,927); NAME "Dylan Thomas" [930,942); NAME "R." [945,947); NAME "S. Thomas" [948,957); NAME "Charles Tomlinson" [960,977); NAME "Vernon Watkins" [980,994); NAME "Richard Wilbur" [997,1011); NAME "William Carlos Williams" [1014,1037); NAME "James Wright" [1040,1052); NAME "W. B. Yeats" [1055,1066)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(56, 17, 11); ggml TP/FP/FN=(56, 16, 11).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| - (context) | [176,177) | 0 | O 0.995648; B-LOC 0.000780 | O 0.995771; B-LOC 0.000745 | O 0.995766; B-LOC 0.000743 |
| T | [178,179) | 0 | B-LOC 0.722802; B-PER 0.191665 | B-LOC 0.661427; B-PER 0.243234 | B-LOC 0.639767; B-PER 0.260346 |
| . | [179,180) | 0 | B-PER 0.554580; B-LOC 0.347377 | B-PER 0.629864; B-LOC 0.279528 | B-PER 0.634453; B-LOC 0.273363 |
| S (context) | [181,182) | 0 | B-LOC 0.901719; B-PER 0.067092 | B-LOC 0.866210; B-PER 0.098167 | B-LOC 0.842963; B-PER 0.118984 |
| - (context) | [176,177) | 1 | O 0.996012; B-PER 0.000875 | O 0.996167; B-PER 0.000830 | O 0.996181; B-PER 0.000811 |
| T | [178,179) | 1 | B-PER 0.958500; B-LOC 0.032057 | B-PER 0.963349; B-LOC 0.027856 | B-PER 0.956865; B-LOC 0.033062 |
| . | [179,180) | 1 | B-PER 0.983012; B-LOC 0.012282 | B-PER 0.984788; B-LOC 0.010813 | B-PER 0.983021; B-LOC 0.012225 |
| S (context) | [181,182) | 1 | B-PER 0.973891; B-LOC 0.022646 | B-PER 0.977118; B-LOC 0.019679 | B-PER 0.973830; B-LOC 0.022653 |

<a id="case-11"></a>
### 11. wikiann/en/79 — (a)

'' Macrobathra monoclina ''

- **Gold:** LOCATION "Macrobathra monoclina" [3,24)
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "Macrobathra" [3,14)
- **fp32 public:** ORGANIZATION "Macrobathra" [3,14)
- **Python q8_0/q6_K public:** ORGANIZATION "Macrobathra" [3,14)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [1,2) | 0 | O 0.999736; I-MISC 0.000063 | O 0.999735; I-MISC 0.000063 | O 0.999739; I-MISC 0.000061 |
| Mac | [3,6) | 0 | B-ORG 0.652399; B-PER 0.152802 | B-ORG 0.644267; B-PER 0.156867 | B-ORG 0.657100; B-MISC 0.150305 |
| ##ro | [6,8) | 0 | B-ORG 0.817932; B-MISC 0.084780 | B-ORG 0.813521; B-MISC 0.086829 | B-ORG 0.823224; B-MISC 0.082091 |
| ##bat | [8,11) | 0 | B-ORG 0.890918; B-PER 0.044035 | B-ORG 0.887282; B-PER 0.046132 | B-ORG 0.893651; B-PER 0.043409 |
| ##hra | [11,14) | 0 | B-ORG 0.694462; B-MISC 0.143324 | B-ORG 0.683391; B-MISC 0.149784 | B-ORG 0.697761; B-MISC 0.142463 |
| mon (context) | [15,18) | 0 | I-MISC 0.367715; O 0.237249 | I-MISC 0.380242; I-ORG 0.239849 | I-MISC 0.394988; I-ORG 0.237553 |

<a id="case-12"></a>
### 12. wikiann/en/87 — (a)

Shahid Beheshti University of Medical Sciences

- **Gold:** ORGANIZATION "Shahid Beheshti University of Medical Sciences" [0,46)
- **OpenVINO:** NAME "Shahid" [0,6)
- **ggml:** NAME "Shahid Beheshti" [0,15)
- **fp32 public:** NAME "Shahid Beheshti" [0,15)
- **Python q8_0/q6_K public:** NAME "Shahid Beheshti" [0,15)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Shah | [0,4) | 0 | B-PER 0.989933; B-ORG 0.008765 | B-PER 0.990702; B-ORG 0.008046 | B-PER 0.987368; B-ORG 0.011186 |
| ##id | [4,6) | 0 | B-PER 0.890269; B-ORG 0.106529 | B-PER 0.899706; B-ORG 0.097211 | B-PER 0.846486; B-ORG 0.149800 |
| Be | [7,9) | 0 | I-PER 0.997515; O 0.000732 | I-PER 0.997577; O 0.000717 | I-PER 0.997418; I-ORG 0.000777 |
| ##hes | [9,12) | 0 | I-PER 0.997248; I-ORG 0.000931 | I-PER 0.997320; I-ORG 0.000895 | I-PER 0.997132; I-ORG 0.001005 |
| ##ht | [12,14) | 0 | I-PER 0.996275; I-ORG 0.001406 | I-PER 0.996366; I-ORG 0.001362 | I-PER 0.996010; I-ORG 0.001582 |
| ##i | [14,15) | 0 | I-PER 0.480177; I-ORG 0.480050 | I-PER 0.494480; I-ORG 0.465673 | I-ORG 0.558632; I-PER 0.403862 |
| University (context) | [16,26) | 0 | I-ORG 0.923982; I-PER 0.043523 | I-ORG 0.917597; I-PER 0.047905 | I-ORG 0.928744; I-PER 0.039309 |

<a id="case-13"></a>
### 13. wikiann/en/91 — (a)

Five Borders shops in Oxford Street , Llantrisant , Blanchardstown , Swindon and London Colney were closed in July 2009 and replaced by New Look .

- **Gold:** ORGANIZATION "Oxford Street" [22,35); LOCATION "Llantrisant" [38,49); LOCATION "Blanchardstown" [52,66); LOCATION "Swindon" [69,76); LOCATION "London Colney" [81,94); ORGANIZATION "New Look" [136,144)
- **OpenVINO:** ORGANIZATION "Borders" [5,12); LOCATION "Oxford Street" [22,35); ORGANIZATION "Llantrisant" [38,49); LOCATION "Blanchardstown" [52,66); ORGANIZATION "Swindon" [69,76); ORGANIZATION "New Look" [136,144)
- **ggml:** LOCATION "Oxford Street" [22,35); ORGANIZATION "Llantrisant" [38,49); LOCATION "Blanchardstown" [52,66); ORGANIZATION "Swindon" [69,76); ORGANIZATION "New Look" [136,144)
- **fp32 public:** LOCATION "Oxford Street" [22,35); ORGANIZATION "Llantrisant" [38,49); LOCATION "Blanchardstown" [52,66); ORGANIZATION "Swindon" [69,76); ORGANIZATION "New Look" [136,144)
- **Python q8_0/q6_K public:** LOCATION "Oxford Street" [22,35); ORGANIZATION "Llantrisant" [38,49); LOCATION "Blanchardstown" [52,66); ORGANIZATION "Swindon" [69,76); ORGANIZATION "New Look" [136,144)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 4, 4); ggml TP/FP/FN=(2, 3, 4).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Five (context) | [0,4) | 0 | O 0.993057; B-ORG 0.005053 | O 0.992294; B-ORG 0.005664 | O 0.991270; B-ORG 0.006522 |
| Borders | [5,12) | 0 | B-ORG 0.612349; I-ORG 0.318417 | B-ORG 0.582299; I-ORG 0.346079 | B-ORG 0.534196; I-ORG 0.386648 |
| shops (context) | [13,18) | 0 | O 0.999429; I-ORG 0.000453 | O 0.999412; I-ORG 0.000469 | O 0.999421; I-ORG 0.000459 |

<a id="case-14"></a>
### 14. wikiann/en/98 — (a)

Vandino and Ugolino Vivaldi

- **Gold:** NAME "Vandino and Ugolino Vivaldi" [0,27)
- **OpenVINO:** ORGANIZATION "Vandino" [0,7); ORGANIZATION "Ugolino" [12,19)
- **ggml:** NAME "Vandino" [0,7); NAME "Ugolino Vivaldi" [12,27)
- **fp32 public:** NAME "Vandino" [0,7); NAME "Ugolino Vivaldi" [12,27)
- **Python q8_0/q6_K public:** NAME "Vandino" [0,7); NAME "Ugolino Vivaldi" [12,27)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Van | [0,3) | 0 | B-PER 0.841220; B-ORG 0.146570 | B-PER 0.867148; B-ORG 0.121711 | B-PER 0.848840; B-ORG 0.139016 |
| ##din | [3,6) | 0 | B-PER 0.619278; B-ORG 0.360689 | B-PER 0.656319; B-ORG 0.324665 | B-PER 0.618156; B-ORG 0.361324 |
| ##o | [6,7) | 0 | B-PER 0.682646; B-ORG 0.299736 | B-PER 0.720709; B-ORG 0.262514 | B-PER 0.693759; B-ORG 0.288074 |
| and (context) | [8,11) | 0 | O 0.986035; I-ORG 0.005903 | O 0.986401; I-ORG 0.005706 | O 0.986294; I-ORG 0.005727 |
| U | [12,13) | 0 | B-PER 0.749359; B-ORG 0.165265 | B-PER 0.786898; B-ORG 0.132873 | B-PER 0.768274; B-ORG 0.148823 |
| ##gol | [13,16) | 0 | B-PER 0.631338; B-ORG 0.304224 | B-PER 0.685346; B-ORG 0.254274 | B-PER 0.660606; B-ORG 0.277062 |
| ##ino | [16,19) | 0 | B-PER 0.941819; B-ORG 0.041695 | B-PER 0.954049; B-ORG 0.031412 | B-PER 0.946830; B-ORG 0.036783 |
| Viva | [20,24) | 0 | I-PER 0.979114; I-MISC 0.005636 | I-PER 0.980453; I-MISC 0.005364 | I-PER 0.978326; I-MISC 0.005824 |
| ##ld | [24,26) | 0 | I-PER 0.959572; I-MISC 0.014967 | I-PER 0.962823; I-MISC 0.013938 | I-PER 0.958937; I-MISC 0.014967 |
| ##i | [26,27) | 0 | I-PER 0.845095; O 0.059598 | I-PER 0.851422; O 0.057518 | I-PER 0.837686; O 0.063244 |

<a id="case-15"></a>
### 15. wikiann/en/100 — (a)

'' Autosticha pelodes '' Meyrick , 1928

- **Gold:** LOCATION "Autosticha pelodes" [3,21)
- **OpenVINO:** NAME "Meyrick" [25,32)
- **ggml:** NAME "Autosticha" [3,13); NAME "Meyrick" [25,32)
- **fp32 public:** NAME "Autosticha" [3,13); NAME "Meyrick" [25,32)
- **Python q8_0/q6_K public:** NAME "Autosticha" [3,13); NAME "Meyrick" [25,32)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [1,2) | 0 | O 0.999649; I-MISC 0.000115 | O 0.999649; I-MISC 0.000115 | O 0.999648; I-MISC 0.000116 |
| Auto | [3,7) | 0 | B-PER 0.695905; B-MISC 0.188409 | B-PER 0.698847; B-MISC 0.187935 | B-PER 0.705675; B-MISC 0.180572 |
| ##stic | [7,11) | 0 | B-PER 0.793150; B-MISC 0.108827 | B-PER 0.801529; B-MISC 0.105719 | B-PER 0.802343; B-MISC 0.102078 |
| ##ha | [11,13) | 0 | B-PER 0.924970; B-MISC 0.033184 | B-PER 0.928739; B-MISC 0.032055 | B-PER 0.924949; B-MISC 0.033415 |
| p (context) | [14,15) | 0 | O 0.841193; I-PER 0.057480 | O 0.830688; I-PER 0.063049 | O 0.832814; I-MISC 0.061195 |

<a id="case-16"></a>
### 16. wikiann/en/101 — (a)

Cities Built on Sand

- **Gold:** LOCATION "Cities Built on Sand" [0,20)
- **OpenVINO:** ORGANIZATION "Cities Built on" [0,15)
- **ggml:** ORGANIZATION "Cities Built on Sand" [0,20)
- **fp32 public:** ORGANIZATION "Cities Built on Sand" [0,20)
- **Python q8_0/q6_K public:** ORGANIZATION "Cities Built on Sand" [0,20)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Cities | [0,6) | 0 | B-ORG 0.952194; O 0.039596 | B-ORG 0.954895; O 0.037225 | B-ORG 0.952323; O 0.039524 |
| Built | [7,12) | 0 | I-ORG 0.882359; O 0.106286 | I-ORG 0.890832; O 0.098542 | I-ORG 0.877342; O 0.111317 |
| on | [13,15) | 0 | I-ORG 0.951998; O 0.037071 | I-ORG 0.956133; O 0.033447 | I-ORG 0.950922; O 0.038364 |
| Sand | [16,20) | 0 | I-ORG 0.842425; O 0.143278 | I-ORG 0.856366; O 0.129974 | I-ORG 0.845893; O 0.139943 |

<a id="case-17"></a>
### 17. wikiann/en/111 — (a)

Dwarf flying fox

- **Gold:** LOCATION "Dwarf flying fox" [0,16)
- **OpenVINO:** ∅
- **ggml:** MISC "Dwarf" [0,5)
- **fp32 public:** MISC "Dwarf" [0,5)
- **Python q8_0/q6_K public:** MISC "Dwarf" [0,5)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| D | [0,1) | 0 | B-MISC 0.757518; B-PER 0.136763 | B-MISC 0.745680; B-PER 0.146907 | B-MISC 0.744522; B-PER 0.144606 |
| ##war | [1,4) | 0 | B-MISC 0.750380; B-PER 0.141473 | B-MISC 0.745362; B-PER 0.146586 | B-MISC 0.740398; B-PER 0.148412 |
| ##f | [4,5) | 0 | B-MISC 0.798215; B-PER 0.110450 | B-MISC 0.788207; B-PER 0.118693 | B-MISC 0.789688; B-PER 0.116137 |
| flying (context) | [6,12) | 0 | O 0.999592; I-MISC 0.000097 | O 0.999577; I-MISC 0.000100 | O 0.999586; I-MISC 0.000098 |

<a id="case-18"></a>
### 18. wikiann/en/128 — (a)

St. Louis Wrestling Hall of Fame

- **Gold:** ORGANIZATION "St. Louis Wrestling Hall of Fame" [0,32)
- **OpenVINO:** ORGANIZATION "St. Louis Wrestling" [0,19)
- **ggml:** ORGANIZATION "St. Louis" [0,9)
- **fp32 public:** ORGANIZATION "St. Louis" [0,9)
- **Python q8_0/q6_K public:** ORGANIZATION "St. Louis" [0,9)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| St | [0,2) | 0 | B-ORG 0.940969; B-LOC 0.053781 | B-ORG 0.937775; B-LOC 0.056897 | B-ORG 0.937483; B-LOC 0.057066 |
| . | [2,3) | 0 | B-ORG 0.896706; B-LOC 0.093827 | B-ORG 0.891381; B-LOC 0.098795 | B-ORG 0.894262; B-LOC 0.095808 |
| Louis | [4,9) | 0 | I-ORG 0.933042; I-LOC 0.059490 | I-ORG 0.930586; I-LOC 0.062132 | I-ORG 0.936023; I-LOC 0.056906 |
| Wrestling | [10,19) | 0 | I-MISC 0.546809; I-ORG 0.285231 | I-MISC 0.522060; I-ORG 0.301436 | I-MISC 0.528994; I-ORG 0.294872 |
| Hall (context) | [20,24) | 0 | I-MISC 0.872154; B-MISC 0.104534 | I-MISC 0.867668; B-MISC 0.106634 | I-MISC 0.864632; B-MISC 0.109732 |

<a id="case-19"></a>
### 19. wikiann/en/140 — (a)

'' Pyrausta virginalis '' Duponchel , 1832

- **Gold:** LOCATION "Pyrausta virginalis" [3,22)
- **OpenVINO:** NAME "Duponchel" [26,35)
- **ggml:** NAME "Pyrausta" [3,11); NAME "Duponchel" [26,35)
- **fp32 public:** NAME "Pyrausta" [3,11); NAME "Duponchel" [26,35)
- **Python q8_0/q6_K public:** NAME "Pyrausta" [3,11); NAME "Duponchel" [26,35)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [1,2) | 0 | O 0.999752; I-MISC 0.000076 | O 0.999756; I-MISC 0.000075 | O 0.999753; I-MISC 0.000076 |
| P | [3,4) | 0 | B-PER 0.622658; B-MISC 0.113158 | B-PER 0.630096; B-MISC 0.113051 | B-PER 0.640219; B-MISC 0.104691 |
| ##yra | [4,7) | 0 | B-PER 0.686378; B-MISC 0.134651 | B-PER 0.693228; B-MISC 0.132462 | B-PER 0.700995; B-MISC 0.125693 |
| ##ust | [7,10) | 0 | B-PER 0.743116; B-ORG 0.135411 | B-PER 0.750883; B-ORG 0.127921 | B-PER 0.757563; B-ORG 0.124070 |
| ##a | [10,11) | 0 | B-PER 0.852787; O 0.046111 | B-PER 0.853155; O 0.045725 | B-PER 0.853759; O 0.046293 |
| virgin (context) | [12,18) | 0 | O 0.996610; I-MISC 0.001014 | O 0.996820; I-MISC 0.000963 | O 0.997194; I-MISC 0.000871 |

<a id="case-20"></a>
### 20. wikiann/en/173 — (c)

Przerębska Huta , Kościerzyna County

- **Gold:** LOCATION "Przerębska Huta , Kościerzyna County" [0,36)
- **OpenVINO:** LOCATION "Kościerzyna" [18,29)
- **ggml:** ∅
- **fp32 public:** ORGANIZATION "Kościerzyna" [18,29)
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [16,17) | 0 | O 0.998366; I-ORG 0.000948 | O 0.998334; I-ORG 0.000971 | O 0.998336; I-ORG 0.000972 |
| Ko | [18,20) | 0 | B-ORG 0.636235; B-LOC 0.357366 | B-ORG 0.588936; B-LOC 0.404518 | B-ORG 0.577810; B-LOC 0.415714 |
| ##ś | [20,21) | 0 | B-ORG 0.864732; B-LOC 0.131385 | B-ORG 0.845399; B-LOC 0.150512 | B-ORG 0.841425; B-LOC 0.154491 |
| ##cier | [21,25) | 0 | B-ORG 0.604657; B-LOC 0.390116 | B-ORG 0.557032; B-LOC 0.437608 | B-ORG 0.554198; B-LOC 0.440446 |
| ##zy | [25,27) | 0 | B-LOC 0.788677; B-ORG 0.206684 | B-LOC 0.812920; B-ORG 0.182583 | B-LOC 0.812360; B-ORG 0.183219 |
| ##na | [27,29) | 0 | B-LOC 0.525955; B-ORG 0.469198 | B-LOC 0.569844; B-ORG 0.425344 | B-LOC 0.560838; B-ORG 0.434375 |
| County (context) | [30,36) | 0 | I-ORG 0.913527; I-LOC 0.077614 | I-ORG 0.894709; I-LOC 0.095662 | I-ORG 0.898207; I-LOC 0.092477 |

<a id="case-21"></a>
### 21. wikiann/en/194 — (a)

** Sancho II ( 1223–1247 )

- **Gold:** NAME "Sancho II" [3,12)
- **OpenVINO:** ∅
- **ggml:** LOCATION "Sancho II" [3,12)
- **fp32 public:** LOCATION "Sancho II" [3,12)
- **Python q8_0/q6_K public:** LOCATION "Sancho II" [3,12)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| * (context) | [1,2) | 0 | O 0.995747; B-MISC 0.001746 | O 0.996038; B-MISC 0.001601 | O 0.996081; B-MISC 0.001594 |
| San | [3,6) | 0 | B-LOC 0.938720; B-ORG 0.039909 | B-LOC 0.938025; B-ORG 0.040041 | B-LOC 0.944459; B-ORG 0.035207 |
| ##cho | [6,9) | 0 | B-LOC 0.919590; B-ORG 0.051606 | B-LOC 0.918560; B-ORG 0.052000 | B-LOC 0.926411; B-ORG 0.046252 |
| II | [10,12) | 0 | I-LOC 0.566516; I-ORG 0.227612 | I-LOC 0.563898; I-ORG 0.228437 | I-LOC 0.594835; I-ORG 0.211678 |
| ( (context) | [13,14) | 0 | O 0.999905; I-MISC 0.000033 | O 0.999906; I-MISC 0.000033 | O 0.999905; I-MISC 0.000033 |

<a id="case-22"></a>
### 22. wikiann/en/205 — (a)

Since Texas Instruments was one of the investors in P.A .

- **Gold:** ORGANIZATION "Texas Instruments" [6,23)
- **OpenVINO:** ORGANIZATION "Texas Instruments" [6,23); ORGANIZATION "A" [54,55)
- **ggml:** ORGANIZATION "Texas Instruments" [6,23); LOCATION "P.A" [52,55)
- **fp32 public:** ORGANIZATION "Texas Instruments" [6,23); LOCATION "P.A" [52,55)
- **Python q8_0/q6_K public:** ORGANIZATION "Texas Instruments" [6,23); LOCATION "P.A" [52,55)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 0); ggml TP/FP/FN=(1, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| in (context) | [49,51) | 0 | O 0.999949; I-ORG 0.000012 | O 0.999949; I-ORG 0.000013 | O 0.999948; I-ORG 0.000013 |
| P | [52,53) | 0 | B-LOC 0.845089; B-MISC 0.067885 | B-LOC 0.817443; B-MISC 0.080719 | B-LOC 0.831569; B-ORG 0.073857 |
| . | [53,54) | 0 | B-LOC 0.954097; B-ORG 0.021181 | B-LOC 0.948049; B-ORG 0.023776 | B-LOC 0.950338; B-ORG 0.021416 |
| A | [54,55) | 0 | B-LOC 0.840297; B-ORG 0.122346 | B-LOC 0.817677; B-ORG 0.139128 | B-LOC 0.835189; B-ORG 0.124162 |
| . (context) | [56,57) | 0 | O 0.893228; I-ORG 0.034079 | O 0.889582; I-ORG 0.035741 | O 0.888745; I-ORG 0.036129 |

<a id="case-23"></a>
### 23. wikiann/en/214 — (a)

Eleonorenhain : Lenora B,66

- **Gold:** LOCATION "Lenora" [16,22)
- **OpenVINO:** NAME "Lenora B" [16,24)
- **ggml:** NAME "Lenora" [16,22)
- **fp32 public:** NAME "Lenora" [16,22)
- **Python q8_0/q6_K public:** NAME "Lenora" [16,22)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| : (context) | [14,15) | 0 | O 0.999693; B-PER 0.000073 | O 0.999691; B-PER 0.000074 | O 0.999657; B-PER 0.000080 |
| Len | [16,19) | 0 | B-PER 0.835097; B-ORG 0.132411 | B-PER 0.831058; B-ORG 0.132522 | B-PER 0.800165; B-ORG 0.158054 |
| ##ora | [19,22) | 0 | B-PER 0.962863; B-ORG 0.033713 | B-PER 0.964960; B-ORG 0.031538 | B-PER 0.958703; B-ORG 0.037437 |
| B | [23,24) | 0 | O 0.607773; I-PER 0.189299 | O 0.585624; I-PER 0.210624 | O 0.586438; I-PER 0.199137 |
| , (context) | [24,25) | 0 | O 0.999773; I-ORG 0.000074 | O 0.999772; I-ORG 0.000074 | O 0.999761; I-ORG 0.000077 |

<a id="case-24"></a>
### 24. wikiann/en/220 — (a)

`` Boogie Wonderland '' – Earth , Wind and Fire

- **Gold:** ORGANIZATION "Boogie Wonderland" [3,20); ORGANIZATION "Earth , Wind and Fire" [26,47)
- **OpenVINO:** MISC "Boogie Wonderland" [3,20); ORGANIZATION "Earth" [26,31)
- **ggml:** MISC "Boogie Wonderland" [3,20); ORGANIZATION "Earth" [26,31); ORGANIZATION "Wind and Fire" [34,47)
- **fp32 public:** MISC "Boogie Wonderland" [3,20); ORGANIZATION "Earth" [26,31); ORGANIZATION "Wind and Fire" [34,47)
- **Python q8_0/q6_K public:** MISC "Boogie Wonderland" [3,20); ORGANIZATION "Earth" [26,31); ORGANIZATION "Wind and Fire" [34,47)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 2); ggml TP/FP/FN=(0, 3, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [32,33) | 0 | O 0.855940; I-ORG 0.087882 | O 0.864498; I-ORG 0.082633 | O 0.876805; I-ORG 0.074519 |
| Wind | [34,38) | 0 | B-ORG 0.683580; I-ORG 0.101304 | B-ORG 0.680893; I-ORG 0.099307 | B-ORG 0.695551; I-ORG 0.087353 |
| and | [39,42) | 0 | I-ORG 0.845048; O 0.065724 | I-ORG 0.839172; O 0.071483 | I-ORG 0.821075; O 0.085804 |
| Fire | [43,47) | 0 | I-ORG 0.639944; I-LOC 0.164847 | I-ORG 0.635637; I-LOC 0.168066 | I-ORG 0.638863; I-LOC 0.157965 |

<a id="case-25"></a>
### 25. wikiann/en/222 — (a)

' '' 1985 Major League Baseball All-Star Game at the Hubert H. Humphrey Metrodome in Minneapolis

- **Gold:** ORGANIZATION "1985 Major League Baseball All-Star Game" [5,45); ORGANIZATION "Hubert H. Humphrey Metrodome" [53,81); LOCATION "Minneapolis" [85,96)
- **OpenVINO:** MISC "Major League Baseball All-Star Game" [10,45); NAME "Hubert" [53,59); LOCATION "Minneapolis" [85,96)
- **ggml:** MISC "Major League Baseball All-Star Game" [10,45); LOCATION "Hubert H. Humphrey Metrodome" [53,81); LOCATION "Minneapolis" [85,96)
- **fp32 public:** MISC "Major League Baseball All-Star Game" [10,45); LOCATION "Hubert H. Humphrey Metrodome" [53,81); LOCATION "Minneapolis" [85,96)
- **Python q8_0/q6_K public:** MISC "Major League Baseball All-Star Game" [10,45); LOCATION "Hubert H. Humphrey Metrodome" [53,81); LOCATION "Minneapolis" [85,96)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 2, 2); ggml TP/FP/FN=(1, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [49,52) | 0 | O 0.999409; I-LOC 0.000136 | O 0.999409; I-LOC 0.000138 | O 0.999403; I-LOC 0.000140 |
| Hubert | [53,59) | 0 | B-LOC 0.622003; B-ORG 0.337159 | B-LOC 0.629014; B-ORG 0.329014 | B-LOC 0.640136; B-ORG 0.319420 |
| H | [60,61) | 0 | I-LOC 0.766604; I-ORG 0.167217 | I-LOC 0.774672; I-ORG 0.159031 | I-LOC 0.789400; I-ORG 0.149386 |
| . | [61,62) | 0 | I-LOC 0.514745; I-ORG 0.232502 | I-LOC 0.522695; I-ORG 0.227447 | I-LOC 0.539688; I-ORG 0.224585 |
| Humphrey | [63,71) | 0 | I-LOC 0.920326; I-ORG 0.061833 | I-LOC 0.922373; I-ORG 0.059804 | I-LOC 0.925753; I-ORG 0.056586 |
| Metro | [72,77) | 0 | I-LOC 0.890159; I-ORG 0.053222 | I-LOC 0.893361; I-ORG 0.051151 | I-LOC 0.893259; I-ORG 0.048610 |
| ##dom | [77,80) | 0 | I-LOC 0.781916; O 0.136753 | I-LOC 0.788881; O 0.130551 | I-LOC 0.782704; O 0.139611 |
| ##e | [80,81) | 0 | I-LOC 0.755836; O 0.139178 | I-LOC 0.761690; O 0.135584 | I-LOC 0.761468; O 0.141725 |
| in (context) | [82,84) | 0 | O 0.999652; I-LOC 0.000107 | O 0.999655; I-LOC 0.000106 | O 0.999651; I-LOC 0.000108 |

<a id="case-26"></a>
### 26. wikiann/en/224 — (a)

It was included on their May 2014 album Barrel Brothers '' , released on EMPIRE Recordings .

- **Gold:** ORGANIZATION "Barrel Brothers" [40,55); ORGANIZATION "EMPIRE Recordings" [73,90)
- **OpenVINO:** ORGANIZATION "Barrel" [40,46); ORGANIZATION "EMPIRE Recordings" [73,90)
- **ggml:** ORGANIZATION "Barrel Brothers" [40,55); ORGANIZATION "EMPIRE Recordings" [73,90)
- **fp32 public:** ORGANIZATION "Barrel Brothers" [40,55); ORGANIZATION "EMPIRE Recordings" [73,90)
- **Python q8_0/q6_K public:** ORGANIZATION "Barrel Brothers" [40,55); ORGANIZATION "EMPIRE Recordings" [73,90)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(2, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| album (context) | [34,39) | 0 | O 0.999854; I-ORG 0.000043 | O 0.999856; I-ORG 0.000042 | O 0.999854; I-ORG 0.000043 |
| Barr | [40,44) | 0 | B-ORG 0.937489; B-PER 0.032845 | B-ORG 0.938651; B-PER 0.033120 | B-ORG 0.935185; B-PER 0.035087 |
| ##el | [44,46) | 0 | B-ORG 0.963808; B-MISC 0.023520 | B-ORG 0.964676; B-MISC 0.022465 | B-ORG 0.963055; B-MISC 0.023897 |
| Brothers | [47,55) | 0 | I-ORG 0.670659; I-MISC 0.304197 | I-ORG 0.668076; I-MISC 0.306876 | I-ORG 0.677256; I-MISC 0.297387 |
| ' (context) | [56,57) | 0 | I-MISC 0.682345; I-ORG 0.296649 | I-MISC 0.691848; I-ORG 0.287678 | I-MISC 0.683460; I-ORG 0.294964 |

<a id="case-27"></a>
### 27. wikiann/en/226 — (a)

'' Cannonball '' by The Breeders ( co-directed by Kim Gordon )

- **Gold:** ORGANIZATION "Cannonball" [3,13); ORGANIZATION "The Breeders" [20,32); NAME "Kim Gordon" [50,60)
- **OpenVINO:** NAME "The" [20,23); NAME "Kim Gordon" [50,60)
- **ggml:** MISC "Cannonball" [3,13); NAME "The" [20,23); NAME "Kim Gordon" [50,60)
- **fp32 public:** MISC "Cannonball" [3,13); NAME "The" [20,23); NAME "Kim Gordon" [50,60)
- **Python q8_0/q6_K public:** MISC "Cannonball" [3,13); NAME "The" [20,23); NAME "Kim Gordon" [50,60)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 2); ggml TP/FP/FN=(1, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [1,2) | 0 | O 0.999203; I-MISC 0.000416 | O 0.999217; I-MISC 0.000406 | O 0.999246; I-MISC 0.000389 |
| Cannon | [3,9) | 0 | B-MISC 0.819451; I-MISC 0.068415 | B-MISC 0.813084; I-MISC 0.070205 | B-MISC 0.807919; I-MISC 0.068502 |
| ##ball | [9,13) | 0 | B-MISC 0.760141; I-MISC 0.103098 | B-MISC 0.757455; I-MISC 0.101369 | B-MISC 0.746529; I-MISC 0.101449 |
| ' (context) | [14,15) | 0 | O 0.988516; I-MISC 0.010135 | O 0.988888; I-MISC 0.009785 | O 0.989461; I-MISC 0.009239 |

<a id="case-28"></a>
### 28. wikiann/en/232 — (a)

Alex Stiebling - ( WEC , Pancrase , PRIDE , UFC , WFA )

- **Gold:** NAME "Alex Stiebling" [0,14); ORGANIZATION "WEC" [19,22); ORGANIZATION "Pancrase" [25,33); ORGANIZATION "PRIDE" [36,41); ORGANIZATION "UFC" [44,47); ORGANIZATION "WFA" [50,53)
- **OpenVINO:** NAME "Alex Stiebling" [0,14); NAME "WEC" [19,22); NAME "Pancrase" [25,33); NAME "PRIDE" [36,41)
- **ggml:** NAME "Alex Stiebling" [0,14); NAME "WEC" [19,22); NAME "Pancrase" [25,33); NAME "PRIDE" [36,41); ORGANIZATION "UFC" [44,47); ORGANIZATION "WFA" [50,53)
- **fp32 public:** NAME "Alex Stiebling" [0,14); NAME "WEC" [19,22); NAME "Pancrase" [25,33); NAME "PRIDE" [36,41); ORGANIZATION "UFC" [44,47); ORGANIZATION "WFA" [50,53)
- **Python q8_0/q6_K public:** NAME "Alex Stiebling" [0,14); NAME "WEC" [19,22); NAME "Pancrase" [25,33); NAME "PRIDE" [36,41); ORGANIZATION "UFC" [44,47); ORGANIZATION "WFA" [50,53)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 3, 5); ggml TP/FP/FN=(3, 3, 3).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [42,43) | 0 | O 0.999797; I-ORG 0.000049 | O 0.999796; I-ORG 0.000049 | O 0.999793; I-ORG 0.000049 |
| UFC | [44,47) | 0 | B-ORG 0.812919; B-PER 0.137053 | B-ORG 0.801384; B-PER 0.145752 | B-ORG 0.787042; B-PER 0.157447 |
| , (context) | [48,49) | 0 | O 0.999826; I-ORG 0.000046 | O 0.999826; I-ORG 0.000046 | O 0.999825; I-ORG 0.000045 |
| W | [50,51) | 0 | B-ORG 0.886153; O 0.049404 | B-ORG 0.880404; O 0.051679 | B-ORG 0.880541; O 0.050896 |
| ##FA | [51,53) | 0 | B-ORG 0.839543; B-MISC 0.058390 | B-ORG 0.832647; B-MISC 0.061984 | B-ORG 0.829154; B-MISC 0.064185 |
| ) (context) | [54,55) | 0 | O 0.999773; B-MISC 0.000055 | O 0.999771; B-MISC 0.000055 | O 0.999771; B-MISC 0.000055 |

<a id="case-29"></a>
### 29. wikiann/en/253 — (a)

1989 National Invitation Tournament

- **Gold:** ORGANIZATION "1989 National Invitation Tournament" [0,35)
- **OpenVINO:** MISC "National Invitation Tournament" [5,35)
- **ggml:** MISC "National Invitation" [5,24)
- **fp32 public:** MISC "National Invitation" [5,24)
- **Python q8_0/q6_K public:** MISC "National Invitation" [5,24)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 1989 (context) | [0,4) | 0 | O 0.973728; B-MISC 0.017554 | O 0.973749; B-MISC 0.017406 | O 0.973220; B-MISC 0.017987 |
| National | [5,13) | 0 | B-MISC 0.995827; B-ORG 0.001688 | B-MISC 0.995592; B-ORG 0.001783 | B-MISC 0.995913; B-ORG 0.001623 |
| In | [14,16) | 0 | I-MISC 0.993564; O 0.002787 | I-MISC 0.993247; O 0.003028 | I-MISC 0.993596; O 0.002791 |
| ##vitation | [16,24) | 0 | I-MISC 0.976192; O 0.016851 | I-MISC 0.973408; O 0.019326 | I-MISC 0.976298; O 0.016723 |
| Tournament | [25,35) | 0 | O 0.578053; I-MISC 0.413515 | O 0.584087; I-MISC 0.407514 | O 0.540743; I-MISC 0.450790 |

<a id="case-30"></a>
### 30. wikiann/en/261 — (a)

People 's Artist of the Russian SFSR 1958

- **Gold:** ORGANIZATION "People 's Artist of the Russian SFSR" [0,36)
- **OpenVINO:** ∅
- **ggml:** MISC "Russian" [24,31)
- **fp32 public:** MISC "Russian" [24,31)
- **Python q8_0/q6_K public:** MISC "Russian" [24,31)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [20,23) | 0 | O 0.889429; I-MISC 0.094605 | O 0.902057; I-MISC 0.083129 | O 0.929706; I-MISC 0.058577 |
| Russian | [24,31) | 0 | B-MISC 0.989251; I-MISC 0.005669 | B-MISC 0.990511; I-MISC 0.004812 | B-MISC 0.991003; I-MISC 0.004282 |
| SF (context) | [32,34) | 0 | O 0.403507; I-MISC 0.352257 | O 0.411807; I-MISC 0.342280 | O 0.426666; I-MISC 0.329908 |

<a id="case-31"></a>
### 31. wikiann/en/272 — (a)

Elgon shrew ( ''C .

- **Gold:** LOCATION "Elgon shrew" [0,11)
- **OpenVINO:** ∅
- **ggml:** LOCATION "C" [16,17)
- **fp32 public:** LOCATION "C" [16,17)
- **Python q8_0/q6_K public:** LOCATION "C" [16,17)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [15,16) | 0 | O 0.997040; B-LOC 0.000934 | O 0.997063; B-LOC 0.000920 | O 0.997480; B-LOC 0.000765 |
| C | [16,17) | 0 | B-LOC 0.733536; O 0.240646 | B-LOC 0.724429; O 0.249802 | B-LOC 0.716473; O 0.257261 |
| . (context) | [18,19) | 0 | O 0.958442; B-LOC 0.010057 | O 0.958097; B-LOC 0.010123 | O 0.958640; B-LOC 0.010001 |

<a id="case-32"></a>
### 32. wikiann/en/303 — (a)

Joseph A. Gavagan ( D )

- **Gold:** NAME "Joseph A. Gavagan" [0,17)
- **OpenVINO:** NAME "Joseph A. Gavagan" [0,17); LOCATION "D" [20,21)
- **ggml:** NAME "Joseph A. Gavagan" [0,17)
- **fp32 public:** NAME "Joseph A. Gavagan" [0,17)
- **Python q8_0/q6_K public:** NAME "Joseph A. Gavagan" [0,17)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(1, 1, 0); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ( (context) | [18,19) | 0 | O 0.999906; I-ORG 0.000015 | O 0.999907; I-ORG 0.000015 | O 0.999907; I-ORG 0.000015 |
| D | [20,21) | 0 | B-LOC 0.620746; O 0.364309 | B-LOC 0.600358; O 0.384543 | B-LOC 0.595937; O 0.389571 |
| ) (context) | [22,23) | 0 | O 0.998926; B-PER 0.000339 | O 0.998901; B-PER 0.000344 | O 0.998865; B-PER 0.000362 |

<a id="case-33"></a>
### 33. wikiann/en/307 — (a)

Index of Falkland Islands-related articles

- **Gold:** LOCATION "Index of Falkland Islands-related articles" [0,42)
- **OpenVINO:** MISC "Index" [0,5); LOCATION "Falkland" [9,17)
- **ggml:** MISC "Falkland" [9,17)
- **fp32 public:** MISC "Falkland" [9,17)
- **Python q8_0/q6_K public:** MISC "Falkland" [9,17)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Index | [0,5) | 0 | B-MISC 0.642117; O 0.305901 | B-MISC 0.680657; O 0.265534 | B-MISC 0.662871; O 0.280993 |
| of (context) | [6,8) | 0 | O 0.648878; I-MISC 0.336934 | O 0.610240; I-MISC 0.374200 | O 0.610315; I-MISC 0.374521 |
| F | [9,10) | 0 | B-LOC 0.460298; B-MISC 0.383425 | B-LOC 0.446709; B-MISC 0.381434 | B-LOC 0.439032; B-MISC 0.383820 |
| ##alk | [10,13) | 0 | B-MISC 0.874411; I-MISC 0.057499 | B-MISC 0.877637; I-MISC 0.064256 | B-MISC 0.876958; I-MISC 0.061193 |
| ##land | [13,17) | 0 | B-LOC 0.857359; B-MISC 0.078739 | B-LOC 0.855849; B-MISC 0.075068 | B-LOC 0.854518; B-MISC 0.074524 |
| Islands (context) | [18,25) | 0 | I-MISC 0.945652; I-LOC 0.052735 | I-MISC 0.950947; I-LOC 0.047450 | I-MISC 0.956669; I-LOC 0.041768 |

<a id="case-34"></a>
### 34. wikiann/en/316 — (a)

Bob Casey , Jr . ( D-PA )

- **Gold:** NAME "Bob Casey , Jr ." [0,16)
- **OpenVINO:** NAME "Bob Casey" [0,9)
- **ggml:** NAME "Bob Casey" [0,9); LOCATION "D-PA" [19,23)
- **fp32 public:** NAME "Bob Casey" [0,9); LOCATION "D-PA" [19,23)
- **Python q8_0/q6_K public:** NAME "Bob Casey" [0,9); LOCATION "D-PA" [19,23)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ( (context) | [17,18) | 0 | O 0.999745; I-LOC 0.000057 | O 0.999755; I-LOC 0.000054 | O 0.999757; I-LOC 0.000054 |
| D | [19,20) | 0 | B-LOC 0.841149; O 0.149870 | B-LOC 0.824717; O 0.166052 | B-LOC 0.819739; O 0.170860 |
| - | [20,21) | 0 | O 0.517348; B-LOC 0.464032 | O 0.552981; B-LOC 0.428749 | O 0.550922; B-LOC 0.430831 |
| PA | [21,23) | 0 | B-LOC 0.493419; O 0.465914 | O 0.486788; B-LOC 0.472055 | O 0.484129; B-LOC 0.475343 |
| ) (context) | [24,25) | 0 | O 0.999638; B-PER 0.000120 | O 0.999649; B-PER 0.000117 | O 0.999640; B-PER 0.000120 |

<a id="case-35"></a>
### 35. wikiann/en/318 — (a)

In the 2007 Swiss Council of States election a total of 212 votes were cast , of which 3 or about 1.4 % were invalid .

- **Gold:** ORGANIZATION "Swiss Council of States election" [12,44)
- **OpenVINO:** ORGANIZATION "Council of States" [18,35)
- **ggml:** ORGANIZATION "Swiss Council of States" [12,35)
- **fp32 public:** ORGANIZATION "Swiss Council of States" [12,35)
- **Python q8_0/q6_K public:** ORGANIZATION "Swiss Council of States" [12,35)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 2007 (context) | [7,11) | 0 | O 0.999472; B-MISC 0.000191 | O 0.999515; B-MISC 0.000171 | O 0.999527; B-MISC 0.000166 |
| Swiss | [12,17) | 0 | B-ORG 0.715919; B-MISC 0.263410 | B-ORG 0.716374; B-MISC 0.262974 | B-ORG 0.705948; B-MISC 0.272157 |
| Council | [18,25) | 0 | I-ORG 0.702542; B-ORG 0.220467 | I-ORG 0.705903; B-ORG 0.218093 | I-ORG 0.696723; B-ORG 0.225613 |
| of | [26,28) | 0 | I-ORG 0.996108; I-MISC 0.002555 | I-ORG 0.996207; I-MISC 0.002480 | I-ORG 0.996192; I-MISC 0.002490 |
| States | [29,35) | 0 | I-ORG 0.995482; I-MISC 0.002498 | I-ORG 0.995566; I-MISC 0.002452 | I-ORG 0.995746; I-MISC 0.002295 |
| election (context) | [36,44) | 0 | O 0.999879; I-ORG 0.000034 | O 0.999878; I-ORG 0.000035 | O 0.999881; I-ORG 0.000034 |

<a id="case-36"></a>
### 36. wikiann/en/319 — (a)

People 's Instinctive Travels and the Paths of Rhythm '' -- A Tribe Called Quest

- **Gold:** ORGANIZATION "People 's Instinctive Travels and the Paths of Rhythm" [0,53); ORGANIZATION "A Tribe Called Quest" [60,80)
- **OpenVINO:** MISC "Tribe" [62,67)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 2); ggml TP/FP/FN=(0, 0, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| A (context) | [60,61) | 0 | O 0.703359; B-ORG 0.172686 | O 0.694150; B-ORG 0.180381 | O 0.725299; B-ORG 0.156973 |
| Tribe | [62,67) | 0 | B-MISC 0.902892; I-MISC 0.035182 | B-MISC 0.901496; I-MISC 0.035610 | B-MISC 0.906764; I-MISC 0.031792 |
| Called (context) | [68,74) | 0 | I-MISC 0.632600; I-ORG 0.341660 | I-MISC 0.631191; I-ORG 0.343650 | I-MISC 0.629522; I-ORG 0.344831 |

<a id="case-37"></a>
### 37. wikiann/en/322 — (a)

Boys Choir of Harlem Feb 23 , 2002

- **Gold:** ORGANIZATION "Boys Choir of Harlem" [0,20)
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "Boys" [0,4)
- **fp32 public:** ORGANIZATION "Boys" [0,4)
- **Python q8_0/q6_K public:** ORGANIZATION "Boys" [0,4)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Boys | [0,4) | 0 | B-ORG 0.770166; O 0.171898 | B-ORG 0.776539; O 0.166829 | B-ORG 0.787209; O 0.156364 |
| Choir (context) | [5,10) | 0 | O 0.390337; I-ORG 0.349635 | O 0.385990; I-ORG 0.350848 | O 0.379435; I-ORG 0.354703 |

<a id="case-38"></a>
### 38. wikiann/en/338 — (a)

Packers - Ray Scott / Tony Canadeo

- **Gold:** ORGANIZATION "Packers" [0,7); NAME "Ray Scott" [10,19); NAME "Tony Canadeo" [22,34)
- **OpenVINO:** ORGANIZATION "Packers" [0,7); NAME "Ray Scott" [10,19); NAME "Tony Canadeo" [22,34)
- **ggml:** NAME "Ray Scott" [10,19); NAME "Tony Canadeo" [22,34)
- **fp32 public:** NAME "Ray Scott" [10,19); NAME "Tony Canadeo" [22,34)
- **Python q8_0/q6_K public:** NAME "Ray Scott" [10,19); NAME "Tony Canadeo" [22,34)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(3, 0, 0); ggml TP/FP/FN=(2, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Packers | [0,7) | 0 | O 0.480087; B-ORG 0.472885 | O 0.494492; B-ORG 0.458836 | O 0.481004; B-ORG 0.475688 |
| - (context) | [8,9) | 0 | O 0.998312; B-MISC 0.000432 | O 0.998346; B-MISC 0.000419 | O 0.998262; B-MISC 0.000447 |

<a id="case-39"></a>
### 39. wikiann/en/344 — (a)

Salve Johannessøn Kallevig

- **Gold:** NAME "Salve Johannessøn Kallevig" [0,26)
- **OpenVINO:** ∅
- **ggml:** NAME "Salve Johannessøn Kallevig" [0,26)
- **fp32 public:** NAME "Salve Johannessøn Kallevig" [0,26)
- **Python q8_0/q6_K public:** NAME "Salve Johannessøn Kallevig" [0,26)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Sal | [0,3) | 0 | B-PER 0.529043; B-ORG 0.439419 | B-PER 0.539474; B-ORG 0.430095 | B-ORG 0.512508; B-PER 0.456392 |
| ##ve | [3,5) | 0 | B-PER 0.713268; B-ORG 0.272982 | B-PER 0.706114; B-ORG 0.280194 | B-PER 0.661256; B-ORG 0.324374 |
| Johannes | [6,14) | 0 | I-PER 0.984453; I-ORG 0.007952 | I-PER 0.984914; I-ORG 0.007682 | I-PER 0.981139; I-ORG 0.010268 |
| ##s | [14,15) | 0 | I-PER 0.985091; I-ORG 0.008934 | I-PER 0.985770; I-ORG 0.008426 | I-PER 0.983319; I-ORG 0.010379 |
| ##ø | [15,16) | 0 | I-PER 0.922540; B-PER 0.034059 | I-PER 0.921402; B-PER 0.036939 | I-PER 0.916184; B-PER 0.036822 |
| ##n | [16,17) | 0 | I-PER 0.941975; B-PER 0.024916 | I-PER 0.943258; B-PER 0.025623 | I-PER 0.941026; B-PER 0.023423 |
| Ka | [18,20) | 0 | I-PER 0.996759; B-LOC 0.000676 | I-PER 0.996969; B-LOC 0.000644 | I-PER 0.996727; B-LOC 0.000682 |
| ##lle | [20,23) | 0 | I-PER 0.995293; I-ORG 0.001022 | I-PER 0.995632; I-ORG 0.000923 | I-PER 0.995311; I-ORG 0.001037 |
| ##vi | [23,25) | 0 | I-PER 0.996339; O 0.000978 | I-PER 0.996622; O 0.000896 | I-PER 0.996252; O 0.000974 |
| ##g | [25,26) | 0 | I-PER 0.994036; O 0.001558 | I-PER 0.994605; O 0.001407 | I-PER 0.993837; I-ORG 0.001618 |

<a id="case-40"></a>
### 40. wikiann/en/355 — (a)

'' Ptychoglene pertunda '' Druce , 1889

- **Gold:** LOCATION "Ptychoglene pertunda" [3,23)
- **OpenVINO:** NAME "Ptychoglene" [3,14)
- **ggml:** NAME "Ptychoglene" [3,14); NAME "Druce" [27,32)
- **fp32 public:** NAME "Ptychoglene" [3,14); NAME "Druce" [27,32)
- **Python q8_0/q6_K public:** NAME "Ptychoglene" [3,14); NAME "Druce" [27,32)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [25,26) | 0 | O 0.999473; I-MISC 0.000143 | O 0.999470; I-MISC 0.000143 | O 0.999455; I-MISC 0.000145 |
| Dr | [27,29) | 0 | B-PER 0.845383; B-ORG 0.080132 | B-PER 0.853606; B-ORG 0.075029 | B-PER 0.851803; B-ORG 0.075693 |
| ##uce | [29,32) | 0 | B-PER 0.891377; B-LOC 0.066061 | B-PER 0.893083; B-LOC 0.066701 | B-PER 0.892242; B-LOC 0.067168 |
| , (context) | [33,34) | 0 | O 0.999419; I-MISC 0.000173 | O 0.999395; I-MISC 0.000177 | O 0.999378; I-MISC 0.000179 |

<a id="case-41"></a>
### 41. wikiann/en/363 — (a)

' '' Gavvy Cravath '' '

- **Gold:** NAME "Gavvy Cravath" [5,18)
- **OpenVINO:** LOCATION "Gavvy Cravath" [5,18)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [3,4) | 0 | O 0.999741; B-PER 0.000073 | O 0.999742; B-PER 0.000073 | O 0.999744; B-PER 0.000071 |
| G | [5,6) | 0 | B-PER 0.685779; B-LOC 0.239563 | B-PER 0.700113; B-LOC 0.223848 | B-PER 0.669801; B-LOC 0.250737 |
| ##av | [6,8) | 0 | B-PER 0.624685; B-LOC 0.281881 | B-PER 0.640245; B-LOC 0.266149 | B-PER 0.611351; B-LOC 0.292995 |
| ##vy | [8,10) | 0 | B-LOC 0.473633; B-PER 0.437938 | B-LOC 0.459711; B-PER 0.451727 | B-LOC 0.480769; B-PER 0.427668 |
| C | [11,12) | 0 | I-PER 0.687430; I-LOC 0.213327 | I-PER 0.697690; I-LOC 0.202777 | I-PER 0.664618; I-LOC 0.230314 |
| ##ra | [12,14) | 0 | I-PER 0.834323; I-LOC 0.121200 | I-PER 0.845724; I-LOC 0.110609 | I-PER 0.824982; I-LOC 0.128596 |
| ##vat | [14,17) | 0 | I-PER 0.861048; I-LOC 0.081313 | I-PER 0.866418; I-LOC 0.076657 | I-PER 0.854665; I-LOC 0.086305 |
| ##h | [17,18) | 0 | I-PER 0.875719; I-LOC 0.054368 | I-PER 0.882842; I-LOC 0.050395 | I-PER 0.869670; I-LOC 0.058123 |
| ' (context) | [19,20) | 0 | O 0.999377; I-MISC 0.000250 | O 0.999394; I-MISC 0.000243 | O 0.999371; I-MISC 0.000250 |

<a id="case-42"></a>
### 42. wikiann/en/375 — (a)

Fernando de la Fuente de la Fuente

- **Gold:** NAME "Fernando de la Fuente de la Fuente" [0,34)
- **OpenVINO:** NAME "Fernando de la" [0,14)
- **ggml:** NAME "Fernando de la Fuente de la Fuente" [0,34)
- **fp32 public:** NAME "Fernando de la Fuente de la Fuente" [0,34)
- **Python q8_0/q6_K public:** NAME "Fernando de la Fuente de la Fuente" [0,34)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Fernando | [0,8) | 0 | B-PER 0.988780; B-ORG 0.007952 | B-PER 0.989625; B-ORG 0.007299 | B-PER 0.989971; B-ORG 0.007014 |
| de | [9,11) | 0 | I-PER 0.980000; I-ORG 0.010646 | I-PER 0.980176; I-ORG 0.010582 | I-PER 0.979832; I-ORG 0.010778 |
| la | [12,14) | 0 | I-PER 0.926419; I-ORG 0.060529 | I-PER 0.929699; I-ORG 0.057775 | I-PER 0.932821; I-ORG 0.055032 |
| Fu | [15,17) | 0 | I-PER 0.767396; I-ORG 0.209397 | I-PER 0.768311; I-ORG 0.209231 | I-PER 0.758869; I-ORG 0.218252 |
| ##ente | [17,21) | 0 | I-PER 0.809217; I-ORG 0.171131 | I-PER 0.814789; I-ORG 0.166381 | I-PER 0.812020; I-ORG 0.168843 |
| de | [22,24) | 0 | I-PER 0.863747; I-ORG 0.078056 | I-PER 0.867333; I-ORG 0.075497 | I-PER 0.858487; I-ORG 0.079051 |
| la | [25,27) | 0 | I-PER 0.849941; I-ORG 0.103205 | I-PER 0.857328; I-ORG 0.097824 | I-PER 0.857927; I-ORG 0.096359 |
| Fu | [28,30) | 0 | I-PER 0.694967; I-ORG 0.248505 | I-PER 0.700617; I-ORG 0.245405 | I-PER 0.696254; I-ORG 0.249984 |
| ##ente | [30,34) | 0 | I-PER 0.709854; I-ORG 0.204908 | I-PER 0.724298; I-ORG 0.195757 | I-PER 0.729402; I-ORG 0.190581 |

<a id="case-43"></a>
### 43. wikiann/en/377 — (a)

As of 2013 he served as Deputy of the LXII Legislature of the Mexican Congress representing the State of Mexico .

- **Gold:** NAME "LXII Legislature of the Mexican Congress" [38,78); LOCATION "State of Mexico" [96,111)
- **OpenVINO:** ORGANIZATION "LXII Legislature" [38,54); LOCATION "State" [96,101)
- **ggml:** ORGANIZATION "LXII Legislature" [38,54); ORGANIZATION "Mexican Congress" [62,78); LOCATION "State of Mexico" [96,111)
- **fp32 public:** ORGANIZATION "LXII Legislature" [38,54); ORGANIZATION "Mexican Congress" [62,78); LOCATION "State of Mexico" [96,111)
- **Python q8_0/q6_K public:** ORGANIZATION "LXII Legislature" [38,54); ORGANIZATION "Mexican Congress" [62,78); LOCATION "State of Mexico" [96,111)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 2); ggml TP/FP/FN=(1, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [58,61) | 0 | O 0.999442; I-ORG 0.000305 | O 0.999408; I-ORG 0.000330 | O 0.999460; I-ORG 0.000297 |
| Mexican | [62,69) | 0 | B-ORG 0.518037; B-MISC 0.327920 | B-ORG 0.521350; B-MISC 0.323102 | B-ORG 0.503502; B-MISC 0.337186 |
| Congress | [70,78) | 0 | I-ORG 0.960111; I-LOC 0.026342 | I-ORG 0.961164; I-LOC 0.025873 | I-ORG 0.962835; I-LOC 0.023698 |
| representing (context) | [79,91) | 0 | O 0.998984; I-ORG 0.000694 | O 0.998999; I-ORG 0.000683 | O 0.999027; I-ORG 0.000666 |
| the (context) | [92,95) | 0 | O 0.999411; I-ORG 0.000324 | O 0.999416; I-ORG 0.000322 | O 0.999436; I-ORG 0.000308 |
| State | [96,101) | 0 | B-LOC 0.934259; B-ORG 0.052293 | B-LOC 0.934700; B-ORG 0.052274 | B-LOC 0.932722; B-ORG 0.053976 |
| of | [102,104) | 0 | I-LOC 0.528732; I-ORG 0.461355 | I-LOC 0.532507; I-ORG 0.457967 | I-LOC 0.535714; I-ORG 0.454547 |
| Mexico | [105,111) | 0 | I-LOC 0.885339; I-ORG 0.086710 | I-LOC 0.886705; I-ORG 0.086756 | I-LOC 0.886125; I-ORG 0.086150 |
| . (context) | [112,113) | 0 | O 0.999593; I-ORG 0.000170 | O 0.999592; I-ORG 0.000172 | O 0.999585; I-ORG 0.000176 |

<a id="case-44"></a>
### 44. wikiann/en/386 — (a)

However , since then he has been knocked out in the second round every year to Co Stompé , Andy Smith and Michael van Gerwen in 2010 , 2011 and 2012 respectively .

- **Gold:** NAME "Co Stompé" [79,88); NAME "Andy Smith" [91,101); NAME "Michael van Gerwen" [106,124); ORGANIZATION "2010" [128,132); ORGANIZATION "2011" [135,139); ORGANIZATION "2012" [144,148)
- **OpenVINO:** NAME "Co" [79,81); NAME "Andy Smith" [91,101); NAME "Michael van Gerwen" [106,124)
- **ggml:** NAME "Co Stompé" [79,88); NAME "Andy Smith" [91,101); NAME "Michael van Gerwen" [106,124)
- **fp32 public:** NAME "Co Stompé" [79,88); NAME "Andy Smith" [91,101); NAME "Michael van Gerwen" [106,124)
- **Python q8_0/q6_K public:** NAME "Co Stompé" [79,88); NAME "Andy Smith" [91,101); NAME "Michael van Gerwen" [106,124)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 1, 4); ggml TP/FP/FN=(3, 0, 3).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| to (context) | [76,78) | 0 | O 0.999959; B-PER 0.000013 | O 0.999959; B-PER 0.000012 | O 0.999960; B-PER 0.000012 |
| Co | [79,81) | 0 | B-PER 0.998273; B-ORG 0.001263 | B-PER 0.998333; B-ORG 0.001211 | B-PER 0.998551; B-ORG 0.001012 |
| St | [82,84) | 0 | I-PER 0.609764; I-ORG 0.379652 | I-PER 0.631894; I-ORG 0.357775 | I-PER 0.723176; I-ORG 0.266370 |
| ##om | [84,86) | 0 | I-PER 0.769506; I-ORG 0.221087 | I-PER 0.784028; I-ORG 0.206842 | I-PER 0.843030; I-ORG 0.148211 |
| ##p | [86,87) | 0 | I-PER 0.761348; I-ORG 0.228420 | I-PER 0.775523; I-ORG 0.214536 | I-PER 0.842136; I-ORG 0.148321 |
| ##é | [87,88) | 0 | I-PER 0.756519; I-ORG 0.226570 | I-PER 0.764453; I-ORG 0.219046 | I-PER 0.819174; I-ORG 0.164836 |
| , (context) | [89,90) | 0 | O 0.999944; B-PER 0.000015 | O 0.999944; B-PER 0.000015 | O 0.999944; B-PER 0.000015 |

<a id="case-45"></a>
### 45. wikiann/en/392 — (a)

Manzano , Friuli

- **Gold:** LOCATION "Manzano , Friuli" [0,16)
- **OpenVINO:** LOCATION "Manzano" [0,7); LOCATION "Friuli" [10,16)
- **ggml:** LOCATION "Manzano" [0,7)
- **fp32 public:** LOCATION "Manzano" [0,7)
- **Python q8_0/q6_K public:** LOCATION "Manzano" [0,7)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [8,9) | 0 | O 0.999735; I-LOC 0.000074 | O 0.999722; I-LOC 0.000079 | O 0.999719; I-LOC 0.000079 |
| Fr | [10,12) | 0 | B-LOC 0.526729; B-PER 0.464442 | B-LOC 0.623821; B-PER 0.367359 | B-LOC 0.608894; B-PER 0.381997 |
| ##iu | [12,14) | 0 | B-PER 0.577320; B-LOC 0.410389 | B-LOC 0.521098; B-PER 0.465889 | B-LOC 0.495700; B-PER 0.491034 |
| ##li | [14,16) | 0 | B-LOC 0.566600; B-PER 0.420569 | B-LOC 0.678081; B-PER 0.308985 | B-LOC 0.661675; B-PER 0.325099 |

<a id="case-46"></a>
### 46. wikiann/en/433 — (a)

María del Carmen Herrera Gómez

- **Gold:** NAME "María del Carmen Herrera Gómez" [0,30)
- **OpenVINO:** NAME "María" [0,5)
- **ggml:** NAME "María del Carmen Herrera Gómez" [0,30)
- **fp32 public:** NAME "María del Carmen Herrera Gómez" [0,30)
- **Python q8_0/q6_K public:** NAME "María del Carmen Herrera Gómez" [0,30)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| María | [0,5) | 0 | B-PER 0.723683; B-ORG 0.176651 | B-PER 0.707051; B-ORG 0.185193 | B-PER 0.719373; B-ORG 0.181497 |
| del | [6,9) | 0 | I-PER 0.497347; I-ORG 0.405485 | I-PER 0.467657; I-ORG 0.431899 | I-PER 0.495939; I-ORG 0.407085 |
| Carmen | [10,16) | 0 | I-PER 0.736532; I-ORG 0.167256 | I-PER 0.718357; I-ORG 0.180100 | I-PER 0.735530; I-ORG 0.167441 |
| Herrera | [17,24) | 0 | I-PER 0.943709; I-ORG 0.030681 | I-PER 0.943814; I-ORG 0.030810 | I-PER 0.946028; I-ORG 0.029194 |
| Gómez | [25,30) | 0 | I-PER 0.913833; I-ORG 0.031508 | I-PER 0.915882; I-ORG 0.030604 | I-PER 0.918274; I-ORG 0.028730 |

<a id="case-47"></a>
### 47. wikiann/en/434 — (a)

*Crespel in Les contes d'Hoffmann '' ( 1881 )

- **Gold:** ORGANIZATION "Les contes d'Hoffmann" [12,33)
- **OpenVINO:** MISC "Les contes d'Hoffmann " [12,34)
- **ggml:** NAME "Crespel" [1,8); MISC "Les contes d'Hoffmann " [12,34)
- **fp32 public:** NAME "Crespel" [1,8); MISC "Les contes d'Hoffmann " [12,34)
- **Python q8_0/q6_K public:** NAME "Crespel" [1,8); MISC "Les contes d'Hoffmann " [12,34)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| * (context) | [0,1) | 0 | O 0.863721; B-MISC 0.066089 | O 0.869642; B-MISC 0.062277 | O 0.865885; B-MISC 0.064598 |
| C | [1,2) | 0 | B-PER 0.787666; B-LOC 0.119322 | B-PER 0.802657; B-LOC 0.107665 | B-PER 0.791461; B-LOC 0.111561 |
| ##res | [2,5) | 0 | B-PER 0.810178; B-LOC 0.121999 | B-PER 0.824943; B-LOC 0.110178 | B-PER 0.820429; B-LOC 0.110592 |
| ##pel | [5,8) | 0 | B-PER 0.675808; B-LOC 0.186020 | B-PER 0.690659; B-LOC 0.174040 | B-PER 0.669984; B-LOC 0.181377 |
| in (context) | [9,11) | 0 | O 0.995939; I-MISC 0.001510 | O 0.995918; I-MISC 0.001512 | O 0.995677; I-MISC 0.001607 |

<a id="case-48"></a>
### 48. wikiann/en/438 — (a)

Never Let You Go ( New Kids on the Block song )

- **Gold:** ORGANIZATION "Never Let You Go ( New Kids on the Block song )" [0,47)
- **OpenVINO:** MISC "Never Let You Go" [0,16)
- **ggml:** ORGANIZATION "New Kids on the Block" [19,40)
- **fp32 public:** ORGANIZATION "New Kids on the Block" [19,40)
- **Python q8_0/q6_K public:** ORGANIZATION "New Kids on the Block" [19,40)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Never | [0,5) | 0 | O 0.587733; B-MISC 0.292055 | O 0.597100; B-MISC 0.282861 | O 0.594496; B-MISC 0.287709 |
| Let | [6,9) | 0 | I-MISC 0.629941; O 0.333023 | I-MISC 0.632578; O 0.330545 | I-MISC 0.615900; O 0.347694 |
| You | [10,13) | 0 | I-MISC 0.934036; O 0.042901 | I-MISC 0.935022; O 0.042157 | I-MISC 0.933944; O 0.043452 |
| Go | [14,16) | 0 | I-MISC 0.609897; O 0.346460 | I-MISC 0.613471; O 0.341893 | I-MISC 0.614931; O 0.342918 |
| ( (context) | [17,18) | 0 | O 0.999281; I-MISC 0.000180 | O 0.999269; I-MISC 0.000183 | O 0.999284; I-MISC 0.000177 |
| New | [19,22) | 0 | B-ORG 0.538849; B-MISC 0.394662 | B-ORG 0.539576; B-MISC 0.394779 | B-ORG 0.557472; B-MISC 0.380499 |
| Kids | [23,27) | 0 | I-ORG 0.638623; I-MISC 0.337581 | I-ORG 0.643273; I-MISC 0.333581 | I-ORG 0.661815; I-MISC 0.316383 |
| on | [28,30) | 0 | I-ORG 0.856456; I-MISC 0.110088 | I-ORG 0.856910; I-MISC 0.109636 | I-ORG 0.868381; I-MISC 0.102996 |
| the | [31,34) | 0 | I-ORG 0.654005; I-MISC 0.199596 | I-ORG 0.641260; I-MISC 0.203483 | I-ORG 0.671586; I-MISC 0.196378 |
| Block | [35,40) | 0 | I-ORG 0.857111; I-MISC 0.108579 | I-ORG 0.856685; I-MISC 0.109066 | I-ORG 0.871761; I-MISC 0.098231 |
| song (context) | [41,45) | 0 | O 0.996576; I-MISC 0.001458 | O 0.996610; I-MISC 0.001443 | O 0.996537; I-MISC 0.001464 |

<a id="case-49"></a>
### 49. wikiann/en/439 — (a)

Azadabad-e Pir Dusti

- **Gold:** LOCATION "Azadabad-e Pir Dusti" [0,20)
- **OpenVINO:** LOCATION "Azadabad-e" [0,10)
- **ggml:** LOCATION "Azadabad-e" [0,10); NAME "Pir Dusti" [11,20)
- **fp32 public:** LOCATION "Azadabad-e" [0,10); NAME "Pir Dusti" [11,20)
- **Python q8_0/q6_K public:** LOCATION "Azadabad-e" [0,10); NAME "Pir Dusti" [11,20)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| e (context) | [9,10) | 0 | B-LOC 0.851676; B-PER 0.083988 | B-LOC 0.852027; B-PER 0.083747 | B-LOC 0.845204; B-PER 0.089232 |
| Pi | [11,13) | 0 | B-PER 0.604201; B-LOC 0.160543 | B-PER 0.607189; B-LOC 0.159760 | B-PER 0.598884; B-LOC 0.165813 |
| ##r | [13,14) | 0 | I-PER 0.714562; B-PER 0.138525 | I-PER 0.714352; B-PER 0.138162 | I-PER 0.706305; B-PER 0.140646 |
| Dust | [15,19) | 0 | I-PER 0.863447; I-LOC 0.048272 | I-PER 0.866700; I-LOC 0.047174 | I-PER 0.863688; I-LOC 0.049075 |
| ##i | [19,20) | 0 | I-PER 0.805418; I-MISC 0.071978 | I-PER 0.806638; I-MISC 0.071405 | I-PER 0.798277; I-MISC 0.073721 |

<a id="case-50"></a>
### 50. wikiann/en/442 — (a)

Hands Millpond in Cape May County , New Jersey

- **Gold:** LOCATION "Hands Millpond" [0,14); LOCATION "Cape May County , New Jersey" [18,46)
- **OpenVINO:** LOCATION "Cape May County" [18,33); LOCATION "New Jersey" [36,46)
- **ggml:** LOCATION "Hands Millpond" [0,14); LOCATION "Cape May County" [18,33); LOCATION "New Jersey" [36,46)
- **fp32 public:** LOCATION "Hands Millpond" [0,14); LOCATION "Cape May County" [18,33); LOCATION "New Jersey" [36,46)
- **Python q8_0/q6_K public:** LOCATION "Hands Millpond" [0,14); LOCATION "Cape May County" [18,33); LOCATION "New Jersey" [36,46)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 2); ggml TP/FP/FN=(1, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Hands | [0,5) | 0 | B-LOC 0.885844; B-ORG 0.076973 | B-LOC 0.900771; B-ORG 0.065088 | B-LOC 0.901767; B-ORG 0.064284 |
| Mill | [6,10) | 0 | I-LOC 0.817272; I-ORG 0.075537 | I-LOC 0.831884; I-ORG 0.066124 | I-LOC 0.827174; I-ORG 0.067435 |
| ##po | [10,12) | 0 | I-LOC 0.560423; I-ORG 0.198890 | I-LOC 0.579414; I-ORG 0.183184 | I-LOC 0.568590; I-ORG 0.186016 |
| ##nd | [12,14) | 0 | I-LOC 0.608205; I-ORG 0.158987 | I-LOC 0.622277; I-ORG 0.146426 | I-LOC 0.617822; I-ORG 0.145146 |
| in (context) | [15,17) | 0 | O 0.999493; I-ORG 0.000139 | O 0.999497; I-ORG 0.000137 | O 0.999487; I-ORG 0.000141 |

<a id="case-51"></a>
### 51. wikiann/en/453 — (a)

Hautes-Pyrénées ( 65 ) ====

- **Gold:** LOCATION "Hautes-Pyrénées" [0,15)
- **OpenVINO:** ∅
- **ggml:** LOCATION "Hautes-Pyrénées" [0,15)
- **fp32 public:** LOCATION "Hautes-Pyrénées" [0,15)
- **Python q8_0/q6_K public:** LOCATION "Hautes-Pyrénées" [0,15)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Haute | [0,5) | 0 | B-LOC 0.884072; B-MISC 0.077574 | B-LOC 0.882679; B-MISC 0.080125 | B-LOC 0.881649; B-MISC 0.080405 |
| ##s | [5,6) | 0 | B-LOC 0.884263; B-MISC 0.057803 | B-LOC 0.882844; B-MISC 0.060477 | B-LOC 0.874670; B-MISC 0.064860 |
| - | [6,7) | 0 | B-LOC 0.929443; B-MISC 0.040917 | B-LOC 0.927617; B-MISC 0.043336 | B-LOC 0.923120; B-MISC 0.046091 |
| P | [7,8) | 0 | B-LOC 0.728483; B-MISC 0.224206 | B-LOC 0.718979; B-MISC 0.235495 | B-LOC 0.711621; B-MISC 0.241968 |
| ##yr | [8,10) | 0 | B-LOC 0.658799; B-MISC 0.295979 | B-LOC 0.657760; B-MISC 0.298111 | B-LOC 0.651869; B-MISC 0.303362 |
| ##én | [10,12) | 0 | B-LOC 0.487193; B-MISC 0.419227 | B-LOC 0.471094; B-MISC 0.436890 | B-LOC 0.459922; B-MISC 0.450793 |
| ##ées | [12,15) | 0 | B-LOC 0.607811; B-MISC 0.212434 | B-LOC 0.590343; B-MISC 0.219031 | B-LOC 0.574448; B-MISC 0.230708 |
| ( (context) | [16,17) | 0 | O 0.999722; I-MISC 0.000147 | O 0.999715; I-MISC 0.000151 | O 0.999715; I-MISC 0.000151 |

<a id="case-52"></a>
### 52. wikiann/en/455 — (a)

Dangarembga , Tsitsi : ''Nervous Conditions '' ( Ayebia , 2004 ) .

- **Gold:** NAME "Dangarembga , Tsitsi" [0,20)
- **OpenVINO:** LOCATION "Ayebia" [49,55)
- **ggml:** NAME "Tsitsi" [14,20); LOCATION "Ayebia" [49,55)
- **fp32 public:** NAME "Tsitsi" [14,20); LOCATION "Ayebia" [49,55)
- **Python q8_0/q6_K public:** NAME "Tsitsi" [14,20); LOCATION "Ayebia" [49,55)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [12,13) | 0 | O 0.999859; I-MISC 0.000032 | O 0.999860; I-MISC 0.000032 | O 0.999856; I-MISC 0.000033 |
| T | [14,15) | 0 | B-PER 0.965780; B-MISC 0.017683 | B-PER 0.955943; B-MISC 0.023140 | B-PER 0.962474; B-MISC 0.019853 |
| ##si | [15,17) | 0 | B-PER 0.895788; B-MISC 0.061943 | B-PER 0.864621; B-MISC 0.082522 | B-PER 0.887150; B-MISC 0.067756 |
| ##ts | [17,19) | 0 | B-PER 0.807743; B-MISC 0.104487 | B-PER 0.770757; B-MISC 0.126458 | B-PER 0.801404; B-MISC 0.108272 |
| ##i | [19,20) | 0 | B-PER 0.748449; B-MISC 0.135943 | B-PER 0.698670; B-MISC 0.165028 | B-PER 0.738580; B-MISC 0.139790 |
| : (context) | [21,22) | 0 | O 0.999865; I-MISC 0.000034 | O 0.999868; I-MISC 0.000033 | O 0.999864; I-MISC 0.000033 |

<a id="case-53"></a>
### 53. wikiann/en/460 — (a)

'' Static Shock ''

- **Gold:** NAME "Static Shock" [3,15)
- **OpenVINO:** ∅
- **ggml:** MISC "Static Shock" [3,15)
- **fp32 public:** MISC "Static Shock" [3,15)
- **Python q8_0/q6_K public:** MISC "Static Shock" [3,15)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [1,2) | 0 | O 0.999684; I-MISC 0.000083 | O 0.999694; I-MISC 0.000082 | O 0.999684; I-MISC 0.000083 |
| St | [3,5) | 0 | O 0.534329; B-MISC 0.223388 | O 0.549203; B-MISC 0.234947 | O 0.519085; B-MISC 0.236793 |
| ##atic | [5,9) | 0 | B-MISC 0.817726; O 0.083935 | B-MISC 0.833662; O 0.080241 | B-MISC 0.826619; O 0.076935 |
| Shock | [10,15) | 0 | I-MISC 0.872915; O 0.057891 | I-MISC 0.881622; O 0.057910 | I-MISC 0.875725; O 0.056820 |
| ' (context) | [16,17) | 0 | O 0.998696; I-MISC 0.000605 | O 0.998738; I-MISC 0.000586 | O 0.998730; I-MISC 0.000579 |

<a id="case-54"></a>
### 54. wikiann/en/463 — (a)

*DELS – `` Petals Have Fallen '' ( 3 November 2014 )

- **Gold:** ORGANIZATION "Petals Have Fallen" [11,29)
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "DELS" [1,5)
- **fp32 public:** ORGANIZATION "DELS" [1,5)
- **Python q8_0/q6_K public:** ORGANIZATION "DELS" [1,5)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| * (context) | [0,1) | 0 | O 0.962155; B-ORG 0.014334 | O 0.962161; B-ORG 0.014271 | O 0.961120; B-ORG 0.014872 |
| DE | [1,3) | 0 | B-ORG 0.769859; O 0.172008 | B-ORG 0.822639; O 0.125224 | B-ORG 0.847583; O 0.106307 |
| ##LS | [3,5) | 0 | B-ORG 0.824246; O 0.125284 | B-ORG 0.863617; O 0.092006 | B-ORG 0.881960; O 0.077448 |
| – (context) | [6,7) | 0 | O 0.892634; B-ORG 0.033646 | O 0.889601; B-ORG 0.034431 | O 0.883244; B-ORG 0.037254 |

<a id="case-55"></a>
### 55. wikiann/en/482 — (b)

Jackie Chan 's First Strike

- **Gold:** ORGANIZATION "Jackie Chan 's First Strike" [0,27)
- **OpenVINO:** NAME "Jackie Chan" [0,11); MISC "First Strike" [15,27)
- **ggml:** NAME "Jackie Chan" [0,11)
- **fp32 public:** NAME "Jackie Chan" [0,11); MISC "First Strike" [15,27)
- **Python q8_0/q6_K public:** NAME "Jackie Chan" [0,11)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| s (context) | [13,14) | 0 | O 0.998772; I-ORG 0.000722 | O 0.998696; I-ORG 0.000784 | O 0.998621; I-ORG 0.000843 |
| First | [15,20) | 0 | B-MISC 0.690105; B-ORG 0.247580 | B-MISC 0.672067; B-ORG 0.261185 | B-MISC 0.665683; B-ORG 0.268417 |
| Strike | [21,27) | 0 | I-MISC 0.729970; I-ORG 0.229628 | I-MISC 0.711068; I-ORG 0.246922 | I-MISC 0.698080; I-ORG 0.259957 |

<a id="case-56"></a>
### 56. wikiann/en/499 — (a)

Nehorići ( Pale )

- **Gold:** LOCATION "Nehorići ( Pale )" [0,17)
- **OpenVINO:** NAME "Nehorići" [0,8); LOCATION "Pale" [11,15)
- **ggml:** NAME "Nehorići" [0,8)
- **fp32 public:** NAME "Nehorići" [0,8)
- **Python q8_0/q6_K public:** NAME "Nehorići" [0,8)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ( (context) | [9,10) | 0 | O 0.999686; I-ORG 0.000125 | O 0.999689; I-ORG 0.000125 | O 0.999669; I-ORG 0.000137 |
| Pa | [11,13) | 0 | B-ORG 0.638809; B-LOC 0.276695 | B-ORG 0.639493; B-LOC 0.276587 | B-ORG 0.663112; B-LOC 0.258039 |
| ##le | [13,15) | 0 | B-ORG 0.491777; B-LOC 0.378821 | B-ORG 0.489908; B-LOC 0.381465 | B-ORG 0.520717; B-LOC 0.357028 |
| ) (context) | [16,17) | 0 | O 0.999526; I-ORG 0.000238 | O 0.999542; I-ORG 0.000231 | O 0.999484; I-ORG 0.000264 |

<a id="case-57"></a>
### 57. conll2003/en/0 — (a)

SOCCER - JAPAN GET LUCKY WIN , CHINA IN SURPRISE DEFEAT .

- **Gold:** LOCATION "JAPAN" [9,14); NAME "CHINA" [31,36)
- **OpenVINO:** NAME "JAPAN" [9,14)
- **ggml:** NAME "JAPAN" [9,14); LOCATION "SURPRISE" [40,48)
- **fp32 public:** NAME "JAPAN" [9,14); LOCATION "SURPRISE" [40,48)
- **Python q8_0/q6_K public:** NAME "JAPAN" [9,14); LOCATION "SURPRISE" [40,48)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 2); ggml TP/FP/FN=(0, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| IN (context) | [37,39) | 0 | O 0.997566; B-PER 0.000414 | O 0.997582; B-LOC 0.000411 | O 0.997434; B-LOC 0.000450 |
| S | [40,41) | 0 | B-LOC 0.868308; B-MISC 0.113748 | B-LOC 0.865313; B-MISC 0.117101 | B-LOC 0.876564; B-MISC 0.105837 |
| ##UR | [41,43) | 0 | B-LOC 0.659979; B-MISC 0.294757 | B-LOC 0.654463; B-MISC 0.302413 | B-LOC 0.663531; B-MISC 0.293226 |
| ##PR | [43,45) | 0 | B-LOC 0.685879; B-MISC 0.278441 | B-LOC 0.679910; B-MISC 0.285459 | B-LOC 0.688379; B-MISC 0.276221 |
| ##IS | [45,47) | 0 | B-LOC 0.653529; B-MISC 0.285622 | B-LOC 0.637345; B-MISC 0.301781 | B-LOC 0.650812; B-MISC 0.287416 |
| ##E | [47,48) | 0 | B-LOC 0.744129; B-MISC 0.191072 | B-LOC 0.744404; B-MISC 0.191238 | B-LOC 0.750539; B-MISC 0.183898 |
| DE (context) | [49,51) | 0 | O 0.919709; I-LOC 0.047726 | O 0.916988; I-LOC 0.049759 | O 0.918960; I-LOC 0.048372 |

<a id="case-58"></a>
### 58. conll2003/en/34 — (a)

SOCCER - LATE GOALS GIVE JAPAN WIN OVER SYRIA .

- **Gold:** LOCATION "JAPAN" [25,30); LOCATION "SYRIA" [40,45)
- **OpenVINO:** ∅
- **ggml:** NAME "LATE" [9,13)
- **fp32 public:** NAME "LATE" [9,13)
- **Python q8_0/q6_K public:** NAME "LATE" [9,13)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 2); ggml TP/FP/FN=(0, 1, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| - (context) | [7,8) | 0 | O 0.998382; B-MISC 0.000528 | O 0.998426; B-MISC 0.000508 | O 0.998438; B-MISC 0.000504 |
| LA | [9,11) | 0 | B-PER 0.827107; B-ORG 0.121424 | B-PER 0.822386; B-ORG 0.126353 | B-PER 0.826752; B-ORG 0.123854 |
| ##TE | [11,13) | 0 | B-PER 0.715704; B-ORG 0.218634 | B-PER 0.709548; B-ORG 0.225212 | B-PER 0.715549; B-ORG 0.219824 |
| GO (context) | [14,16) | 0 | O 0.984690; I-MISC 0.008220 | O 0.984531; I-MISC 0.008393 | O 0.984689; I-MISC 0.008244 |

<a id="case-59"></a>
### 59. conll2003/en/152 — (a)

Bowyer , 19 , who was caught in the act by security cameras , pleaded guilty to a charge of affray at a court in London .

- **Gold:** NAME "Bowyer" [0,6); LOCATION "London" [113,119)
- **OpenVINO:** NAME "Bowyer" [0,6); LOCATION "London" [113,119)
- **ggml:** LOCATION "London" [113,119)
- **fp32 public:** LOCATION "London" [113,119)
- **Python q8_0/q6_K public:** LOCATION "London" [113,119)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(2, 0, 0); ggml TP/FP/FN=(1, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Bow | [0,3) | 0 | O 0.884652; B-PER 0.108103 | O 0.886489; B-PER 0.106144 | O 0.855515; B-PER 0.136502 |
| ##yer | [3,6) | 0 | B-PER 0.539169; O 0.446900 | B-PER 0.548608; O 0.437058 | B-PER 0.620830; O 0.365272 |
| , (context) | [7,8) | 0 | O 0.999959; B-MISC 0.000008 | O 0.999959; B-MISC 0.000008 | O 0.999959; B-MISC 0.000008 |

<a id="case-60"></a>
### 60. conll2003/en/165 — (a)

Ulker Spor ( Turkey ) 9 4 5 13

- **Gold:** ORGANIZATION "Ulker Spor" [0,10); LOCATION "Turkey" [13,19)
- **OpenVINO:** ORGANIZATION "Ulker Spor" [0,10); LOCATION "Turkey" [13,19)
- **ggml:** NAME "Ulker Spor" [0,10); LOCATION "Turkey" [13,19)
- **fp32 public:** NAME "Ulker Spor" [0,10); LOCATION "Turkey" [13,19)
- **Python q8_0/q6_K public:** NAME "Ulker Spor" [0,10); LOCATION "Turkey" [13,19)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(2, 0, 0); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| U | [0,1) | 0 | B-PER 0.772388; B-ORG 0.225536 | B-PER 0.792095; B-ORG 0.205915 | B-PER 0.820097; B-ORG 0.177986 |
| ##lk | [1,3) | 0 | B-PER 0.809548; B-ORG 0.189141 | B-PER 0.827153; B-ORG 0.171576 | B-PER 0.852577; B-ORG 0.146214 |
| ##er | [3,5) | 0 | B-PER 0.689158; B-ORG 0.308359 | B-PER 0.723491; B-ORG 0.274098 | B-PER 0.763378; B-ORG 0.234297 |
| S | [6,7) | 0 | I-PER 0.931161; I-ORG 0.066572 | I-PER 0.940688; I-ORG 0.057160 | I-PER 0.950001; I-ORG 0.047965 |
| ##por | [7,10) | 0 | I-PER 0.934597; I-ORG 0.060363 | I-PER 0.943041; I-ORG 0.052281 | I-PER 0.954999; I-ORG 0.040749 |
| ( (context) | [11,12) | 0 | O 0.999936; I-ORG 0.000020 | O 0.999936; I-ORG 0.000020 | O 0.999937; I-ORG 0.000019 |

<a id="case-61"></a>
### 61. conll2003/en/184 — (a)

Pau-Orthez ( France ) 9 5 4 14

- **Gold:** ORGANIZATION "Pau-Orthez" [0,10); LOCATION "France" [13,19)
- **OpenVINO:** LOCATION "France" [13,19)
- **ggml:** NAME "Pau-Orthez" [0,10); LOCATION "France" [13,19)
- **fp32 public:** NAME "Pau-Orthez" [0,10); LOCATION "France" [13,19)
- **Python q8_0/q6_K public:** NAME "Pau-Orthez" [0,10); LOCATION "France" [13,19)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Pa | [0,2) | 0 | B-ORG 0.507364; B-PER 0.489917 | B-PER 0.529025; B-ORG 0.468242 | B-PER 0.580764; B-ORG 0.416454 |
| ##u | [2,3) | 0 | B-ORG 0.552384; B-PER 0.444869 | B-ORG 0.514218; B-PER 0.483020 | B-PER 0.528158; B-ORG 0.469039 |
| - | [3,4) | 0 | B-PER 0.865749; B-ORG 0.131916 | B-PER 0.882638; B-ORG 0.115107 | B-PER 0.897206; B-ORG 0.100603 |
| Or | [4,6) | 0 | B-PER 0.655406; B-ORG 0.340037 | B-PER 0.687979; B-ORG 0.307294 | B-PER 0.724779; B-ORG 0.270506 |
| ##the | [6,9) | 0 | B-PER 0.877062; B-ORG 0.114852 | B-PER 0.889965; B-ORG 0.101267 | B-PER 0.905935; B-ORG 0.084767 |
| ##z | [9,10) | 0 | B-PER 0.753412; B-ORG 0.239021 | B-PER 0.779832; B-ORG 0.211835 | B-PER 0.807789; B-ORG 0.184051 |
| ( (context) | [11,12) | 0 | O 0.999912; I-ORG 0.000035 | O 0.999912; I-ORG 0.000034 | O 0.999913; I-ORG 0.000034 |

<a id="case-62"></a>
### 62. conll2003/en/274 — (a)

R. Ponting lbw McLean 5

- **Gold:** NAME "R. Ponting" [0,10); NAME "McLean" [15,21)
- **OpenVINO:** NAME "R. Ponting" [0,10); NAME "McLean" [15,21)
- **ggml:** NAME "R. Ponting" [0,10)
- **fp32 public:** NAME "R. Ponting" [0,10)
- **Python q8_0/q6_K public:** NAME "R. Ponting" [0,10)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(2, 0, 0); ggml TP/FP/FN=(1, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ##w (context) | [13,14) | 0 | O 0.999945; B-PER 0.000016 | O 0.999945; B-PER 0.000015 | O 0.999944; B-PER 0.000016 |
| McLean | [15,21) | 0 | B-PER 0.644371; B-ORG 0.351676 | B-PER 0.656503; B-ORG 0.339466 | B-PER 0.676889; B-ORG 0.319097 |
| 5 (context) | [22,23) | 0 | O 0.999953; I-ORG 0.000011 | O 0.999953; I-ORG 0.000011 | O 0.999953; I-ORG 0.000011 |

<a id="case-63"></a>
### 63. conll2003/en/297 — (a)

Tasmania 352 for three ( David Boon 106 not out , Shaun Young 86 not out , Michael DiVenuto 119 ) v Victoria .

- **Gold:** LOCATION "Tasmania" [0,8); NAME "David Boon" [25,35); NAME "Shaun Young" [50,61); NAME "Michael DiVenuto" [75,91); ORGANIZATION "Victoria" [100,108)
- **OpenVINO:** LOCATION "Tasmania" [0,8); NAME "David Boon" [25,35); NAME "Shaun Young" [50,61); NAME "Michael DiVenuto" [75,91); ORGANIZATION "Victoria" [100,108)
- **ggml:** NAME "David Boon" [25,35); NAME "Shaun Young" [50,61); NAME "Michael DiVenuto" [75,91); ORGANIZATION "Victoria" [100,108)
- **fp32 public:** NAME "David Boon" [25,35); NAME "Shaun Young" [50,61); NAME "Michael DiVenuto" [75,91); ORGANIZATION "Victoria" [100,108)
- **Python q8_0/q6_K public:** NAME "David Boon" [25,35); NAME "Shaun Young" [50,61); NAME "Michael DiVenuto" [75,91); ORGANIZATION "Victoria" [100,108)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(5, 0, 0); ggml TP/FP/FN=(4, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Tasmania | [0,8) | 0 | B-LOC 0.547329; B-ORG 0.447619 | B-LOC 0.539671; B-ORG 0.455229 | B-LOC 0.580376; B-ORG 0.414571 |
| 35 (context) | [9,11) | 0 | O 0.999964; I-MISC 0.000007 | O 0.999964; I-MISC 0.000007 | O 0.999964; I-MISC 0.000007 |

<a id="case-64"></a>
### 64. conll2003/en/335 — (a)

Wijaya ( Indonesia ) ; Sun Jun ( China ) v Allan Budi Kusuma

- **Gold:** NAME "Wijaya" [0,6); LOCATION "Indonesia" [9,18); NAME "Sun Jun" [23,30); LOCATION "China" [33,38); NAME "Allan Budi Kusuma" [43,60)
- **OpenVINO:** ORGANIZATION "Wijaya" [0,6); LOCATION "Indonesia" [9,18); ORGANIZATION "Sun Jun" [23,30); LOCATION "China" [33,38); NAME "Allan Budi Kusuma" [43,60)
- **ggml:** ORGANIZATION "Wijaya" [0,6); LOCATION "Indonesia" [9,18); ORGANIZATION "Sun Jun" [23,30); LOCATION "China" [33,38); ORGANIZATION "Allan" [43,48)
- **fp32 public:** ORGANIZATION "Wijaya" [0,6); LOCATION "Indonesia" [9,18); ORGANIZATION "Sun Jun" [23,30); LOCATION "China" [33,38); ORGANIZATION "Allan" [43,48)
- **Python q8_0/q6_K public:** ORGANIZATION "Wijaya" [0,6); LOCATION "Indonesia" [9,18); ORGANIZATION "Sun Jun" [23,30); LOCATION "China" [33,38); ORGANIZATION "Allan" [43,48)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(3, 2, 2); ggml TP/FP/FN=(2, 3, 3).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| v (context) | [41,42) | 0 | O 0.999915; B-PER 0.000024 | O 0.999915; B-PER 0.000024 | O 0.999916; B-PER 0.000023 |
| Allan | [43,48) | 0 | B-ORG 0.888456; B-PER 0.108518 | B-ORG 0.892935; B-PER 0.104029 | B-ORG 0.932959; B-PER 0.064588 |
| Bud | [49,52) | 0 | I-PER 0.992434; I-ORG 0.002305 | I-PER 0.992360; I-ORG 0.002454 | I-PER 0.992035; I-ORG 0.002517 |
| ##i | [52,53) | 0 | I-PER 0.995116; I-ORG 0.001446 | I-PER 0.995081; I-ORG 0.001504 | I-PER 0.995009; I-ORG 0.001463 |
| Ku | [54,56) | 0 | I-PER 0.995084; O 0.001185 | I-PER 0.995243; O 0.001129 | I-PER 0.995122; O 0.001155 |
| ##su | [56,58) | 0 | I-PER 0.996812; O 0.000715 | I-PER 0.996910; O 0.000678 | I-PER 0.996818; O 0.000706 |
| ##ma | [58,60) | 0 | I-PER 0.996566; O 0.000981 | I-PER 0.996689; O 0.000928 | I-PER 0.996629; O 0.000942 |

<a id="case-65"></a>
### 65. conll2003/en/347 — (a)

SOCCER - ARAB CONTRACTORS WIN AFRICAN CUP WINNERS ' CUP .

- **Gold:** MISC "ARAB" [9,13); MISC "AFRICAN CUP WINNERS ' CUP" [30,55)
- **OpenVINO:** MISC "AFRICAN CUP" [30,41); MISC "WINNERS ' CUP" [42,55)
- **ggml:** ORGANIZATION "ARAB" [9,13); MISC "AFRICAN CUP" [30,41); MISC "WINNERS ' CUP" [42,55)
- **fp32 public:** ORGANIZATION "ARAB" [9,13); MISC "AFRICAN CUP" [30,41); MISC "WINNERS ' CUP" [42,55)
- **Python q8_0/q6_K public:** ORGANIZATION "ARAB" [9,13); MISC "AFRICAN CUP" [30,41); MISC "WINNERS ' CUP" [42,55)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 2); ggml TP/FP/FN=(0, 3, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| - (context) | [7,8) | 0 | O 0.999126; B-MISC 0.000301 | O 0.999150; B-MISC 0.000289 | O 0.999154; B-MISC 0.000291 |
| AR | [9,11) | 0 | B-ORG 0.878382; B-PER 0.076511 | B-ORG 0.883302; B-PER 0.073955 | B-ORG 0.888508; B-PER 0.071198 |
| ##AB | [11,13) | 0 | B-ORG 0.863272; B-PER 0.105286 | B-ORG 0.867446; B-PER 0.102725 | B-ORG 0.873096; B-PER 0.097970 |
| CO (context) | [14,16) | 0 | O 0.901343; I-ORG 0.078154 | O 0.890414; I-ORG 0.088556 | O 0.875339; I-ORG 0.101830 |

<a id="case-66"></a>
### 66. conll2003/en/421 — (a)

Philadelphia , which fell from an NFC East tie with the Dallas Cowboys and Washington Redskins , go on the road against the New York Jets and then entertain Arizona .

- **Gold:** LOCATION "Philadelphia" [0,12); ORGANIZATION "Dallas Cowboys" [56,70); ORGANIZATION "Washington Redskins" [75,94); ORGANIZATION "New York Jets" [124,137); ORGANIZATION "Arizona" [157,164)
- **OpenVINO:** LOCATION "Philadelphia" [0,12); MISC "NFC East" [34,42); ORGANIZATION "Dallas Cowboys" [56,70); ORGANIZATION "Washington Redskins" [75,94); ORGANIZATION "New York Jets" [124,137); LOCATION "Arizona" [157,164)
- **ggml:** MISC "NFC East" [34,42); ORGANIZATION "Dallas Cowboys" [56,70); ORGANIZATION "Washington Redskins" [75,94); ORGANIZATION "New York Jets" [124,137); LOCATION "Arizona" [157,164)
- **fp32 public:** MISC "NFC East" [34,42); ORGANIZATION "Dallas Cowboys" [56,70); ORGANIZATION "Washington Redskins" [75,94); ORGANIZATION "New York Jets" [124,137); LOCATION "Arizona" [157,164)
- **Python q8_0/q6_K public:** MISC "NFC East" [34,42); ORGANIZATION "Dallas Cowboys" [56,70); ORGANIZATION "Washington Redskins" [75,94); ORGANIZATION "New York Jets" [124,137); LOCATION "Arizona" [157,164)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(4, 2, 1); ggml TP/FP/FN=(3, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Philadelphia | [0,12) | 0 | B-LOC 0.535733; B-ORG 0.459002 | B-LOC 0.515130; B-ORG 0.479576 | B-LOC 0.514900; B-ORG 0.479734 |
| , (context) | [13,14) | 0 | O 0.999951; I-MISC 0.000010 | O 0.999950; I-MISC 0.000010 | O 0.999951; I-MISC 0.000010 |

<a id="case-67"></a>
### 67. conll2003/en/422 — (a)

The loss by Philadelphia allowed the idle Green Bay Packers ( 10-3 ) to clinch the first NFC playoff berth .

- **Gold:** ORGANIZATION "Philadelphia" [12,24); ORGANIZATION "Green Bay Packers" [42,59)
- **OpenVINO:** ORGANIZATION "Philadelphia" [12,24); ORGANIZATION "Green Bay Packers" [42,59); MISC "NFC" [89,92)
- **ggml:** ORGANIZATION "Philadelphia" [12,24); ORGANIZATION "Green Bay Packers" [42,59)
- **fp32 public:** ORGANIZATION "Philadelphia" [12,24); ORGANIZATION "Green Bay Packers" [42,59)
- **Python q8_0/q6_K public:** ORGANIZATION "Philadelphia" [12,24); ORGANIZATION "Green Bay Packers" [42,59)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(2, 1, 0); ggml TP/FP/FN=(2, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| first (context) | [83,88) | 0 | O 0.999959; B-MISC 0.000008 | O 0.999960; B-MISC 0.000008 | O 0.999960; B-MISC 0.000008 |
| NFC | [89,92) | 0 | B-MISC 0.681123; B-ORG 0.313943 | B-MISC 0.691219; B-ORG 0.303795 | B-MISC 0.679374; B-ORG 0.315654 |
| playoff (context) | [93,100) | 0 | O 0.998547; I-MISC 0.000891 | O 0.998628; I-MISC 0.000838 | O 0.998578; I-MISC 0.000865 |

<a id="case-68"></a>
### 68. conll2003/en/485 — (a)

NFL AMERICAN FOOTBALL-STANDINGS AFTER THURSDAY 'S GAME .

- **Gold:** ORGANIZATION "NFL" [0,3)
- **OpenVINO:** ∅
- **ggml:** MISC "NFL AMERICAN" [0,12)
- **fp32 public:** MISC "NFL AMERICAN" [0,12)
- **Python q8_0/q6_K public:** MISC "NFL AMERICAN" [0,12)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| NFL | [0,3) | 0 | B-MISC 0.995465; B-ORG 0.002674 | B-MISC 0.995686; B-ORG 0.002536 | B-MISC 0.995749; B-ORG 0.002469 |
| AM | [4,6) | 0 | I-MISC 0.584392; B-MISC 0.387669 | I-MISC 0.582066; B-MISC 0.390345 | I-MISC 0.594468; B-MISC 0.377092 |
| ##ER | [6,8) | 0 | B-MISC 0.565412; I-MISC 0.413948 | B-MISC 0.569410; I-MISC 0.409966 | B-MISC 0.548514; I-MISC 0.430611 |
| ##IC | [8,10) | 0 | I-MISC 0.622641; B-MISC 0.354704 | I-MISC 0.620395; B-MISC 0.357600 | I-MISC 0.618819; B-MISC 0.358617 |
| ##AN | [10,12) | 0 | I-MISC 0.712013; B-MISC 0.238562 | I-MISC 0.714197; B-MISC 0.236044 | I-MISC 0.707874; B-MISC 0.244697 |
| F (context) | [13,14) | 0 | O 0.994735; I-MISC 0.004697 | O 0.994392; I-MISC 0.005020 | O 0.994631; I-MISC 0.004793 |

<a id="case-69"></a>
### 69. conll2003/en/552 — (a)

NFL AMERICAN FOOTBALL-THURSDAY 'S RESULT .

- **Gold:** ORGANIZATION "NFL" [0,3)
- **OpenVINO:** MISC "NFL" [0,3)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| NFL | [0,3) | 0 | B-MISC 0.998443; B-ORG 0.001020 | B-MISC 0.998507; B-ORG 0.000976 | B-MISC 0.998510; B-ORG 0.000966 |
| AM (context) | [4,6) | 0 | I-MISC 0.531364; B-MISC 0.463173 | I-MISC 0.522872; B-MISC 0.471679 | I-MISC 0.512098; B-MISC 0.482361 |

<a id="case-70"></a>
### 70. conll2003/en/557 — (a)

NCAA AMERICAN FOOTBALL-OHIO STATE 'S PACE FIRST REPEAT LOMBARDI AWARD WINNER .

- **Gold:** ORGANIZATION "NCAA" [0,4); MISC "FOOTBALL-OHIO STATE" [14,33); NAME "PACE" [37,41); MISC "LOMBARDI AWARD" [55,69)
- **OpenVINO:** MISC "NCAA" [0,4); ORGANIZATION "FOOTBALL-OHIO" [14,27)
- **ggml:** MISC "NCAA" [0,4); MISC "AMERICAN" [5,13); ORGANIZATION "FOOTBALL-OHIO" [14,27)
- **fp32 public:** MISC "NCAA" [0,4); MISC "AMERICAN" [5,13); ORGANIZATION "FOOTBALL-OHIO" [14,27)
- **Python q8_0/q6_K public:** MISC "NCAA" [0,4); MISC "AMERICAN" [5,13); ORGANIZATION "FOOTBALL-OHIO" [14,27)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 4); ggml TP/FP/FN=(0, 3, 4).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| NCAA (context) | [0,4) | 0 | B-MISC 0.882515; B-ORG 0.078623 | B-MISC 0.887062; B-ORG 0.072905 | B-MISC 0.889220; B-ORG 0.072889 |
| AM | [5,7) | 0 | B-MISC 0.910460; O 0.050549 | B-MISC 0.911626; O 0.051129 | B-MISC 0.915807; O 0.047042 |
| ##ER | [7,9) | 0 | B-MISC 0.933093; O 0.037542 | B-MISC 0.931561; O 0.039974 | B-MISC 0.928022; O 0.041862 |
| ##IC | [9,11) | 0 | B-MISC 0.837038; O 0.109348 | B-MISC 0.829421; O 0.116155 | B-MISC 0.828486; O 0.115262 |
| ##AN | [11,13) | 0 | B-MISC 0.872615; O 0.093306 | B-MISC 0.860557; O 0.103585 | B-MISC 0.867182; O 0.097828 |
| F (context) | [14,15) | 0 | O 0.992583; I-MISC 0.006316 | O 0.992463; I-MISC 0.006445 | O 0.991703; I-MISC 0.007147 |

<a id="case-71"></a>
### 71. conll2003/en/559 — (a)

Ohio State left tackle Orlando Pace became the first repeat winner of the Lombardi Award Thursday night when the Rotary Club of Houston again honoured him as college football 's lineman of the year .

- **Gold:** ORGANIZATION "Ohio State" [0,10); NAME "Orlando Pace" [23,35); MISC "Lombardi Award" [74,88); ORGANIZATION "Rotary Club" [113,124); LOCATION "Houston" [128,135)
- **OpenVINO:** LOCATION "Ohio State" [0,10); NAME "Orlando Pace" [23,35); MISC "Lombardi Award" [74,88); ORGANIZATION "Rotary Club" [113,124)
- **ggml:** LOCATION "Ohio State" [0,10); NAME "Orlando Pace" [23,35); MISC "Lombardi Award" [74,88); ORGANIZATION "Rotary Club of Houston" [113,135)
- **fp32 public:** LOCATION "Ohio State" [0,10); NAME "Orlando Pace" [23,35); MISC "Lombardi Award" [74,88); ORGANIZATION "Rotary Club of Houston" [113,135)
- **Python q8_0/q6_K public:** LOCATION "Ohio State" [0,10); NAME "Orlando Pace" [23,35); MISC "Lombardi Award" [74,88); ORGANIZATION "Rotary Club of Houston" [113,135)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(3, 1, 2); ggml TP/FP/FN=(2, 2, 3).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [109,112) | 0 | O 0.999906; I-ORG 0.000026 | O 0.999907; I-ORG 0.000026 | O 0.999908; I-ORG 0.000025 |
| R | [113,114) | 0 | B-ORG 0.997316; B-LOC 0.001571 | B-ORG 0.997173; B-LOC 0.001650 | B-ORG 0.996891; B-LOC 0.001900 |
| ##ota | [114,117) | 0 | B-ORG 0.998305; B-LOC 0.001073 | B-ORG 0.998242; B-LOC 0.001123 | B-ORG 0.998074; B-LOC 0.001237 |
| ##ry | [117,119) | 0 | B-ORG 0.998044; B-LOC 0.001198 | B-ORG 0.997981; B-LOC 0.001252 | B-ORG 0.997758; B-LOC 0.001424 |
| Club | [120,124) | 0 | I-ORG 0.996221; I-LOC 0.002724 | I-ORG 0.996112; I-LOC 0.002840 | I-ORG 0.995805; I-LOC 0.003082 |
| of | [125,127) | 0 | I-ORG 0.712089; O 0.275231 | I-ORG 0.715396; O 0.272026 | I-ORG 0.685915; O 0.300952 |
| Houston | [128,135) | 0 | I-ORG 0.837431; B-LOC 0.129644 | I-ORG 0.833417; B-LOC 0.133206 | I-ORG 0.825040; B-LOC 0.139913 |
| again (context) | [136,141) | 0 | O 0.999919; I-MISC 0.000018 | O 0.999919; I-MISC 0.000018 | O 0.999919; I-MISC 0.000018 |

<a id="case-72"></a>
### 72. conll2003/en/560 — (a)

Pace , a junior , helped Ohio State to a 10-1 record and a berth in the Rose Bowl against Arizona State .

- **Gold:** NAME "Pace" [0,4); ORGANIZATION "Ohio State" [25,35); MISC "Rose Bowl" [72,81); ORGANIZATION "Arizona State" [90,103)
- **OpenVINO:** NAME "Pace" [0,4); MISC "Rose Bowl" [72,81); LOCATION "Arizona State" [90,103)
- **ggml:** NAME "Pace" [0,4); ORGANIZATION "Ohio State" [25,35); MISC "Rose Bowl" [72,81); LOCATION "Arizona State" [90,103)
- **fp32 public:** NAME "Pace" [0,4); ORGANIZATION "Ohio State" [25,35); MISC "Rose Bowl" [72,81); LOCATION "Arizona State" [90,103)
- **Python q8_0/q6_K public:** NAME "Pace" [0,4); ORGANIZATION "Ohio State" [25,35); MISC "Rose Bowl" [72,81); LOCATION "Arizona State" [90,103)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 1, 2); ggml TP/FP/FN=(3, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| helped (context) | [18,24) | 0 | O 0.999939; B-PER 0.000016 | O 0.999939; B-PER 0.000017 | O 0.999938; B-PER 0.000017 |
| Ohio | [25,29) | 0 | B-ORG 0.584252; B-LOC 0.411047 | B-ORG 0.607357; B-LOC 0.388019 | B-ORG 0.618470; B-LOC 0.376904 |
| State | [30,35) | 0 | I-ORG 0.833957; I-LOC 0.105877 | I-ORG 0.845802; I-LOC 0.096987 | I-ORG 0.848853; I-LOC 0.095557 |
| to (context) | [36,38) | 0 | O 0.999959; I-MISC 0.000008 | O 0.999959; I-MISC 0.000008 | O 0.999959; I-MISC 0.000008 |

<a id="case-73"></a>
### 73. conll2003/en/607 — (b)

Schalke 04 17 7 4 6 25 26 25

- **Gold:** ORGANIZATION "Schalke 04" [0,10)
- **OpenVINO:** ORGANIZATION "Schalke" [0,7)
- **ggml:** ORGANIZATION "Schalke 04" [0,10)
- **fp32 public:** ORGANIZATION "Schalke" [0,7)
- **Python q8_0/q6_K public:** ORGANIZATION "Schalke 04" [0,10)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Sc | [0,2) | 0 | B-ORG 0.999716; B-PER 0.000144 | B-ORG 0.999716; B-PER 0.000145 | B-ORG 0.999716; B-PER 0.000143 |
| ##hal | [2,5) | 0 | B-ORG 0.999696; B-PER 0.000171 | B-ORG 0.999696; B-PER 0.000172 | B-ORG 0.999700; B-PER 0.000167 |
| ##ke | [5,7) | 0 | B-ORG 0.999656; B-PER 0.000208 | B-ORG 0.999656; B-PER 0.000208 | B-ORG 0.999667; B-PER 0.000198 |
| 04 | [8,10) | 0 | O 0.513162; I-ORG 0.484647 | I-ORG 0.510445; O 0.487378 | I-ORG 0.508514; O 0.489343 |
| 17 (context) | [11,13) | 0 | O 0.999938; I-ORG 0.000023 | O 0.999938; I-ORG 0.000023 | O 0.999938; I-ORG 0.000022 |

<a id="case-74"></a>
### 74. conll2003/en/700 — (a)

SOCCER SHOWCASE-BETTING ON REAL MADRID V BARCELONA .

- **Gold:** ORGANIZATION "REAL MADRID" [27,38); ORGANIZATION "BARCELONA" [41,50)
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "BARCELONA" [41,50)
- **fp32 public:** ORGANIZATION "BARCELONA" [41,50)
- **Python q8_0/q6_K public:** ORGANIZATION "BARCELONA" [41,50)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 2); ggml TP/FP/FN=(1, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| V (context) | [39,40) | 0 | O 0.996871; B-PER 0.000525 | O 0.996858; B-PER 0.000530 | O 0.996713; B-PER 0.000542 |
| BA | [41,43) | 0 | B-LOC 0.632474; B-ORG 0.352176 | B-LOC 0.622187; B-ORG 0.362410 | B-LOC 0.646439; B-ORG 0.338643 |
| ##RC | [43,45) | 0 | B-ORG 0.514599; B-LOC 0.472350 | B-ORG 0.527917; B-LOC 0.459151 | B-ORG 0.519332; B-LOC 0.467961 |
| ##EL | [45,47) | 0 | B-LOC 0.514268; B-ORG 0.476287 | B-LOC 0.501968; B-ORG 0.488604 | B-LOC 0.527836; B-ORG 0.463031 |
| ##ON | [47,49) | 0 | B-LOC 0.675390; B-ORG 0.317012 | B-LOC 0.666949; B-ORG 0.325408 | B-LOC 0.663027; B-ORG 0.329527 |
| ##A | [49,50) | 0 | B-ORG 0.766420; B-LOC 0.224469 | B-ORG 0.763249; B-LOC 0.227605 | B-ORG 0.756804; B-LOC 0.234250 |
| . (context) | [51,52) | 0 | O 0.999760; I-ORG 0.000050 | O 0.999762; I-ORG 0.000050 | O 0.999763; I-ORG 0.000049 |

<a id="case-75"></a>
### 75. conll2003/en/727 — (a)

5-1 Draw Real Madrid

- **Gold:** ORGANIZATION "Real Madrid" [9,20)
- **OpenVINO:** ORGANIZATION "Real Madrid" [9,20)
- **ggml:** ORGANIZATION "Draw Real Madrid" [4,20)
- **fp32 public:** ORGANIZATION "Draw Real Madrid" [4,20)
- **Python q8_0/q6_K public:** ORGANIZATION "Draw Real Madrid" [4,20)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(1, 0, 0); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 1 (context) | [2,3) | 0 | O 0.999954; B-PER 0.000011 | O 0.999954; B-PER 0.000011 | O 0.999955; B-PER 0.000011 |
| Draw | [4,8) | 0 | B-ORG 0.943552; O 0.052604 | B-ORG 0.951079; O 0.045321 | B-ORG 0.945942; O 0.050266 |
| Real | [9,13) | 0 | I-ORG 0.817129; B-ORG 0.168236 | I-ORG 0.834546; B-ORG 0.151358 | I-ORG 0.823084; B-ORG 0.162552 |
| Madrid | [14,20) | 0 | I-ORG 0.998978; O 0.000507 | I-ORG 0.998976; O 0.000509 | I-ORG 0.998958; O 0.000524 |

<a id="case-76"></a>
### 76. conll2003/en/758 — (a)

SOCCER SHOWCASE-FANS FACE BREATHALYSER TESTS , PAPER SAYS .

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "PAPER" [47,52)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [45,46) | 0 | O 0.998976; B-PER 0.000202 | O 0.998992; B-PER 0.000197 | O 0.999015; B-PER 0.000193 |
| PA | [47,49) | 0 | O 0.695529; B-ORG 0.140651 | O 0.704210; B-ORG 0.137557 | O 0.708104; B-ORG 0.134877 |
| ##P | [49,50) | 0 | O 0.395597; B-ORG 0.309798 | O 0.408145; B-ORG 0.305318 | O 0.412460; B-ORG 0.302209 |
| ##ER | [50,52) | 0 | B-ORG 0.521652; O 0.170179 | B-ORG 0.524789; O 0.173582 | B-ORG 0.525051; O 0.170988 |
| SA (context) | [53,55) | 0 | O 0.784595; B-ORG 0.069581 | O 0.787680; B-ORG 0.068738 | O 0.786085; B-ORG 0.068353 |

<a id="case-77"></a>
### 77. conll2003/en/822 — (b)

Along with leaders Vicenza , fourth-placed Bologna represent the biggest surprise of this Italian autumn .

- **Gold:** ORGANIZATION "Vicenza" [19,26); ORGANIZATION "Bologna" [43,50); MISC "Italian" [90,97)
- **OpenVINO:** ORGANIZATION "Vicenza" [19,26); ORGANIZATION "Bologna" [43,50); MISC "Italian" [90,97)
- **ggml:** NAME "Vicenza" [19,26); ORGANIZATION "Bologna" [43,50); MISC "Italian" [90,97)
- **fp32 public:** ORGANIZATION "Vicenza" [19,26); ORGANIZATION "Bologna" [43,50); MISC "Italian" [90,97)
- **Python q8_0/q6_K public:** NAME "Vicenza" [19,26); ORGANIZATION "Bologna" [43,50); MISC "Italian" [90,97)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(3, 0, 0); ggml TP/FP/FN=(2, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| leaders (context) | [11,18) | 0 | O 0.999948; B-MISC 0.000012 | O 0.999948; B-MISC 0.000012 | O 0.999947; B-MISC 0.000012 |
| Vice | [19,23) | 0 | B-ORG 0.847014; B-PER 0.138664 | B-ORG 0.802469; B-PER 0.182065 | B-ORG 0.799291; B-PER 0.185541 |
| ##nza | [23,26) | 0 | B-PER 0.782966; B-ORG 0.204074 | B-PER 0.827075; B-ORG 0.161403 | B-PER 0.843358; B-ORG 0.145918 |
| , (context) | [27,28) | 0 | O 0.999959; B-PER 0.000009 | O 0.999959; B-PER 0.000009 | O 0.999959; B-PER 0.000009 |

<a id="case-78"></a>
### 78. conll2003/en/841 — (a)

Parma may field new signing , Croat midfielder Mario Stanic , in an attempt to lift a miserable season which has seen them go without a win since a 1-0 triumph over Cagliari eight weeks ago .

- **Gold:** ORGANIZATION "Parma" [0,5); MISC "Croat" [30,35); NAME "Mario Stanic" [47,59); ORGANIZATION "Cagliari" [165,173)
- **OpenVINO:** ORGANIZATION "Parma" [0,5); MISC "Croat" [30,35); NAME "Mario Stanic" [47,59); ORGANIZATION "Cagliari" [165,173)
- **ggml:** ORGANIZATION "Parma" [0,5); ORGANIZATION "Croat" [30,35); NAME "Mario Stanic" [47,59); ORGANIZATION "Cagliari" [165,173)
- **fp32 public:** ORGANIZATION "Parma" [0,5); ORGANIZATION "Croat" [30,35); NAME "Mario Stanic" [47,59); ORGANIZATION "Cagliari" [165,173)
- **Python q8_0/q6_K public:** ORGANIZATION "Parma" [0,5); ORGANIZATION "Croat" [30,35); NAME "Mario Stanic" [47,59); ORGANIZATION "Cagliari" [165,173)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(4, 0, 0); ggml TP/FP/FN=(3, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [28,29) | 0 | O 0.999953; B-PER 0.000010 | O 0.999953; B-PER 0.000010 | O 0.999953; B-PER 0.000010 |
| C | [30,31) | 0 | B-ORG 0.807875; B-MISC 0.186885 | B-ORG 0.811245; B-MISC 0.183455 | B-ORG 0.822182; B-MISC 0.172514 |
| ##roa | [31,34) | 0 | B-MISC 0.697335; B-ORG 0.297008 | B-MISC 0.701351; B-ORG 0.292961 | B-MISC 0.699062; B-ORG 0.295140 |
| ##t | [34,35) | 0 | B-MISC 0.507763; B-ORG 0.485508 | B-MISC 0.522485; B-ORG 0.470714 | B-MISC 0.521148; B-ORG 0.471882 |
| midfielder (context) | [36,46) | 0 | O 0.999944; B-PER 0.000013 | O 0.999943; B-PER 0.000014 | O 0.999942; B-PER 0.000014 |

<a id="case-79"></a>
### 79. conll2003/en/878 — (c)

GUNMEN KILL FOUR IN S.AFRICA 'S ZULU PROVINCE .

- **Gold:** MISC "S.AFRICA" [20,28); MISC "ZULU" [32,36)
- **OpenVINO:** ∅
- **ggml:** MISC "S.AFRICA" [20,28); LOCATION "ZULU" [32,36)
- **fp32 public:** LOCATION "ZULU" [32,36)
- **Python q8_0/q6_K public:** LOCATION "ZULU" [32,36)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 2); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| IN (context) | [17,19) | 0 | O 0.993475; I-MISC 0.002240 | O 0.993470; I-MISC 0.002239 | O 0.993778; I-MISC 0.002083 |
| S | [20,21) | 0 | B-MISC 0.460260; B-LOC 0.382741 | B-MISC 0.428326; B-LOC 0.400458 | B-LOC 0.445651; B-MISC 0.393269 |
| . | [21,22) | 0 | B-MISC 0.564122; B-LOC 0.224169 | B-MISC 0.538740; B-LOC 0.229619 | B-MISC 0.508751; B-LOC 0.267237 |
| A | [22,23) | 0 | I-MISC 0.853726; I-ORG 0.073172 | I-MISC 0.844208; I-ORG 0.079768 | I-MISC 0.834197; I-ORG 0.078839 |
| ##F | [23,24) | 0 | I-MISC 0.740441; I-ORG 0.149497 | I-MISC 0.723164; I-ORG 0.162539 | I-MISC 0.712087; I-ORG 0.158263 |
| ##RI | [24,26) | 0 | I-MISC 0.817428; I-ORG 0.109715 | I-MISC 0.804488; I-ORG 0.119700 | I-MISC 0.802400; I-ORG 0.113273 |
| ##CA | [26,28) | 0 | I-MISC 0.767038; I-ORG 0.106300 | I-MISC 0.753186; I-ORG 0.117247 | I-MISC 0.741407; I-LOC 0.112718 |
| ' (context) | [29,30) | 0 | O 0.992091; I-MISC 0.005108 | O 0.992363; I-MISC 0.004883 | O 0.992254; I-MISC 0.004906 |
| S (context) | [30,31) | 0 | O 0.997690; I-MISC 0.000961 | O 0.997717; I-MISC 0.000934 | O 0.997582; I-MISC 0.000962 |
| Z | [32,33) | 0 | B-LOC 0.736026; O 0.131693 | B-LOC 0.740567; O 0.132351 | B-LOC 0.745671; O 0.134542 |
| ##U | [33,34) | 0 | B-LOC 0.713548; O 0.136239 | B-LOC 0.711473; O 0.141347 | B-LOC 0.729602; O 0.136318 |
| ##L | [34,35) | 0 | O 0.391547; B-LOC 0.313713 | O 0.389673; B-LOC 0.320088 | O 0.387172; B-LOC 0.338725 |
| ##U | [35,36) | 0 | B-LOC 0.574450; O 0.195341 | B-LOC 0.566315; O 0.197713 | B-LOC 0.574614; O 0.195979 |
| PR (context) | [37,39) | 0 | O 0.998461; B-ORG 0.000522 | O 0.998545; B-ORG 0.000494 | O 0.998514; B-ORG 0.000506 |

<a id="case-80"></a>
### 80. conll2003/en/901 — (a)

Czech diplomats , seeking to have their country included in the expected expansion of NATO , praised the selection of Albright , known to be a strong supporter of alliance 's integration of former Soveit-bloc countries .

- **Gold:** LOCATION "Czech" [0,5); ORGANIZATION "NATO" [86,90); NAME "Albright" [118,126); MISC "Soveit-bloc" [197,208)
- **OpenVINO:** MISC "Czech" [0,5); ORGANIZATION "NATO" [86,90); MISC "Soveit-bloc" [197,208)
- **ggml:** MISC "Czech" [0,5); ORGANIZATION "NATO" [86,90); ORGANIZATION "Albright" [118,126); MISC "Soveit-bloc" [197,208)
- **fp32 public:** MISC "Czech" [0,5); ORGANIZATION "NATO" [86,90); ORGANIZATION "Albright" [118,126); MISC "Soveit-bloc" [197,208)
- **Python q8_0/q6_K public:** MISC "Czech" [0,5); ORGANIZATION "NATO" [86,90); ORGANIZATION "Albright" [118,126); MISC "Soveit-bloc" [197,208)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 1, 2); ggml TP/FP/FN=(2, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| of (context) | [115,117) | 0 | O 0.999954; B-PER 0.000011 | O 0.999954; B-PER 0.000011 | O 0.999954; B-PER 0.000011 |
| Al | [118,120) | 0 | B-ORG 0.780727; B-PER 0.163504 | B-ORG 0.802298; B-PER 0.141793 | B-ORG 0.788756; B-PER 0.152637 |
| ##bright | [120,126) | 0 | B-ORG 0.717661; B-PER 0.203652 | B-ORG 0.738610; B-PER 0.182990 | B-ORG 0.727113; B-PER 0.191842 |
| , (context) | [127,128) | 0 | O 0.999957; I-ORG 0.000010 | O 0.999957; I-ORG 0.000011 | O 0.999957; I-ORG 0.000010 |

<a id="case-81"></a>
### 81. conll2003/en/906 — (a)

RADIO ROMANIA AFTERNOON HEALINES AT 4 PM .

- **Gold:** ORGANIZATION "RADIO ROMANIA" [0,13)
- **OpenVINO:** ∅
- **ggml:** MISC "RADIO" [0,5)
- **fp32 public:** MISC "RADIO" [0,5)
- **Python q8_0/q6_K public:** MISC "RADIO" [0,5)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| RA | [0,2) | 0 | B-MISC 0.790717; B-ORG 0.193638 | B-MISC 0.772185; B-ORG 0.211510 | B-MISC 0.778660; B-ORG 0.204739 |
| ##DI | [2,4) | 0 | B-ORG 0.559201; B-MISC 0.407971 | B-ORG 0.594202; B-MISC 0.374253 | B-ORG 0.586583; B-MISC 0.380718 |
| ##O | [4,5) | 0 | B-ORG 0.691161; B-MISC 0.278511 | B-ORG 0.710072; B-MISC 0.260239 | B-ORG 0.715339; B-MISC 0.254336 |
| ROM (context) | [6,9) | 0 | I-ORG 0.839134; I-MISC 0.082471 | I-ORG 0.848807; I-MISC 0.075173 | I-ORG 0.840682; I-MISC 0.078808 |

<a id="case-82"></a>
### 82. conll2003/en/908 — (a)

Radio Romania news headlines :

- **Gold:** ORGANIZATION "Radio Romania" [0,13)
- **OpenVINO:** ORGANIZATION "Radio" [0,5); LOCATION "Romania" [6,13)
- **ggml:** ORGANIZATION "Radio Romania" [0,13)
- **fp32 public:** ORGANIZATION "Radio Romania" [0,13)
- **Python q8_0/q6_K public:** ORGANIZATION "Radio Romania" [0,13)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 2, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Radio | [0,5) | 0 | B-ORG 0.990443; O 0.007265 | B-ORG 0.989325; O 0.008156 | B-ORG 0.990074; O 0.007569 |
| Romania | [6,13) | 0 | I-ORG 0.826437; B-LOC 0.156384 | I-ORG 0.826793; B-LOC 0.155620 | I-ORG 0.860879; B-LOC 0.122777 |
| news (context) | [14,18) | 0 | O 0.999940; I-ORG 0.000018 | O 0.999940; I-ORG 0.000019 | O 0.999940; I-ORG 0.000019 |

<a id="case-83"></a>
### 83. conll2003/en/936 — (a)

Many of these citizens were Jews murdered during the war , when Nazi German invaders killed most of Poland 's 3.5 million Jews .

- **Gold:** MISC "Jews" [28,32); MISC "Nazi" [64,68); MISC "German" [69,75); LOCATION "Poland" [100,106); MISC "Jews" [122,126)
- **OpenVINO:** MISC "Jews" [28,32); MISC "Nazi" [64,68); MISC "German" [69,75); LOCATION "Poland" [100,106); MISC "Jews" [122,126)
- **ggml:** MISC "Jews" [28,32); MISC "Nazi" [64,68); LOCATION "Poland" [100,106); MISC "Jews" [122,126)
- **fp32 public:** MISC "Jews" [28,32); MISC "Nazi" [64,68); LOCATION "Poland" [100,106); MISC "Jews" [122,126)
- **Python q8_0/q6_K public:** MISC "Jews" [28,32); MISC "Nazi" [64,68); LOCATION "Poland" [100,106); MISC "Jews" [122,126)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(5, 0, 0); ggml TP/FP/FN=(4, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Nazi (context) | [64,68) | 0 | B-MISC 0.999000; B-ORG 0.000389 | B-MISC 0.998995; B-ORG 0.000385 | B-MISC 0.999012; B-ORG 0.000384 |
| German | [69,75) | 0 | B-MISC 0.670622; I-MISC 0.326410 | B-MISC 0.698361; I-MISC 0.298763 | B-MISC 0.657282; I-MISC 0.339737 |
| invaders (context) | [76,84) | 0 | O 0.999815; I-MISC 0.000080 | O 0.999813; I-MISC 0.000082 | O 0.999809; I-MISC 0.000083 |

<a id="case-84"></a>
### 84. conll2003/en/944 — (a)

The conservative Radical Democrats ( FDP ) have said they would ask parliament next week to order Swiss banks to put some 40 million Swiss francs ( $ 31 million ) in dormant wealth into a fund earmarked for Jewish groups and charitable organisations .

- **Gold:** ORGANIZATION "Radical Democrats" [17,34); ORGANIZATION "FDP" [37,40); MISC "Swiss" [98,103); MISC "Swiss" [133,138); MISC "Jewish" [207,213)
- **OpenVINO:** ORGANIZATION "FDP" [37,40); MISC "Swiss" [98,103); MISC "Swiss" [133,138); MISC "Jewish" [207,213)
- **ggml:** MISC "Radical Democrats" [17,34); ORGANIZATION "FDP" [37,40); MISC "Swiss" [98,103); MISC "Swiss" [133,138); MISC "Jewish" [207,213)
- **fp32 public:** MISC "Radical Democrats" [17,34); ORGANIZATION "FDP" [37,40); MISC "Swiss" [98,103); MISC "Swiss" [133,138); MISC "Jewish" [207,213)
- **Python q8_0/q6_K public:** MISC "Radical Democrats" [17,34); ORGANIZATION "FDP" [37,40); MISC "Swiss" [98,103); MISC "Swiss" [133,138); MISC "Jewish" [207,213)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(4, 0, 1); ggml TP/FP/FN=(4, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| conservative (context) | [4,16) | 0 | O 0.999902; B-MISC 0.000033 | O 0.999901; B-MISC 0.000033 | O 0.999901; B-MISC 0.000033 |
| Radical | [17,24) | 0 | B-MISC 0.789801; B-ORG 0.198905 | B-MISC 0.791492; B-ORG 0.197045 | B-MISC 0.770469; B-ORG 0.216706 |
| Democrats | [25,34) | 0 | I-MISC 0.910032; I-ORG 0.067557 | I-MISC 0.912085; I-ORG 0.065700 | I-MISC 0.893312; I-ORG 0.081841 |
| ( (context) | [35,36) | 0 | O 0.999885; I-ORG 0.000045 | O 0.999883; I-ORG 0.000046 | O 0.999882; I-ORG 0.000046 |

<a id="case-85"></a>
### 85. conll2003/en/962 — (c)

Some analysts say cheaper but high-quality Czech imports could invade Poland once tariffs for CEFTA countries are lifted in 1998 , but van Boxmeer says such a threat might be exaggerated despite the Czech beer market 's overcapacity .

- **Gold:** LOCATION "Czech" [43,48); LOCATION "Poland" [70,76); ORGANIZATION "CEFTA" [94,99); NAME "Boxmeer" [139,146); LOCATION "Czech" [199,204)
- **OpenVINO:** MISC "Czech" [43,48); LOCATION "Poland" [70,76); LOCATION "CEFTA" [94,99); NAME "van Boxmeer" [135,146); MISC "Czech" [199,204)
- **ggml:** MISC "Czech" [43,48); LOCATION "Poland" [70,76); NAME "van Boxmeer" [135,146); MISC "Czech" [199,204)
- **fp32 public:** MISC "Czech" [43,48); LOCATION "Poland" [70,76); ORGANIZATION "CEFTA" [94,99); NAME "van Boxmeer" [135,146); MISC "Czech" [199,204)
- **Python q8_0/q6_K public:** MISC "Czech" [43,48); LOCATION "Poland" [70,76); NAME "van Boxmeer" [135,146); MISC "Czech" [199,204)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 4, 4); ggml TP/FP/FN=(1, 3, 4).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| for (context) | [90,93) | 0 | O 0.999960; B-MISC 0.000008 | O 0.999960; B-MISC 0.000008 | O 0.999960; B-MISC 0.000008 |
| CE | [94,96) | 0 | B-ORG 0.450684; B-LOC 0.296601 | B-ORG 0.451051; B-LOC 0.291791 | B-ORG 0.467128; B-LOC 0.291729 |
| ##FT | [96,98) | 0 | B-LOC 0.331182; B-ORG 0.329316 | B-ORG 0.335545; B-MISC 0.331403 | B-ORG 0.340972; B-LOC 0.333265 |
| ##A | [98,99) | 0 | B-ORG 0.801562; B-MISC 0.119605 | B-ORG 0.796904; B-MISC 0.123769 | B-ORG 0.799372; B-MISC 0.118817 |
| countries (context) | [100,109) | 0 | O 0.999815; I-ORG 0.000069 | O 0.999816; I-ORG 0.000070 | O 0.999811; I-ORG 0.000073 |

<a id="case-86"></a>
### 86. conll2003/en/998 — (a)

One ADS represents 20 ordinary shares -- Jakarta newsroom +6221 384-6364 .

- **Gold:** LOCATION "Jakarta" [41,48)
- **OpenVINO:** LOCATION "Jakarta" [41,48)
- **ggml:** ORGANIZATION "ADS" [4,7); LOCATION "Jakarta" [41,48)
- **fp32 public:** ORGANIZATION "ADS" [4,7); LOCATION "Jakarta" [41,48)
- **Python q8_0/q6_K public:** ORGANIZATION "ADS" [4,7); LOCATION "Jakarta" [41,48)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(1, 0, 0); ggml TP/FP/FN=(1, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| One (context) | [0,3) | 0 | O 0.996759; B-ORG 0.001366 | O 0.996901; B-ORG 0.001295 | O 0.996928; B-ORG 0.001296 |
| AD | [4,6) | 0 | B-ORG 0.933200; B-MISC 0.060561 | B-ORG 0.928184; B-MISC 0.065261 | B-ORG 0.935091; B-MISC 0.058633 |
| ##S | [6,7) | 0 | B-ORG 0.774768; B-MISC 0.221667 | B-ORG 0.745074; B-MISC 0.251234 | B-ORG 0.766814; B-MISC 0.229605 |
| represents (context) | [8,18) | 0 | O 0.999923; I-ORG 0.000020 | O 0.999923; I-ORG 0.000020 | O 0.999923; I-ORG 0.000020 |

<a id="case-87"></a>
### 87. conll2003/en/1027 — (a)

Mediterranean oil products were steady to mostly lower on Friday after Elf refinery workers voted to end their nine-day strike .

- **Gold:** ORGANIZATION "Elf" [71,74)
- **OpenVINO:** ∅
- **ggml:** MISC "Mediterranean" [0,13); ORGANIZATION "Elf" [71,74)
- **fp32 public:** MISC "Mediterranean" [0,13); ORGANIZATION "Elf" [71,74)
- **Python q8_0/q6_K public:** MISC "Mediterranean" [0,13); ORGANIZATION "Elf" [71,74)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(1, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Mediterranean | [0,13) | 0 | B-MISC 0.955127; B-LOC 0.042705 | B-MISC 0.964300; B-LOC 0.033719 | B-MISC 0.963315; B-LOC 0.034623 |
| oil (context) | [14,17) | 0 | O 0.999942; I-ORG 0.000018 | O 0.999942; I-ORG 0.000018 | O 0.999942; I-ORG 0.000018 |
| after (context) | [65,70) | 0 | O 0.999971; B-PER 0.000005 | O 0.999971; B-PER 0.000005 | O 0.999971; B-PER 0.000005 |
| El | [71,73) | 0 | B-ORG 0.923222; B-LOC 0.052991 | B-ORG 0.916493; B-LOC 0.059080 | B-ORG 0.910064; B-LOC 0.064490 |
| ##f | [73,74) | 0 | B-ORG 0.873598; B-LOC 0.105242 | B-ORG 0.861281; B-LOC 0.117234 | B-ORG 0.851084; B-LOC 0.126156 |
| re (context) | [75,77) | 0 | O 0.999836; I-ORG 0.000101 | O 0.999834; I-ORG 0.000102 | O 0.999834; I-ORG 0.000102 |

<a id="case-88"></a>
### 88. conll2003/en/1034 — (a)

High sulphur cracked fuel lost about $ 3 to $ 109-111 fob Med with several cargoes threatening to overhang the market .

- **Gold:** ∅
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "Med" [58,61)
- **fp32 public:** ORGANIZATION "Med" [58,61)
- **Python q8_0/q6_K public:** ORGANIZATION "Med" [58,61)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(0, 0, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ##ob (context) | [55,57) | 0 | O 0.999944; B-MISC 0.000013 | O 0.999944; B-MISC 0.000013 | O 0.999944; B-MISC 0.000013 |
| Me | [58,60) | 0 | B-ORG 0.848536; O 0.108175 | B-ORG 0.852847; O 0.103938 | B-ORG 0.854858; O 0.101749 |
| ##d | [60,61) | 0 | B-ORG 0.886814; B-MISC 0.080303 | B-ORG 0.887992; B-MISC 0.079694 | B-ORG 0.880874; B-MISC 0.087106 |
| with (context) | [62,66) | 0 | O 0.999959; I-ORG 0.000008 | O 0.999959; I-ORG 0.000008 | O 0.999958; I-ORG 0.000008 |

<a id="case-89"></a>
### 89. conll2003/en/1056 — (a)

British Prime Minister John Major 's office said on Friday that rebel Conservative MP Sir John Gorst had not " resigned the whip " ( quit the parliamentary party ) and the government still had a majority in the 651-seat parliament .

- **Gold:** MISC "British" [0,7); NAME "John Major" [23,33); MISC "Conservative" [70,82); NAME "John Gorst" [90,100)
- **OpenVINO:** MISC "British" [0,7); NAME "John Major" [23,33); NAME "John Gorst" [90,100)
- **ggml:** MISC "British" [0,7); NAME "John Major" [23,33); MISC "Conservative" [70,82); NAME "John Gorst" [90,100)
- **fp32 public:** MISC "British" [0,7); NAME "John Major" [23,33); MISC "Conservative" [70,82); NAME "John Gorst" [90,100)
- **Python q8_0/q6_K public:** MISC "British" [0,7); NAME "John Major" [23,33); MISC "Conservative" [70,82); NAME "John Gorst" [90,100)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(3, 0, 1); ggml TP/FP/FN=(4, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| rebel (context) | [64,69) | 0 | O 0.999963; B-MISC 0.000008 | O 0.999963; B-MISC 0.000007 | O 0.999964; B-MISC 0.000007 |
| Conservative | [70,82) | 0 | B-MISC 0.765067; O 0.122638 | B-MISC 0.773544; O 0.111759 | B-MISC 0.774814; O 0.116471 |
| MP (context) | [83,85) | 0 | O 0.999870; B-ORG 0.000028 | O 0.999868; B-ORG 0.000028 | O 0.999869; B-ORG 0.000028 |

<a id="case-90"></a>
### 90. conll2003/en/1066 — (b)

Information technology firm Electronic Data Systems said on Friday it had bagged a contract for the first air traffic control project being funded under the Private Finance Initiative .

- **Gold:** ORGANIZATION "Electronic Data Systems" [28,51)
- **OpenVINO:** ORGANIZATION "Electronic Data Systems" [28,51); MISC "Private Finance Initiative" [157,183)
- **ggml:** ORGANIZATION "Electronic Data Systems" [28,51); MISC "Private" [157,164)
- **fp32 public:** ORGANIZATION "Electronic Data Systems" [28,51); MISC "Private Finance Initiative" [157,183)
- **Python q8_0/q6_K public:** ORGANIZATION "Electronic Data Systems" [28,51); MISC "Private" [157,164)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 0); ggml TP/FP/FN=(1, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [153,156) | 0 | O 0.999942; B-MISC 0.000012 | O 0.999942; B-MISC 0.000012 | O 0.999942; B-MISC 0.000012 |
| Private | [157,164) | 0 | B-MISC 0.890550; B-ORG 0.108056 | B-MISC 0.886025; B-ORG 0.112558 | B-MISC 0.875005; B-ORG 0.123550 |
| Finance | [165,172) | 0 | I-MISC 0.510432; I-ORG 0.483353 | I-ORG 0.503621; I-MISC 0.490230 | I-ORG 0.546938; I-MISC 0.446902 |
| Initiative | [173,183) | 0 | I-MISC 0.936556; I-ORG 0.056805 | I-MISC 0.933337; I-ORG 0.059762 | I-MISC 0.923969; I-ORG 0.068892 |
| . (context) | [184,185) | 0 | O 0.999856; I-ORG 0.000042 | O 0.999853; I-ORG 0.000043 | O 0.999852; I-ORG 0.000043 |

<a id="case-91"></a>
### 91. conll2003/en/1068 — (a)

The contract involved upgrading the flight data processing system at the Oceanic Control Centre in Prestwick in south west Scotland for National Air Traffic Services Ltd ( NATS ) , subsidiary of the Civil Aviation Authority .

- **Gold:** LOCATION "Oceanic Control Centre" [73,95); LOCATION "Prestwick" [99,108); LOCATION "Scotland" [123,131); ORGANIZATION "National Air Traffic Services Ltd" [136,169); ORGANIZATION "NATS" [172,176); ORGANIZATION "Civil Aviation Authority" [199,223)
- **OpenVINO:** LOCATION "Prestwick" [99,108); LOCATION "Scotland" [123,131); ORGANIZATION "National Air Traffic Services Ltd" [136,169); ORGANIZATION "NATS" [172,176); ORGANIZATION "Civil Aviation Authority" [199,223)
- **ggml:** LOCATION "Oceanic Control Centre" [73,95); LOCATION "Prestwick" [99,108); LOCATION "Scotland" [123,131); ORGANIZATION "National Air Traffic Services Ltd" [136,169); ORGANIZATION "NATS" [172,176); ORGANIZATION "Civil Aviation Authority" [199,223)
- **fp32 public:** LOCATION "Oceanic Control Centre" [73,95); LOCATION "Prestwick" [99,108); LOCATION "Scotland" [123,131); ORGANIZATION "National Air Traffic Services Ltd" [136,169); ORGANIZATION "NATS" [172,176); ORGANIZATION "Civil Aviation Authority" [199,223)
- **Python q8_0/q6_K public:** LOCATION "Oceanic Control Centre" [73,95); LOCATION "Prestwick" [99,108); LOCATION "Scotland" [123,131); ORGANIZATION "National Air Traffic Services Ltd" [136,169); ORGANIZATION "NATS" [172,176); ORGANIZATION "Civil Aviation Authority" [199,223)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(5, 0, 1); ggml TP/FP/FN=(6, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [69,72) | 0 | O 0.999901; I-ORG 0.000021 | O 0.999901; I-ORG 0.000022 | O 0.999901; I-ORG 0.000022 |
| Ocean | [73,78) | 0 | B-LOC 0.642386; B-ORG 0.348845 | B-LOC 0.620449; B-ORG 0.370788 | B-LOC 0.649513; B-ORG 0.341762 |
| ##ic | [78,80) | 0 | B-LOC 0.704857; B-ORG 0.284529 | B-LOC 0.689134; B-ORG 0.300255 | B-LOC 0.704354; B-ORG 0.285562 |
| Control | [81,88) | 0 | I-LOC 0.945360; I-ORG 0.051303 | I-LOC 0.941918; I-ORG 0.054732 | I-LOC 0.948735; I-ORG 0.048083 |
| Centre | [89,95) | 0 | I-LOC 0.916192; I-ORG 0.078050 | I-LOC 0.911323; I-ORG 0.082815 | I-LOC 0.915356; I-ORG 0.079018 |
| in (context) | [96,98) | 0 | O 0.999806; I-ORG 0.000069 | O 0.999802; I-ORG 0.000070 | O 0.999802; I-ORG 0.000070 |

<a id="case-92"></a>
### 92. conll2003/en/1103 — (c)

Canadian West Coast Vessel Loadings - CWB .

- **Gold:** MISC "Canadian" [0,8)
- **OpenVINO:** ORGANIZATION "CWB" [38,41)
- **ggml:** NAME "Vessel Loadings" [20,35); ORGANIZATION "CWB" [38,41)
- **fp32 public:** NAME "Vessel" [20,26); ORGANIZATION "CWB" [38,41)
- **Python q8_0/q6_K public:** NAME "Vessel Loadings" [20,35); ORGANIZATION "CWB" [38,41)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Coast (context) | [14,19) | 0 | I-ORG 0.738858; I-LOC 0.144468 | I-ORG 0.704196; I-LOC 0.171623 | I-ORG 0.769314; I-LOC 0.124912 |
| V | [20,21) | 0 | I-ORG 0.677585; O 0.278942 | I-ORG 0.616316; O 0.328735 | I-ORG 0.618600; O 0.330039 |
| ##ess | [21,24) | 0 | B-PER 0.738871; I-ORG 0.149942 | B-PER 0.796172; I-ORG 0.107961 | B-PER 0.799911; I-ORG 0.106456 |
| ##el | [24,26) | 0 | I-ORG 0.480689; B-PER 0.315591 | B-PER 0.401143; I-ORG 0.391837 | B-PER 0.410286; I-ORG 0.384865 |
| Lo | [27,29) | 0 | I-PER 0.998309; I-ORG 0.000662 | I-PER 0.998401; I-ORG 0.000611 | I-PER 0.998283; I-ORG 0.000681 |
| ##ading | [29,34) | 0 | I-PER 0.997857; I-ORG 0.000589 | I-PER 0.997997; O 0.000546 | I-PER 0.997877; I-ORG 0.000599 |
| ##s | [34,35) | 0 | I-PER 0.996604; I-ORG 0.001626 | I-PER 0.996867; I-ORG 0.001457 | I-PER 0.996724; I-ORG 0.001558 |
| - (context) | [36,37) | 0 | O 0.997697; I-ORG 0.000714 | O 0.997715; I-ORG 0.000717 | O 0.997597; I-ORG 0.000760 |

<a id="case-93"></a>
### 93. conll2003/en/1130 — (b)

Thai Resource 264 31/12 Ras Tanura / Red Sea W46.50 Mobil .

- **Gold:** MISC "Thai Resource" [0,13); LOCATION "Ras Tanura" [24,34); LOCATION "Red Sea" [37,44); ORGANIZATION "Mobil" [52,57)
- **OpenVINO:** LOCATION "Ras Tanura" [24,34); LOCATION "Red Sea" [37,44); ORGANIZATION "Mobil" [52,57)
- **ggml:** ORGANIZATION "Thai" [0,4); LOCATION "Ras Tanura" [24,34); LOCATION "Red Sea" [37,44); ORGANIZATION "Mobil" [52,57)
- **fp32 public:** LOCATION "Ras Tanura" [24,34); LOCATION "Red Sea" [37,44); ORGANIZATION "Mobil" [52,57)
- **Python q8_0/q6_K public:** ORGANIZATION "Thai" [0,4); LOCATION "Ras Tanura" [24,34); LOCATION "Red Sea" [37,44); ORGANIZATION "Mobil" [52,57)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(3, 0, 1); ggml TP/FP/FN=(3, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Thai | [0,4) | 0 | B-ORG 0.699364; B-MISC 0.254450 | B-ORG 0.700939; B-MISC 0.252645 | B-ORG 0.712669; B-MISC 0.241947 |
| Resource (context) | [5,13) | 0 | O 0.626659; I-ORG 0.224268 | O 0.622258; I-ORG 0.230144 | O 0.615593; I-ORG 0.236946 |

<a id="case-94"></a>
### 94. conll2003/en/1132 — (a)

Lula I 85 25/12 Sidi Kreir / Augusta W100 Exxon .

- **Gold:** MISC "Lula I" [0,6); LOCATION "Sidi Kreir" [16,26); LOCATION "Augusta" [29,36); ORGANIZATION "Exxon" [42,47)
- **OpenVINO:** ORGANIZATION "Lula I" [0,6); LOCATION "Sidi Kreir" [16,26); LOCATION "Augusta" [29,36)
- **ggml:** ORGANIZATION "Lula I" [0,6); LOCATION "Sidi" [16,20); LOCATION "Augusta" [29,36); ORGANIZATION "Exxon" [42,47)
- **fp32 public:** ORGANIZATION "Lula I" [0,6); LOCATION "Sidi" [16,20); LOCATION "Augusta" [29,36); ORGANIZATION "Exxon" [42,47)
- **Python q8_0/q6_K public:** ORGANIZATION "Lula I" [0,6); LOCATION "Sidi" [16,20); LOCATION "Augusta" [29,36); ORGANIZATION "Exxon" [42,47)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 1, 2); ggml TP/FP/FN=(2, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 12 (context) | [13,15) | 0 | O 0.999940; I-MISC 0.000021 | O 0.999941; I-MISC 0.000021 | O 0.999940; I-MISC 0.000021 |
| Sid | [16,19) | 0 | B-LOC 0.507927; B-ORG 0.452516 | B-LOC 0.506005; B-ORG 0.459711 | B-LOC 0.497711; B-ORG 0.470546 |
| ##i | [19,20) | 0 | B-LOC 0.904406; B-ORG 0.076787 | B-LOC 0.905714; B-ORG 0.077306 | B-LOC 0.908991; B-ORG 0.075029 |
| K | [21,22) | 0 | I-ORG 0.745927; I-LOC 0.212820 | I-ORG 0.742160; I-LOC 0.221614 | I-ORG 0.742137; I-LOC 0.223178 |
| ##re | [22,24) | 0 | I-ORG 0.746172; I-LOC 0.156453 | I-ORG 0.747000; I-LOC 0.170440 | I-ORG 0.756130; I-LOC 0.166669 |
| ##ir | [24,26) | 0 | I-ORG 0.635758; I-LOC 0.254592 | I-ORG 0.642766; I-LOC 0.264191 | I-ORG 0.652559; I-LOC 0.258853 |
| / (context) | [27,28) | 0 | O 0.998562; I-ORG 0.001036 | O 0.998558; I-ORG 0.001046 | O 0.998497; I-ORG 0.001093 |
| ##100 (context) | [38,41) | 0 | O 0.995761; B-ORG 0.002315 | O 0.995952; B-ORG 0.002210 | O 0.995575; B-ORG 0.002440 |
| Ex | [42,44) | 0 | B-ORG 0.945732; O 0.028983 | B-ORG 0.951981; O 0.025324 | B-ORG 0.947811; O 0.027437 |
| ##xon | [44,47) | 0 | B-ORG 0.973944; O 0.014137 | B-ORG 0.976166; O 0.012917 | B-ORG 0.973270; O 0.014479 |
| . (context) | [48,49) | 0 | O 0.999168; I-ORG 0.000532 | O 0.999130; I-ORG 0.000561 | O 0.999143; I-ORG 0.000557 |

<a id="case-95"></a>
### 95. conll2003/en/1150 — (a)

Wall St speculates about Santa Fe savior .

- **Gold:** LOCATION "Wall St" [0,7); LOCATION "Santa Fe" [25,33)
- **OpenVINO:** ORGANIZATION "Wall St" [0,7); LOCATION "Santa Fe" [25,33)
- **ggml:** ORGANIZATION "Wall" [0,4); LOCATION "Santa Fe" [25,33)
- **fp32 public:** ORGANIZATION "Wall" [0,4); LOCATION "Santa Fe" [25,33)
- **Python q8_0/q6_K public:** ORGANIZATION "Wall" [0,4); LOCATION "Santa Fe" [25,33)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Wall | [0,4) | 0 | B-ORG 0.745667; B-LOC 0.241453 | B-ORG 0.757690; B-LOC 0.229907 | B-ORG 0.759340; B-LOC 0.228350 |
| St | [5,7) | 0 | I-LOC 0.517008; I-ORG 0.473958 | I-LOC 0.507873; I-ORG 0.483151 | I-LOC 0.496639; I-ORG 0.494468 |
| s (context) | [8,9) | 0 | O 0.999961; B-PER 0.000008 | O 0.999960; B-PER 0.000008 | O 0.999960; B-PER 0.000008 |

<a id="case-96"></a>
### 96. conll2003/en/1157 — (a)

Analysts predict Santa Fe will go to the highest bidder , and that if a rival buyer is found , Newmont may not be able to match its offer .

- **Gold:** ORGANIZATION "Santa Fe" [17,25); ORGANIZATION "Newmont" [95,102)
- **OpenVINO:** ORGANIZATION "Santa Fe" [17,25)
- **ggml:** ORGANIZATION "Santa Fe" [17,25); ORGANIZATION "Newmont" [95,102)
- **fp32 public:** ORGANIZATION "Santa Fe" [17,25); ORGANIZATION "Newmont" [95,102)
- **Python q8_0/q6_K public:** ORGANIZATION "Santa Fe" [17,25); ORGANIZATION "Newmont" [95,102)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(2, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [93,94) | 0 | O 0.999970; B-PER 0.000005 | O 0.999970; I-ORG 0.000005 | O 0.999970; B-PER 0.000005 |
| New | [95,98) | 0 | B-ORG 0.819221; B-PER 0.091373 | B-ORG 0.858305; B-PER 0.069855 | B-ORG 0.852352; B-PER 0.071253 |
| ##mont | [98,102) | 0 | B-ORG 0.893637; B-PER 0.065438 | B-ORG 0.917088; B-PER 0.049911 | B-ORG 0.912953; B-PER 0.052965 |
| may (context) | [103,106) | 0 | O 0.999968; I-MISC 0.000007 | O 0.999968; I-ORG 0.000007 | O 0.999968; I-ORG 0.000007 |

<a id="case-97"></a>
### 97. conll2003/en/1159 — (a)

Newmont , in fact , will not benefit from the Santa Fe acquisition on an earnings basis for at least two years , which also limits its capacity to raise its offer .

- **Gold:** ORGANIZATION "Newmont" [0,7); ORGANIZATION "Santa Fe" [46,54)
- **OpenVINO:** ORGANIZATION "Newmont" [0,7); LOCATION "Santa Fe" [46,54)
- **ggml:** ORGANIZATION "Newmont" [0,7); ORGANIZATION "Santa" [46,51)
- **fp32 public:** ORGANIZATION "Newmont" [0,7); ORGANIZATION "Santa" [46,51)
- **Python q8_0/q6_K public:** ORGANIZATION "Newmont" [0,7); ORGANIZATION "Santa" [46,51)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [42,45) | 0 | O 0.999952; B-MISC 0.000014 | O 0.999952; B-MISC 0.000014 | O 0.999951; B-MISC 0.000014 |
| Santa | [46,51) | 0 | B-ORG 0.886942; B-LOC 0.105394 | B-ORG 0.899495; B-LOC 0.093336 | B-ORG 0.901991; B-LOC 0.090459 |
| Fe | [52,54) | 0 | I-LOC 0.693139; I-ORG 0.297156 | I-LOC 0.675358; I-ORG 0.314863 | I-LOC 0.657064; I-ORG 0.332813 |
| acquisition (context) | [55,66) | 0 | O 0.999934; I-ORG 0.000026 | O 0.999933; I-ORG 0.000027 | O 0.999933; I-ORG 0.000027 |

<a id="case-98"></a>
### 98. conll2003/en/1161 — (a)

Analysts and arbitrageurs immediately ruled out Barrick Gold Corp and Bre-X Minerals Ltd as Santa Fe saviors because they are locked in negotiations over their splitting Indonesia 's Busang vast gold deposit .

- **Gold:** ORGANIZATION "Barrick Gold Corp" [48,65); ORGANIZATION "Bre-X Minerals Ltd" [70,88); ORGANIZATION "Santa Fe" [92,100); LOCATION "Indonesia" [170,179); ORGANIZATION "Busang" [183,189)
- **OpenVINO:** ORGANIZATION "Barrick Gold Corp" [48,65); ORGANIZATION "Bre-X Minerals Ltd" [70,88); ORGANIZATION "Santa Fe" [92,100); LOCATION "Indonesia" [170,179); LOCATION "Busang" [183,189)
- **ggml:** ORGANIZATION "Barrick Gold Corp" [48,65); ORGANIZATION "Bre-X Minerals Ltd" [70,88); ORGANIZATION "Santa" [92,97); LOCATION "Indonesia" [170,179); LOCATION "Busang" [183,189)
- **fp32 public:** ORGANIZATION "Barrick Gold Corp" [48,65); ORGANIZATION "Bre-X Minerals Ltd" [70,88); ORGANIZATION "Santa" [92,97); LOCATION "Indonesia" [170,179); LOCATION "Busang" [183,189)
- **Python q8_0/q6_K public:** ORGANIZATION "Barrick Gold Corp" [48,65); ORGANIZATION "Bre-X Minerals Ltd" [70,88); ORGANIZATION "Santa" [92,97); LOCATION "Indonesia" [170,179); LOCATION "Busang" [183,189)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(4, 1, 1); ggml TP/FP/FN=(3, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| as (context) | [89,91) | 0 | O 0.999900; I-ORG 0.000034 | O 0.999899; I-ORG 0.000034 | O 0.999898; I-ORG 0.000034 |
| Santa | [92,97) | 0 | B-ORG 0.779911; B-LOC 0.213472 | B-ORG 0.783834; B-LOC 0.209496 | B-ORG 0.785042; B-LOC 0.208173 |
| Fe | [98,100) | 0 | I-LOC 0.791152; I-ORG 0.196708 | I-LOC 0.787495; I-ORG 0.200207 | I-LOC 0.764330; I-ORG 0.222940 |
| sa (context) | [101,103) | 0 | O 0.998793; I-ORG 0.000701 | O 0.998859; I-ORG 0.000653 | O 0.998897; I-ORG 0.000625 |

<a id="case-99"></a>
### 99. conll2003/en/1173 — (a)

Newmont proposed to Santa Fe a stock-swap merger at a ratio of 0.33 Newmont shares for each Santa Fe shares .

- **Gold:** ORGANIZATION "Newmont" [0,7); LOCATION "Santa Fe" [20,28); ORGANIZATION "Newmont" [68,75); ORGANIZATION "Santa Fe" [92,100)
- **OpenVINO:** ORGANIZATION "Newmont" [0,7); ORGANIZATION "Santa Fe" [20,28); ORGANIZATION "Newmont" [68,75); LOCATION "Santa Fe" [92,100)
- **ggml:** ORGANIZATION "Newmont" [0,7); ORGANIZATION "Santa Fe" [20,28); ORGANIZATION "Newmont" [68,75); ORGANIZATION "Santa Fe" [92,100)
- **fp32 public:** ORGANIZATION "Newmont" [0,7); ORGANIZATION "Santa Fe" [20,28); ORGANIZATION "Newmont" [68,75); ORGANIZATION "Santa Fe" [92,100)
- **Python q8_0/q6_K public:** ORGANIZATION "Newmont" [0,7); ORGANIZATION "Santa Fe" [20,28); ORGANIZATION "Newmont" [68,75); ORGANIZATION "Santa Fe" [92,100)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 2, 2); ggml TP/FP/FN=(3, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| each (context) | [87,91) | 0 | O 0.999951; B-MISC 0.000011 | O 0.999952; B-MISC 0.000011 | O 0.999951; B-MISC 0.000011 |
| Santa | [92,97) | 0 | B-ORG 0.877179; B-LOC 0.119493 | B-ORG 0.832813; B-LOC 0.163354 | B-ORG 0.807336; B-LOC 0.188589 |
| Fe | [98,100) | 0 | I-ORG 0.708933; I-LOC 0.287473 | I-ORG 0.658979; I-LOC 0.337255 | I-ORG 0.628479; I-LOC 0.367672 |
| shares (context) | [101,107) | 0 | O 0.999930; I-ORG 0.000023 | O 0.999930; I-ORG 0.000023 | O 0.999928; I-ORG 0.000024 |

<a id="case-100"></a>
### 100. conll2003/en/1174 — (a)

In Friday New York Stock Exchange trade , Newmonth was off 1/2 to 46-5/8 while Santa Fe added 1/4 to 15-1/8 .

- **Gold:** ORGANIZATION "New York Stock Exchange" [10,33); ORGANIZATION "Newmonth" [42,50); ORGANIZATION "Santa Fe" [79,87)
- **OpenVINO:** ORGANIZATION "New York Stock Exchange" [10,33); ORGANIZATION "Santa Fe" [79,87)
- **ggml:** ORGANIZATION "New York Stock Exchange" [10,33); ORGANIZATION "Newmonth" [42,50); ORGANIZATION "Santa Fe" [79,87)
- **fp32 public:** ORGANIZATION "New York Stock Exchange" [10,33); ORGANIZATION "Newmonth" [42,50); ORGANIZATION "Santa Fe" [79,87)
- **Python q8_0/q6_K public:** ORGANIZATION "New York Stock Exchange" [10,33); ORGANIZATION "Newmonth" [42,50); ORGANIZATION "Santa Fe" [79,87)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(2, 0, 1); ggml TP/FP/FN=(3, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [40,41) | 0 | O 0.999952; I-ORG 0.000012 | O 0.999952; I-ORG 0.000012 | O 0.999951; I-ORG 0.000012 |
| New | [42,45) | 0 | B-ORG 0.738478; B-LOC 0.253600 | B-ORG 0.738860; B-LOC 0.253284 | B-ORG 0.759711; B-LOC 0.233076 |
| ##mont | [45,49) | 0 | B-ORG 0.820031; B-LOC 0.168901 | B-ORG 0.819300; B-LOC 0.169710 | B-ORG 0.830382; B-LOC 0.159331 |
| ##h | [49,50) | 0 | B-ORG 0.952967; B-LOC 0.040583 | B-ORG 0.953384; B-LOC 0.040143 | B-ORG 0.955539; B-LOC 0.038416 |
| was (context) | [51,54) | 0 | O 0.999953; B-MISC 0.000010 | O 0.999953; B-MISC 0.000010 | O 0.999953; B-MISC 0.000011 |

<a id="case-101"></a>
### 101. conll2003/en/1187 — (a)

Multinational commander going back to east Zaire .

- **Gold:** LOCATION "Zaire" [43,48)
- **OpenVINO:** LOCATION "Zaire" [43,48)
- **ggml:** MISC "Multinational" [0,13); LOCATION "Zaire" [43,48)
- **fp32 public:** MISC "Multinational" [0,13); LOCATION "Zaire" [43,48)
- **Python q8_0/q6_K public:** MISC "Multinational" [0,13); LOCATION "Zaire" [43,48)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(1, 0, 0); ggml TP/FP/FN=(1, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Multi | [0,5) | 0 | B-MISC 0.777491; O 0.206667 | B-MISC 0.781679; O 0.202347 | B-MISC 0.750107; O 0.233304 |
| ##national | [5,13) | 0 | O 0.858940; B-MISC 0.136413 | O 0.855179; B-MISC 0.140133 | O 0.888119; B-MISC 0.107808 |
| commander (context) | [14,23) | 0 | O 0.999939; B-MISC 0.000017 | O 0.999939; B-MISC 0.000017 | O 0.999939; B-MISC 0.000018 |

<a id="case-102"></a>
### 102. conll2003/en/1245 — (a)

Grelombe is from the Yakoma tribe to which most of the rebel soldiers belong .

- **Gold:** NAME "Grelombe" [0,8); MISC "Yakoma" [21,27)
- **OpenVINO:** LOCATION "Yakoma" [21,27)
- **ggml:** NAME "Grelombe" [0,8); LOCATION "Yakoma" [21,27)
- **fp32 public:** NAME "Grelombe" [0,8); LOCATION "Yakoma" [21,27)
- **Python q8_0/q6_K public:** NAME "Grelombe" [0,8); LOCATION "Yakoma" [21,27)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 2); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| G | [0,1) | 0 | B-PER 0.939571; B-LOC 0.054340 | B-PER 0.946142; B-LOC 0.048187 | B-PER 0.937227; B-LOC 0.056864 |
| ##rel | [1,4) | 0 | B-PER 0.944295; B-LOC 0.048169 | B-PER 0.950360; B-LOC 0.042627 | B-PER 0.946002; B-LOC 0.047019 |
| ##omb | [4,7) | 0 | B-PER 0.968067; B-LOC 0.022214 | B-PER 0.970462; B-LOC 0.020331 | B-PER 0.969218; B-LOC 0.021652 |
| ##e | [7,8) | 0 | B-PER 0.978901; B-LOC 0.016989 | B-PER 0.981410; B-LOC 0.014779 | B-PER 0.979293; B-LOC 0.016909 |
| is (context) | [9,11) | 0 | O 0.999908; B-MISC 0.000024 | O 0.999908; B-MISC 0.000024 | O 0.999909; B-MISC 0.000024 |

<a id="case-103"></a>
### 103. conll2003/en/1254 — (a)

The Franco-African summit decided to send a mission Bangui to seek ways of containing the mutiny and a threat of civil war .

- **Gold:** MISC "Franco-African" [4,18); LOCATION "Bangui" [52,58)
- **OpenVINO:** MISC "Franco-African" [4,18)
- **ggml:** MISC "Franco-African" [4,18); LOCATION "Bangui" [52,58)
- **fp32 public:** MISC "Franco-African" [4,18); LOCATION "Bangui" [52,58)
- **Python q8_0/q6_K public:** MISC "Franco-African" [4,18); LOCATION "Bangui" [52,58)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(2, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| mission (context) | [44,51) | 0 | O 0.999878; B-MISC 0.000045 | O 0.999877; B-MISC 0.000045 | O 0.999880; B-MISC 0.000044 |
| Bang | [52,56) | 0 | B-LOC 0.795740; B-ORG 0.105212 | B-LOC 0.795728; B-ORG 0.102433 | B-LOC 0.796014; B-ORG 0.097772 |
| ##ui | [56,58) | 0 | B-LOC 0.740453; B-ORG 0.153508 | B-LOC 0.745870; B-ORG 0.147367 | B-LOC 0.752195; B-ORG 0.140168 |
| to (context) | [59,61) | 0 | O 0.999878; I-ORG 0.000028 | O 0.999874; I-ORG 0.000029 | O 0.999858; I-ORG 0.000032 |

<a id="case-104"></a>
### 104. conll2003/en/1255 — (a)

Chirac said Burkina Faso President Blaise Compaore would visit Bangui " in the coming hours " with the heads of state of Gabon , Mali and Chad to try and establish dialogue between authorities and rebels .

- **Gold:** NAME "Chirac" [0,6); LOCATION "Burkina Faso" [12,24); NAME "Blaise Compaore" [35,50); LOCATION "Bangui" [63,69); LOCATION "Gabon" [121,126); LOCATION "Mali" [129,133); LOCATION "Chad" [138,142)
- **OpenVINO:** NAME "Chirac" [0,6); LOCATION "Burkina Faso" [12,24); NAME "Blaise Compaore" [35,50); LOCATION "Gabon" [121,126); LOCATION "Mali" [129,133); LOCATION "Chad" [138,142)
- **ggml:** NAME "Chirac" [0,6); LOCATION "Burkina Faso" [12,24); NAME "Blaise Compaore" [35,50); NAME "Bangui" [63,69); LOCATION "Gabon" [121,126); LOCATION "Mali" [129,133); LOCATION "Chad" [138,142)
- **fp32 public:** NAME "Chirac" [0,6); LOCATION "Burkina Faso" [12,24); NAME "Blaise Compaore" [35,50); NAME "Bangui" [63,69); LOCATION "Gabon" [121,126); LOCATION "Mali" [129,133); LOCATION "Chad" [138,142)
- **Python q8_0/q6_K public:** NAME "Chirac" [0,6); LOCATION "Burkina Faso" [12,24); NAME "Blaise Compaore" [35,50); NAME "Bangui" [63,69); LOCATION "Gabon" [121,126); LOCATION "Mali" [129,133); LOCATION "Chad" [138,142)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(6, 0, 1); ggml TP/FP/FN=(6, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| visit (context) | [57,62) | 0 | O 0.999937; B-PER 0.000019 | O 0.999937; B-PER 0.000019 | O 0.999938; B-PER 0.000019 |
| Bang | [63,67) | 0 | B-LOC 0.574885; B-PER 0.414438 | B-LOC 0.572107; B-PER 0.417102 | B-LOC 0.605043; B-PER 0.384409 |
| ##ui | [67,69) | 0 | B-PER 0.757826; B-LOC 0.236036 | B-PER 0.754223; B-LOC 0.239586 | B-PER 0.726500; B-LOC 0.267076 |
| " (context) | [70,71) | 0 | O 0.999965; B-MISC 0.000006 | O 0.999965; B-MISC 0.000006 | O 0.999965; B-MISC 0.000006 |

<a id="case-105"></a>
### 105. conll2003/en/1259 — (a)

Church-led meadiation attempts hit deadlock over rebel demands for his departure .

- **Gold:** ∅
- **OpenVINO:** ∅
- **ggml:** MISC "Church-led" [0,10)
- **fp32 public:** MISC "Church-led" [0,10)
- **Python q8_0/q6_K public:** MISC "Church-led" [0,10)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(0, 0, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Church | [0,6) | 0 | B-MISC 0.868725; O 0.118670 | B-MISC 0.864661; O 0.122495 | B-MISC 0.860839; O 0.126074 |
| - | [6,7) | 0 | B-MISC 0.687216; O 0.302839 | B-MISC 0.687740; O 0.302260 | B-MISC 0.681121; O 0.308768 |
| led | [7,10) | 0 | B-MISC 0.810279; O 0.177522 | B-MISC 0.808387; O 0.179284 | B-MISC 0.811559; O 0.175730 |
| me (context) | [11,13) | 0 | O 0.999964; B-PER 0.000007 | O 0.999964; B-PER 0.000007 | O 0.999964; B-PER 0.000007 |

<a id="case-106"></a>
### 106. conll2003/en/1297 — (a)

A meeting with the Pope is also planned , " Dariusz Rosati told a news conference .

- **Gold:** NAME "Dariusz Rosati" [44,58)
- **OpenVINO:** NAME "Dariusz Rosati" [44,58)
- **ggml:** NAME "Pope" [19,23); NAME "Dariusz Rosati" [44,58)
- **fp32 public:** NAME "Pope" [19,23); NAME "Dariusz Rosati" [44,58)
- **Python q8_0/q6_K public:** NAME "Pope" [19,23); NAME "Dariusz Rosati" [44,58)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(1, 0, 0); ggml TP/FP/FN=(1, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [15,18) | 0 | O 0.999956; B-PER 0.000011 | O 0.999957; B-PER 0.000011 | O 0.999956; B-PER 0.000011 |
| Pope | [19,23) | 0 | B-PER 0.832581; B-MISC 0.118703 | B-PER 0.836908; B-MISC 0.114169 | B-PER 0.829439; B-MISC 0.120768 |
| is (context) | [24,26) | 0 | O 0.999967; I-MISC 0.000006 | O 0.999967; I-MISC 0.000006 | O 0.999967; I-MISC 0.000006 |

<a id="case-107"></a>
### 107. conll2003/en/1309 — (a)

The official Itar-Tass news agency quoted Livshits as telling parliamentary deputies that RAO Norilsky Nikel 0#NKEL.RUO had to pay its tax arrears and that bankruptcy procedures applied to the metals group .

- **Gold:** ORGANIZATION "Itar-Tass" [13,22); NAME "Livshits" [42,50); ORGANIZATION "RAO Norilsky Nikel" [90,108)
- **OpenVINO:** ORGANIZATION "Itar-Tass" [13,22); NAME "Livshits" [42,50); ORGANIZATION "RAO Norilsky Nikel" [90,108); ORGANIZATION "RUO" [116,119)
- **ggml:** ORGANIZATION "Itar-Tass" [13,22); NAME "Livshits" [42,50); ORGANIZATION "RAO Norilsky Nikel" [90,108); ORGANIZATION "NKEL" [111,115); ORGANIZATION "RUO" [116,119)
- **fp32 public:** ORGANIZATION "Itar-Tass" [13,22); NAME "Livshits" [42,50); ORGANIZATION "RAO Norilsky Nikel" [90,108); ORGANIZATION "NKEL" [111,115); ORGANIZATION "RUO" [116,119)
- **Python q8_0/q6_K public:** ORGANIZATION "Itar-Tass" [13,22); NAME "Livshits" [42,50); ORGANIZATION "RAO Norilsky Nikel" [90,108); ORGANIZATION "NKEL" [111,115); ORGANIZATION "RUO" [116,119)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(3, 1, 0); ggml TP/FP/FN=(3, 2, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| # (context) | [110,111) | 0 | O 0.994213; B-ORG 0.002949 | O 0.994020; B-ORG 0.003093 | O 0.993607; B-ORG 0.003338 |
| N | [111,112) | 0 | B-ORG 0.788194; O 0.189833 | B-ORG 0.800083; O 0.178866 | B-ORG 0.820389; O 0.159492 |
| ##KE | [112,114) | 0 | O 0.720490; B-ORG 0.242962 | O 0.703316; B-ORG 0.259581 | O 0.685066; B-ORG 0.276449 |
| ##L | [114,115) | 0 | B-ORG 0.805960; O 0.167259 | B-ORG 0.828415; O 0.146837 | B-ORG 0.844168; O 0.132615 |
| . (context) | [115,116) | 0 | O 0.993974; I-ORG 0.003231 | O 0.992637; I-ORG 0.004128 | O 0.992253; I-ORG 0.004322 |

<a id="case-108"></a>
### 108. conll2003/en/1324 — (a)

But the changes have yet to improve significantly Norilsk 's situation .

- **Gold:** ORGANIZATION "Norilsk" [50,57)
- **OpenVINO:** ORGANIZATION "Norilsk" [50,57)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(1, 0, 0); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| significantly (context) | [36,49) | 0 | O 0.999947; B-PER 0.000012 | O 0.999946; B-PER 0.000012 | O 0.999945; B-PER 0.000012 |
| Nor | [50,53) | 0 | B-ORG 0.721439; B-PER 0.275899 | B-ORG 0.750154; B-PER 0.247281 | B-ORG 0.697236; B-PER 0.300102 |
| ##ils | [53,56) | 0 | B-ORG 0.701595; B-PER 0.294864 | B-ORG 0.730811; B-PER 0.265798 | B-ORG 0.690765; B-PER 0.305775 |
| ##k | [56,57) | 0 | B-ORG 0.513875; B-PER 0.483844 | B-ORG 0.539207; B-PER 0.458524 | B-PER 0.506908; B-ORG 0.490798 |
| ' (context) | [58,59) | 0 | O 0.999698; I-ORG 0.000228 | O 0.999684; I-ORG 0.000241 | O 0.999714; I-ORG 0.000213 |

<a id="case-109"></a>
### 109. conll2003/en/1355 — (a)

Surgeon Renat Akchurin who led the operation , told Itar-Tass news agency Yeltsin was working up to four hours a day at his residence .

- **Gold:** NAME "Renat Akchurin" [8,22); ORGANIZATION "Itar-Tass" [52,61); NAME "Yeltsin" [74,81)
- **OpenVINO:** NAME "Renat Akchurin" [8,22); ORGANIZATION "Itar-Tass" [52,61); ORGANIZATION "Yeltsin" [74,81)
- **ggml:** NAME "Renat Akchurin" [8,22); ORGANIZATION "Itar-Tass" [52,61); NAME "Yeltsin" [74,81)
- **fp32 public:** NAME "Renat Akchurin" [8,22); ORGANIZATION "Itar-Tass" [52,61); NAME "Yeltsin" [74,81)
- **Python q8_0/q6_K public:** NAME "Renat Akchurin" [8,22); ORGANIZATION "Itar-Tass" [52,61); NAME "Yeltsin" [74,81)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(2, 1, 1); ggml TP/FP/FN=(3, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| agency (context) | [67,73) | 0 | O 0.999764; I-ORG 0.000147 | O 0.999765; I-ORG 0.000147 | O 0.999774; I-ORG 0.000139 |
| Ye | [74,76) | 0 | B-ORG 0.505912; B-PER 0.488023 | B-ORG 0.512658; B-PER 0.481335 | B-ORG 0.544583; B-PER 0.449257 |
| ##lts | [76,79) | 0 | B-PER 0.977084; B-ORG 0.020657 | B-PER 0.975131; B-ORG 0.022566 | B-PER 0.978552; B-ORG 0.019288 |
| ##in | [79,81) | 0 | B-PER 0.997800; B-ORG 0.001394 | B-PER 0.997956; B-ORG 0.001266 | B-PER 0.998028; B-ORG 0.001192 |
| was (context) | [82,85) | 0 | O 0.999969; B-PER 0.000006 | O 0.999969; B-PER 0.000006 | O 0.999969; B-PER 0.000006 |

<a id="case-110"></a>
### 110. conll2003/en/1360 — (a)

Gaulieder , formerly a member of Prime Minister Vladimir Meciar 's ruling Movement for a Democratic Slovakia , was stripped of his parliamentary mandate on Wednesday after leaving the party last month in protest over what he said was a lack of democracy in the country .

- **Gold:** NAME "Gaulieder" [0,9); NAME "Vladimir Meciar" [48,63); ORGANIZATION "Movement for a Democratic Slovakia" [74,108)
- **OpenVINO:** NAME "Gaulieder" [0,9); NAME "Vladimir Meciar" [48,63); ORGANIZATION "Movement for a" [74,88)
- **ggml:** NAME "Gaulieder" [0,9); NAME "Vladimir Meciar" [48,63); ORGANIZATION "Movement for a Democratic Slovakia" [74,108)
- **fp32 public:** NAME "Gaulieder" [0,9); NAME "Vladimir Meciar" [48,63); ORGANIZATION "Movement for a Democratic Slovakia" [74,108)
- **Python q8_0/q6_K public:** NAME "Gaulieder" [0,9); NAME "Vladimir Meciar" [48,63); ORGANIZATION "Movement for a Democratic Slovakia" [74,108)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(2, 1, 1); ggml TP/FP/FN=(3, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ruling (context) | [67,73) | 0 | O 0.999851; I-ORG 0.000047 | O 0.999850; I-ORG 0.000048 | O 0.999846; I-ORG 0.000050 |
| Movement | [74,82) | 0 | B-ORG 0.998590; O 0.000499 | B-ORG 0.998568; O 0.000510 | B-ORG 0.998508; O 0.000526 |
| for | [83,86) | 0 | I-ORG 0.950113; B-ORG 0.040582 | I-ORG 0.951267; B-ORG 0.039447 | I-ORG 0.951181; B-ORG 0.039690 |
| a | [87,88) | 0 | I-ORG 0.978615; O 0.010748 | I-ORG 0.978439; O 0.010895 | I-ORG 0.979111; O 0.010728 |
| Democratic | [89,99) | 0 | I-ORG 0.864228; I-MISC 0.059947 | I-ORG 0.864373; I-MISC 0.061122 | I-ORG 0.870458; I-MISC 0.056038 |
| Slovakia | [100,108) | 0 | I-ORG 0.858667; I-LOC 0.099392 | I-ORG 0.866978; I-LOC 0.091280 | I-ORG 0.863783; I-LOC 0.095979 |
| , (context) | [109,110) | 0 | O 0.999969; B-PER 0.000006 | O 0.999969; B-PER 0.000006 | O 0.999969; B-PER 0.000006 |

<a id="case-111"></a>
### 111. conll2003/en/1383 — (a)

Mexico stocks off lows but still hit by Greenspan .

- **Gold:** LOCATION "Mexico" [0,6); NAME "Greenspan" [40,49)
- **OpenVINO:** LOCATION "Mexico" [0,6)
- **ggml:** LOCATION "Mexico" [0,6); ORGANIZATION "Greenspan" [40,49)
- **fp32 public:** LOCATION "Mexico" [0,6); ORGANIZATION "Greenspan" [40,49)
- **Python q8_0/q6_K public:** LOCATION "Mexico" [0,6); ORGANIZATION "Greenspan" [40,49)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| by (context) | [37,39) | 0 | O 0.999965; B-PER 0.000007 | O 0.999965; B-PER 0.000007 | O 0.999965; B-PER 0.000007 |
| Greens | [40,46) | 0 | B-ORG 0.814324; B-LOC 0.151300 | B-ORG 0.785115; B-LOC 0.179048 | B-ORG 0.766217; B-LOC 0.194945 |
| ##pan | [46,49) | 0 | B-ORG 0.884507; B-LOC 0.061727 | B-ORG 0.871913; B-LOC 0.071762 | B-ORG 0.865866; B-LOC 0.073646 |
| . (context) | [50,51) | 0 | O 0.999877; I-ORG 0.000028 | O 0.999878; I-ORG 0.000029 | O 0.999878; I-ORG 0.000028 |

<a id="case-112"></a>
### 112. conll2003/en/1387 — (a)

Then once we saw the Dow ( Jones industrial average ) was not about to crash , some buyers stepped in , " said a trader , referring to Federal Reserve Chairman Alan Greenspan , whose comments that assets were " irrationally exhuberant " upset financial markets worldwide .

- **Gold:** MISC "Dow" [21,24); MISC "Jones" [27,32); ORGANIZATION "Federal Reserve" [135,150); NAME "Alan Greenspan" [160,174)
- **OpenVINO:** MISC "Dow" [21,24); MISC "Jones" [27,32); ORGANIZATION "Federal Reserve" [135,150); NAME "Alan Greenspan" [160,174)
- **ggml:** MISC "Jones" [27,32); ORGANIZATION "Federal Reserve" [135,150); NAME "Alan Greenspan" [160,174)
- **fp32 public:** MISC "Jones" [27,32); ORGANIZATION "Federal Reserve" [135,150); NAME "Alan Greenspan" [160,174)
- **Python q8_0/q6_K public:** MISC "Jones" [27,32); ORGANIZATION "Federal Reserve" [135,150); NAME "Alan Greenspan" [160,174)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(4, 0, 0); ggml TP/FP/FN=(3, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [17,20) | 0 | O 0.999941; B-MISC 0.000021 | O 0.999941; B-MISC 0.000021 | O 0.999941; B-MISC 0.000020 |
| Dow | [21,24) | 0 | B-MISC 0.996960; B-ORG 0.001871 | B-MISC 0.997046; B-ORG 0.001834 | B-MISC 0.996963; B-ORG 0.001926 |
| ( (context) | [25,26) | 0 | I-MISC 0.365140; O 0.315278 | I-MISC 0.380335; B-MISC 0.295527 | I-MISC 0.365156; O 0.304426 |

<a id="case-113"></a>
### 113. conll2003/en/1390 — (a)

Mexican stocks were also hurt by U.S. long bond rates which had begun to rise before Greenspan 's comments and were inflated by employment data released before trade began in Mexico .

- **Gold:** MISC "Mexican" [0,7); LOCATION "U.S." [33,37); NAME "Greenspan" [85,94); LOCATION "Mexico" [175,181)
- **OpenVINO:** MISC "Mexican" [0,7); LOCATION "U.S." [33,37); LOCATION "Mexico" [175,181)
- **ggml:** MISC "Mexican" [0,7); LOCATION "U.S." [33,37); ORGANIZATION "Greenspan" [85,94); LOCATION "Mexico" [175,181)
- **fp32 public:** MISC "Mexican" [0,7); LOCATION "U.S." [33,37); ORGANIZATION "Greenspan" [85,94); LOCATION "Mexico" [175,181)
- **Python q8_0/q6_K public:** MISC "Mexican" [0,7); LOCATION "U.S." [33,37); ORGANIZATION "Greenspan" [85,94); LOCATION "Mexico" [175,181)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(3, 0, 1); ggml TP/FP/FN=(3, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| before (context) | [78,84) | 0 | O 0.999966; B-PER 0.000008 | O 0.999966; B-PER 0.000008 | O 0.999966; B-PER 0.000008 |
| Greens | [85,91) | 0 | B-ORG 0.856618; B-PER 0.139469 | B-ORG 0.865824; B-PER 0.130312 | B-ORG 0.861384; B-PER 0.134688 |
| ##pan | [91,94) | 0 | B-PER 0.611399; B-ORG 0.385674 | B-PER 0.606905; B-ORG 0.390158 | B-PER 0.642892; B-ORG 0.354144 |
| ' (context) | [95,96) | 0 | O 0.999956; I-ORG 0.000015 | O 0.999955; I-ORG 0.000016 | O 0.999956; I-ORG 0.000015 |

<a id="case-114"></a>
### 114. conll2003/en/1433 — (a)

Maize ( Flint ) 113 114 113.7 112

- **Gold:** ∅
- **OpenVINO:** LOCATION "Flint" [8,13)
- **ggml:** NAME "Maize" [0,5); LOCATION "Flint" [8,13)
- **fp32 public:** NAME "Maize" [0,5); LOCATION "Flint" [8,13)
- **Python q8_0/q6_K public:** NAME "Maize" [0,5); LOCATION "Flint" [8,13)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 2, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Mai | [0,3) | 0 | B-PER 0.849640; O 0.110996 | B-PER 0.860659; O 0.100826 | B-PER 0.854551; O 0.107487 |
| ##ze | [3,5) | 0 | B-PER 0.891811; O 0.049461 | B-PER 0.898448; O 0.045406 | B-PER 0.900058; O 0.046761 |
| ( (context) | [6,7) | 0 | O 0.981948; I-ORG 0.010126 | O 0.981048; I-ORG 0.010575 | O 0.980798; I-ORG 0.010560 |

<a id="case-115"></a>
### 115. conll2003/en/1438 — (a)

Sunseeds 219 216 220 216

- **Gold:** ∅
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "Sunseeds" [0,8)
- **fp32 public:** ORGANIZATION "Sunseeds" [0,8)
- **Python q8_0/q6_K public:** ORGANIZATION "Sunseeds" [0,8)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(0, 0, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Suns | [0,4) | 0 | B-ORG 0.482649; O 0.477638 | B-ORG 0.705662; O 0.262243 | B-ORG 0.753909; O 0.215016 |
| ##eed | [4,7) | 0 | B-ORG 0.859466; O 0.107146 | B-ORG 0.937047; O 0.042911 | B-ORG 0.949892; O 0.031419 |
| ##s | [7,8) | 0 | B-ORG 0.948536; O 0.045166 | B-ORG 0.978723; O 0.017435 | B-ORG 0.982980; O 0.013198 |
| 219 (context) | [9,12) | 0 | O 0.999945; I-MISC 0.000011 | O 0.999944; I-MISC 0.000011 | O 0.999943; I-MISC 0.000011 |

<a id="case-116"></a>
### 116. conll2003/en/1487 — (b)

Alatas said on Tuesday that on his way back from Oslo , Belo would visit the Vatican to see the Pope , and would also meet German Chancellor Helmut Kohl in Bonn .

- **Gold:** NAME "Alatas" [0,6); LOCATION "Oslo" [49,53); NAME "Belo" [56,60); LOCATION "Vatican" [77,84); MISC "German" [123,129); NAME "Helmut Kohl" [141,152); LOCATION "Bonn" [156,160)
- **OpenVINO:** NAME "Alatas" [0,6); LOCATION "Oslo" [49,53); NAME "Belo" [56,60); LOCATION "Vatican" [77,84); NAME "Pope" [96,100); MISC "German" [123,129); NAME "Helmut Kohl" [141,152); LOCATION "Bonn" [156,160)
- **ggml:** NAME "Alatas" [0,6); LOCATION "Oslo" [49,53); NAME "Belo" [56,60); LOCATION "Vatican" [77,84); MISC "German" [123,129); NAME "Helmut Kohl" [141,152); LOCATION "Bonn" [156,160)
- **fp32 public:** NAME "Alatas" [0,6); LOCATION "Oslo" [49,53); NAME "Belo" [56,60); LOCATION "Vatican" [77,84); NAME "Pope" [96,100); MISC "German" [123,129); NAME "Helmut Kohl" [141,152); LOCATION "Bonn" [156,160)
- **Python q8_0/q6_K public:** NAME "Alatas" [0,6); LOCATION "Oslo" [49,53); NAME "Belo" [56,60); LOCATION "Vatican" [77,84); NAME "Pope" [96,100); MISC "German" [123,129); NAME "Helmut Kohl" [141,152); LOCATION "Bonn" [156,160)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(7, 1, 0); ggml TP/FP/FN=(7, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [92,95) | 0 | O 0.999944; B-PER 0.000015 | O 0.999944; B-PER 0.000015 | O 0.999945; B-PER 0.000015 |
| Pope | [96,100) | 0 | B-PER 0.712697; B-MISC 0.223985 | B-PER 0.715867; B-MISC 0.222013 | B-PER 0.693806; B-MISC 0.241848 |
| , (context) | [101,102) | 0 | O 0.999948; B-PER 0.000011 | O 0.999948; B-PER 0.000011 | O 0.999948; B-PER 0.000011 |

<a id="case-117"></a>
### 117. conll2003/en/1498 — (a)

Burmese troops and riot police moved in to disperse a student street protest at a suburban road junction near the Ranyon ( Rangoon ) University early on Saturday , witnesses said .

- **Gold:** MISC "Burmese" [0,7); ORGANIZATION "Ranyon ( Rangoon ) University" [114,143)
- **OpenVINO:** MISC "Burmese" [0,7); LOCATION "Ranyon" [114,120); ORGANIZATION "Rangoon" [123,130)
- **ggml:** MISC "Burmese" [0,7); ORGANIZATION "Ranyon" [114,120); ORGANIZATION "Rangoon" [123,130)
- **fp32 public:** MISC "Burmese" [0,7); ORGANIZATION "Ranyon" [114,120); ORGANIZATION "Rangoon" [123,130)
- **Python q8_0/q6_K public:** MISC "Burmese" [0,7); ORGANIZATION "Ranyon" [114,120); ORGANIZATION "Rangoon" [123,130)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 2, 1); ggml TP/FP/FN=(1, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [110,113) | 0 | O 0.999889; I-ORG 0.000037 | O 0.999888; I-ORG 0.000037 | O 0.999888; I-ORG 0.000036 |
| Ra | [114,116) | 0 | B-LOC 0.876462; B-ORG 0.117983 | B-LOC 0.889164; B-ORG 0.105483 | B-LOC 0.855134; B-ORG 0.138898 |
| ##ny | [116,118) | 0 | B-LOC 0.697418; B-ORG 0.294665 | B-LOC 0.713964; B-ORG 0.278221 | B-LOC 0.708440; B-ORG 0.283711 |
| ##on | [118,120) | 0 | B-ORG 0.936123; B-LOC 0.058667 | B-ORG 0.932569; B-LOC 0.062076 | B-ORG 0.938034; B-LOC 0.056832 |
| ( (context) | [121,122) | 0 | O 0.987806; I-ORG 0.007554 | O 0.987096; I-ORG 0.007917 | O 0.989087; I-ORG 0.006673 |

<a id="case-118"></a>
### 118. conll2003/en/1502 — (a)

The protesting students , mostly from Rangoon University , were demanding the right to organise independent unions on campuses and the release of about 80 student leaders currently in jail .

- **Gold:** ORGANIZATION "Rangoon University" [38,56)
- **OpenVINO:** LOCATION "Rangoon" [38,45)
- **ggml:** ORGANIZATION "Rangoon University" [38,56)
- **fp32 public:** ORGANIZATION "Rangoon University" [38,56)
- **Python q8_0/q6_K public:** LOCATION "Rangoon" [38,45)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| from (context) | [33,37) | 0 | O 0.999936; I-ORG 0.000015 | O 0.999936; I-ORG 0.000015 | O 0.999936; I-ORG 0.000015 |
| Ra | [38,40) | 0 | B-LOC 0.827230; B-ORG 0.164581 | B-LOC 0.846960; B-ORG 0.145224 | B-LOC 0.871104; B-ORG 0.121708 |
| ##ngo | [40,43) | 0 | B-ORG 0.524820; B-LOC 0.463906 | B-ORG 0.499460; B-LOC 0.489225 | B-LOC 0.546363; B-ORG 0.442764 |
| ##on | [43,45) | 0 | B-ORG 0.952657; B-LOC 0.043473 | B-ORG 0.949269; B-LOC 0.046746 | B-ORG 0.941722; B-LOC 0.054059 |
| University | [46,56) | 0 | I-ORG 0.848102; O 0.109643 | I-ORG 0.839408; O 0.115910 | I-ORG 0.831797; O 0.119257 |
| , (context) | [57,58) | 0 | O 0.999966; I-ORG 0.000007 | O 0.999966; I-ORG 0.000007 | O 0.999966; I-ORG 0.000007 |

<a id="case-119"></a>
### 119. conll2003/en/1571 — (a)

" It shows that Sakakibara is not for a stronger dollar either , " said Sumitomo 's Note .

- **Gold:** NAME "Sakakibara" [16,26); ORGANIZATION "Sumitomo" [72,80); NAME "Note" [84,88)
- **OpenVINO:** LOCATION "Sakakibara" [16,26); NAME "Sumitomo" [72,80)
- **ggml:** NAME "Sumitomo" [72,80)
- **fp32 public:** NAME "Sumitomo" [72,80)
- **Python q8_0/q6_K public:** NAME "Sumitomo" [72,80)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 3); ggml TP/FP/FN=(0, 1, 3).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| that (context) | [11,15) | 0 | O 0.999965; B-PER 0.000010 | O 0.999965; B-PER 0.000010 | O 0.999965; B-PER 0.000010 |
| Sa | [16,18) | 0 | B-MISC 0.543807; B-LOC 0.403981 | B-MISC 0.532517; B-LOC 0.412143 | B-MISC 0.545463; B-LOC 0.396790 |
| ##ka | [18,20) | 0 | B-MISC 0.678526; B-LOC 0.282447 | B-MISC 0.665542; B-LOC 0.292864 | B-MISC 0.684797; B-LOC 0.273534 |
| ##ki | [20,22) | 0 | B-MISC 0.542336; B-LOC 0.407185 | B-MISC 0.529795; B-LOC 0.416349 | B-MISC 0.550361; B-LOC 0.395996 |
| ##bara | [22,26) | 0 | B-MISC 0.630626; B-LOC 0.316360 | B-MISC 0.618958; B-LOC 0.324234 | B-MISC 0.633289; B-LOC 0.309382 |
| is (context) | [27,29) | 0 | O 0.999958; I-MISC 0.000014 | O 0.999958; I-MISC 0.000014 | O 0.999958; I-MISC 0.000014 |

<a id="case-120"></a>
### 120. conll2003/en/1572 — (a)

Takao Sakoh , first vice president at Union Bank of Switzerland in Tokyo , said : " Maybe a dollar at 104.50 yen is not acceptable ( to Sakakibara ) , but it may be okay at the current level , at the lower end of 112 yen . "

- **Gold:** NAME "Takao Sakoh" [0,11); ORGANIZATION "Union Bank of Switzerland" [38,63); LOCATION "Tokyo" [67,72); NAME "Sakakibara" [136,146)
- **OpenVINO:** NAME "Takao Sakoh" [0,11); ORGANIZATION "Union Bank of Switzerland" [38,63); LOCATION "Tokyo" [67,72); NAME "Sakakibara" [136,146)
- **ggml:** NAME "Takao Sakoh" [0,11); ORGANIZATION "Union Bank of Switzerland" [38,63); LOCATION "Tokyo" [67,72); LOCATION "Sakakibara" [136,146)
- **fp32 public:** NAME "Takao Sakoh" [0,11); ORGANIZATION "Union Bank of Switzerland" [38,63); LOCATION "Tokyo" [67,72); LOCATION "Sakakibara" [136,146)
- **Python q8_0/q6_K public:** NAME "Takao Sakoh" [0,11); ORGANIZATION "Union Bank of Switzerland" [38,63); LOCATION "Tokyo" [67,72); LOCATION "Sakakibara" [136,146)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(4, 0, 0); ggml TP/FP/FN=(3, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| to (context) | [133,135) | 0 | O 0.999914; B-LOC 0.000026 | O 0.999919; B-LOC 0.000023 | O 0.999919; B-LOC 0.000023 |
| Sa | [136,138) | 0 | B-LOC 0.938180; B-PER 0.047803 | B-LOC 0.919928; B-PER 0.064287 | B-LOC 0.927977; B-PER 0.057215 |
| ##ka | [138,140) | 0 | B-LOC 0.934175; B-PER 0.046941 | B-LOC 0.917388; B-PER 0.061986 | B-LOC 0.927575; B-PER 0.053499 |
| ##ki | [140,142) | 0 | B-LOC 0.839140; B-PER 0.136619 | B-LOC 0.800284; B-PER 0.173977 | B-LOC 0.822991; B-PER 0.152197 |
| ##bara | [142,146) | 0 | B-LOC 0.624259; B-PER 0.319683 | B-LOC 0.567760; B-PER 0.375789 | B-LOC 0.592406; B-PER 0.352864 |
| ) (context) | [147,148) | 0 | O 0.999957; B-MISC 0.000008 | O 0.999957; B-MISC 0.000008 | O 0.999958; B-MISC 0.000008 |

<a id="case-121"></a>
### 121. conll2003/en/1596 — (c)

Israel and Lahd have repeatedly demanded safety guarantees for the SLA -- a mixed Christian-Shi'ite Moslem force -- which the Jewish states regards as loyal allies .

- **Gold:** LOCATION "Israel" [0,6); NAME "Lahd" [11,15); ORGANIZATION "SLA" [67,70); MISC "Christian-Shi'ite" [82,99); MISC "Moslem" [100,106); MISC "Jewish" [126,132)
- **OpenVINO:** LOCATION "Israel" [0,6); MISC "Christian-Shi'ite Moslem" [82,106); MISC "Jewish" [126,132)
- **ggml:** LOCATION "Israel" [0,6); LOCATION "Lahd" [11,15); ORGANIZATION "SLA" [67,70); MISC "Christian-Shi'ite Moslem" [82,106); MISC "Jewish" [126,132)
- **fp32 public:** LOCATION "Israel" [0,6); ORGANIZATION "SLA" [67,70); MISC "Christian-Shi'ite Moslem" [82,106); MISC "Jewish" [126,132)
- **Python q8_0/q6_K public:** LOCATION "Israel" [0,6); ORGANIZATION "SLA" [67,70); MISC "Christian-Shi'ite Moslem" [82,106); MISC "Jewish" [126,132)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 1, 4); ggml TP/FP/FN=(3, 2, 3).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| and (context) | [7,10) | 0 | O 0.999876; I-ORG 0.000030 | O 0.999874; I-ORG 0.000030 | O 0.999870; I-LOC 0.000032 |
| La | [11,13) | 0 | B-ORG 0.626901; B-LOC 0.219622 | B-ORG 0.622057; B-LOC 0.222513 | B-ORG 0.578681; B-LOC 0.255238 |
| ##h | [13,14) | 0 | B-LOC 0.680520; B-ORG 0.191897 | B-LOC 0.678791; B-ORG 0.190755 | B-LOC 0.708299; B-ORG 0.167084 |
| ##d | [14,15) | 0 | B-ORG 0.461791; B-LOC 0.208191 | B-ORG 0.454645; B-LOC 0.217818 | B-ORG 0.425280; B-LOC 0.245819 |
| have (context) | [16,20) | 0 | O 0.999959; I-ORG 0.000007 | O 0.999959; I-ORG 0.000008 | O 0.999959; I-ORG 0.000007 |
| the (context) | [63,66) | 0 | O 0.999934; B-MISC 0.000020 | O 0.999934; B-MISC 0.000019 | O 0.999934; B-MISC 0.000019 |
| SL | [67,69) | 0 | B-ORG 0.931063; B-MISC 0.062099 | B-ORG 0.927064; B-MISC 0.065780 | B-ORG 0.932817; B-MISC 0.060082 |
| ##A | [69,70) | 0 | B-ORG 0.927247; B-MISC 0.066562 | B-ORG 0.922646; B-MISC 0.070872 | B-ORG 0.927946; B-MISC 0.065660 |
| - (context) | [71,72) | 0 | O 0.999767; B-MISC 0.000073 | O 0.999767; B-MISC 0.000071 | O 0.999764; B-MISC 0.000073 |

<a id="case-122"></a>
### 122. conll2003/en/1598 — (a)

But Lebanese political analysts have said that would be out of the question and Lebanese authorities pre-empted the issue by taking legal action against Lahd .

- **Gold:** MISC "Lebanese" [4,12); MISC "Lebanese" [80,88); NAME "Lahd" [153,157)
- **OpenVINO:** MISC "Lebanese" [4,12); MISC "Lebanese" [80,88); NAME "Lahd" [153,157)
- **ggml:** MISC "Lebanese" [4,12); MISC "Lebanese" [80,88)
- **fp32 public:** MISC "Lebanese" [4,12); MISC "Lebanese" [80,88)
- **Python q8_0/q6_K public:** MISC "Lebanese" [4,12); MISC "Lebanese" [80,88)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(3, 0, 0); ggml TP/FP/FN=(2, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| against (context) | [145,152) | 0 | O 0.999969; B-PER 0.000007 | O 0.999969; B-PER 0.000006 | O 0.999968; B-PER 0.000006 |
| La | [153,155) | 0 | B-PER 0.771882; B-ORG 0.193246 | B-PER 0.743480; B-ORG 0.221603 | B-PER 0.737339; B-ORG 0.226494 |
| ##h | [155,156) | 0 | B-PER 0.704228; B-ORG 0.240349 | B-PER 0.678769; B-ORG 0.265803 | B-PER 0.677987; B-ORG 0.264722 |
| ##d | [156,157) | 0 | B-PER 0.575849; B-ORG 0.386867 | B-PER 0.548742; B-ORG 0.414764 | B-PER 0.551040; B-ORG 0.412158 |
| . (context) | [158,159) | 0 | O 0.998499; I-ORG 0.000532 | O 0.998542; I-ORG 0.000522 | O 0.998340; I-ORG 0.000600 |

<a id="case-123"></a>
### 123. conll2003/en/1602 — (a)

Saqr , whose trial was concurrent with Lahd 's , was convicted of " contacting the Israeli enemy , passing information to Israel and undertaking hostile acts against Lebanon " .

- **Gold:** NAME "Saqr" [0,4); NAME "Lahd" [39,43); MISC "Israeli" [83,90); LOCATION "Israel" [122,128); LOCATION "Lebanon" [166,173)
- **OpenVINO:** NAME "Saqr" [0,4); NAME "Lahd" [39,43); NAME "s" [45,46); MISC "Israeli" [83,90); LOCATION "Israel" [122,128); LOCATION "Lebanon" [166,173)
- **ggml:** NAME "Saqr" [0,4); NAME "Lahd" [39,43); MISC "Israeli" [83,90); LOCATION "Israel" [122,128); LOCATION "Lebanon" [166,173)
- **fp32 public:** NAME "Saqr" [0,4); NAME "Lahd" [39,43); MISC "Israeli" [83,90); LOCATION "Israel" [122,128); LOCATION "Lebanon" [166,173)
- **Python q8_0/q6_K public:** NAME "Saqr" [0,4); NAME "Lahd" [39,43); MISC "Israeli" [83,90); LOCATION "Israel" [122,128); LOCATION "Lebanon" [166,173)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(5, 1, 0); ggml TP/FP/FN=(5, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ' (context) | [44,45) | 0 | O 0.985849; B-PER 0.012556 | O 0.981019; B-PER 0.017039 | O 0.978731; B-PER 0.019283 |
| s | [45,46) | 0 | O 0.858329; B-PER 0.132520 | O 0.830358; B-PER 0.159289 | O 0.847555; B-PER 0.143219 |
| , (context) | [47,48) | 0 | O 0.999966; B-PER 0.000008 | O 0.999966; B-PER 0.000008 | O 0.999966; B-PER 0.000008 |

<a id="case-124"></a>
### 124. conll2003/en/1627 — (a)

*1995 totals adjusted to reflect NASS revisions 1996 Totals are subject to revision Yearly totals may not add due to rounding .

- **Gold:** ORGANIZATION "NASS" [33,37)
- **OpenVINO:** ∅
- **ggml:** MISC "NASS" [33,37)
- **fp32 public:** MISC "NASS" [33,37)
- **Python q8_0/q6_K public:** MISC "NASS" [33,37)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| reflect (context) | [25,32) | 0 | O 0.999954; B-MISC 0.000010 | O 0.999954; B-MISC 0.000010 | O 0.999954; B-MISC 0.000010 |
| NAS | [33,36) | 0 | B-MISC 0.700555; B-ORG 0.207974 | B-MISC 0.702440; B-ORG 0.209397 | B-MISC 0.683376; B-ORG 0.224467 |
| ##S | [36,37) | 0 | B-MISC 0.820932; B-ORG 0.117928 | B-MISC 0.827995; B-ORG 0.116752 | B-MISC 0.814993; B-ORG 0.128078 |
| revision (context) | [38,46) | 0 | O 0.999736; I-MISC 0.000140 | O 0.999743; I-MISC 0.000135 | O 0.999743; I-MISC 0.000133 |

<a id="case-125"></a>
### 125. conll2003/en/1628 — (a)

Previous day estimated Steer and Heifer Cow and Bull

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Heifer Cow" [33,43); ORGANIZATION "Bull" [48,52)
- **ggml:** ORGANIZATION "Steer" [23,28); ORGANIZATION "Heifer Cow" [33,43); ORGANIZATION "Bull" [48,52)
- **fp32 public:** ORGANIZATION "Steer" [23,28); ORGANIZATION "Heifer Cow" [33,43); ORGANIZATION "Bull" [48,52)
- **Python q8_0/q6_K public:** ORGANIZATION "Steer" [23,28); ORGANIZATION "Heifer Cow" [33,43); ORGANIZATION "Bull" [48,52)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 0); ggml TP/FP/FN=(0, 3, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| estimated (context) | [13,22) | 0 | O 0.999838; I-ORG 0.000039 | O 0.999842; I-ORG 0.000039 | O 0.999841; I-ORG 0.000038 |
| St | [23,25) | 0 | B-ORG 0.667101; B-PER 0.324619 | B-ORG 0.659031; B-PER 0.332363 | B-ORG 0.690389; B-PER 0.301607 |
| ##eer | [25,28) | 0 | B-ORG 0.839682; B-PER 0.154881 | B-ORG 0.839676; B-PER 0.154765 | B-ORG 0.849192; B-PER 0.145440 |
| and (context) | [29,32) | 0 | O 0.994486; I-ORG 0.004514 | O 0.994857; I-ORG 0.004173 | O 0.994902; I-ORG 0.004144 |

<a id="case-126"></a>
### 126. conll2003/en/1634 — (a)

GENERAL OBLIGATION BONDS

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "GENERAL" [0,7)
- **ggml:** ORGANIZATION "GENERAL OBLIGATION" [0,18)
- **fp32 public:** ORGANIZATION "GENERAL OBLIGATION" [0,18)
- **Python q8_0/q6_K public:** ORGANIZATION "GENERAL OBLIGATION" [0,18)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| GE | [0,2) | 0 | B-MISC 0.495821; B-ORG 0.473725 | B-ORG 0.521977; B-MISC 0.444957 | B-ORG 0.524338; B-MISC 0.444099 |
| ##NE | [2,4) | 0 | B-MISC 0.722670; B-ORG 0.246073 | B-MISC 0.674665; B-ORG 0.288762 | B-MISC 0.662476; B-ORG 0.301882 |
| ##RA | [4,6) | 0 | B-MISC 0.842762; B-ORG 0.139779 | B-MISC 0.810363; B-ORG 0.168925 | B-MISC 0.803460; B-ORG 0.176005 |
| ##L | [6,7) | 0 | B-ORG 0.627888; B-MISC 0.349250 | B-ORG 0.675390; B-MISC 0.301004 | B-ORG 0.680259; B-MISC 0.296451 |
| O | [8,9) | 0 | I-ORG 0.793305; O 0.137119 | I-ORG 0.810524; O 0.129892 | I-ORG 0.822021; O 0.124129 |
| ##BL | [9,11) | 0 | I-ORG 0.875717; O 0.072257 | I-ORG 0.887805; O 0.067130 | I-ORG 0.898281; O 0.062761 |
| ##IG | [11,13) | 0 | I-ORG 0.786450; O 0.143678 | I-ORG 0.803300; O 0.135906 | I-ORG 0.824466; O 0.123339 |
| ##AT | [13,15) | 0 | I-ORG 0.544785; O 0.347249 | I-ORG 0.577706; O 0.325723 | I-ORG 0.600155; O 0.311162 |
| ##ION | [15,18) | 0 | O 0.714568; I-ORG 0.232579 | O 0.695382; I-ORG 0.254125 | O 0.681930; I-ORG 0.268502 |
| B (context) | [19,20) | 0 | O 0.990951; I-ORG 0.003709 | O 0.990312; I-ORG 0.004184 | O 0.989780; I-ORG 0.004450 |

<a id="case-127"></a>
### 127. conll2003/en/1637 — (a)

FSA INSURED

- **Gold:** ORGANIZATION "FSA" [0,3)
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "FSA" [0,3)
- **fp32 public:** ORGANIZATION "FSA" [0,3)
- **Python q8_0/q6_K public:** ORGANIZATION "FSA" [0,3)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| F | [0,1) | 0 | B-ORG 0.826759; O 0.167353 | B-ORG 0.775332; O 0.218014 | B-ORG 0.741368; O 0.251289 |
| ##SA | [1,3) | 0 | B-ORG 0.859998; O 0.135267 | B-ORG 0.818004; O 0.176668 | B-ORG 0.793127; O 0.201105 |
| IN (context) | [4,6) | 0 | O 0.980176; I-ORG 0.010162 | O 0.982721; I-ORG 0.008710 | O 0.983388; I-ORG 0.007995 |

<a id="case-128"></a>
### 128. conll2003/en/1686 — (a)

Steers - Select and Choice 2-4 no sales .

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Steers" [0,6); ORGANIZATION "Select" [9,15); ORGANIZATION "Choice" [20,26)
- **ggml:** ORGANIZATION "Steers" [0,6); ORGANIZATION "Select" [9,15)
- **fp32 public:** ORGANIZATION "Steers" [0,6); ORGANIZATION "Select" [9,15)
- **Python q8_0/q6_K public:** ORGANIZATION "Steers" [0,6); ORGANIZATION "Select" [9,15)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 3, 0); ggml TP/FP/FN=(0, 2, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| and (context) | [16,19) | 0 | O 0.705529; I-ORG 0.279590 | O 0.692341; I-ORG 0.292287 | O 0.686001; I-ORG 0.298066 |
| Choice | [20,26) | 0 | I-ORG 0.548248; B-ORG 0.328772 | I-ORG 0.582204; B-ORG 0.299544 | I-ORG 0.602606; B-ORG 0.273670 |
| 2 (context) | [27,28) | 0 | O 0.998795; I-MISC 0.000854 | O 0.998736; I-MISC 0.000898 | O 0.998589; I-MISC 0.001018 |

<a id="case-129"></a>
### 129. conll2003/en/1688 — (a)

Carcass Basis ( weight only ) Compared Thursdays Close - Slaughter steers and heifers not tested .

- **Gold:** ∅
- **OpenVINO:** ∅
- **ggml:** NAME "Carcass Basis" [0,13)
- **fp32 public:** NAME "Carcass Basis" [0,13)
- **Python q8_0/q6_K public:** NAME "Carcass Basis" [0,13)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(0, 0, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Car | [0,3) | 0 | B-PER 0.897695; B-MISC 0.052686 | B-PER 0.889424; B-MISC 0.057176 | B-PER 0.887139; B-MISC 0.060299 |
| ##cas | [3,6) | 0 | B-PER 0.859279; B-MISC 0.059448 | B-PER 0.854579; B-MISC 0.061069 | B-PER 0.856871; B-MISC 0.062559 |
| ##s | [6,7) | 0 | B-PER 0.899493; B-MISC 0.046283 | B-PER 0.895250; B-MISC 0.049231 | B-PER 0.896037; B-MISC 0.050342 |
| Ba | [8,10) | 0 | I-PER 0.714005; I-MISC 0.188882 | I-PER 0.693074; I-MISC 0.208072 | I-PER 0.665893; I-MISC 0.233186 |
| ##sis | [10,13) | 0 | I-PER 0.803675; I-MISC 0.139533 | I-PER 0.792673; I-MISC 0.150219 | I-PER 0.778804; I-MISC 0.162510 |
| ( (context) | [14,15) | 0 | O 0.999950; I-MISC 0.000013 | O 0.999950; I-MISC 0.000013 | O 0.999949; I-MISC 0.000013 |

<a id="case-130"></a>
### 130. conll2003/en/1689 — (a)

Steers - Select and Choice 2-4 no sales .

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Steers" [0,6); ORGANIZATION "Select" [9,15); ORGANIZATION "Choice" [20,26)
- **ggml:** ORGANIZATION "Steers" [0,6); ORGANIZATION "Select" [9,15)
- **fp32 public:** ORGANIZATION "Steers" [0,6); ORGANIZATION "Select" [9,15)
- **Python q8_0/q6_K public:** ORGANIZATION "Steers" [0,6); ORGANIZATION "Select" [9,15)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 3, 0); ggml TP/FP/FN=(0, 2, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| and (context) | [16,19) | 0 | O 0.705529; I-ORG 0.279590 | O 0.692341; I-ORG 0.292287 | O 0.686001; I-ORG 0.298066 |
| Choice | [20,26) | 0 | I-ORG 0.548248; B-ORG 0.328772 | I-ORG 0.582204; B-ORG 0.299544 | I-ORG 0.602606; B-ORG 0.273670 |
| 2 (context) | [27,28) | 0 | O 0.998795; I-MISC 0.000854 | O 0.998736; I-MISC 0.000898 | O 0.998589; I-MISC 0.001018 |

<a id="case-131"></a>
### 131. conll2003/en/1690 — (a)

Holstein - ( weight only ) Select to mostly Choice 2-3 1250-1400 lbs no sales .

- **Gold:** ∅
- **OpenVINO:** MISC "Holstein" [0,8)
- **ggml:** MISC "Holstein" [0,8); MISC "Choice" [44,50)
- **fp32 public:** MISC "Holstein" [0,8); MISC "Choice" [44,50)
- **Python q8_0/q6_K public:** MISC "Holstein" [0,8); MISC "Choice" [44,50)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 2, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| mostly (context) | [37,43) | 0 | O 0.999605; B-MISC 0.000222 | O 0.999605; B-MISC 0.000221 | O 0.999594; B-MISC 0.000229 |
| Choice | [44,50) | 0 | B-MISC 0.798477; O 0.195380 | B-MISC 0.778429; O 0.215347 | B-MISC 0.765902; O 0.227827 |
| 2 (context) | [51,52) | 0 | O 0.911658; I-MISC 0.084289 | O 0.912443; I-MISC 0.083624 | O 0.910094; I-MISC 0.085875 |

<a id="case-132"></a>
### 132. conll2003/en/1700 — (a)

In sentencing Darrel Voeks , 38 , to a 10-year prison term on Thursday , Outagmie County Circuit Court Judge Dennis Luebke said he was " a thief by habit . "

- **Gold:** NAME "Darrel Voeks" [14,26); LOCATION "Outagmie County" [73,88); NAME "Dennis Luebke" [109,122)
- **OpenVINO:** NAME "Darrel Voeks" [14,26); ORGANIZATION "Outagmie County Circuit" [73,96); NAME "Dennis Luebke" [109,122)
- **ggml:** NAME "Darrel Voeks" [14,26); ORGANIZATION "Outagmie County Circuit Court" [73,102); NAME "Dennis Luebke" [109,122)
- **fp32 public:** NAME "Darrel Voeks" [14,26); ORGANIZATION "Outagmie County Circuit Court" [73,102); NAME "Dennis Luebke" [109,122)
- **Python q8_0/q6_K public:** NAME "Darrel Voeks" [14,26); ORGANIZATION "Outagmie County Circuit Court" [73,102); NAME "Dennis Luebke" [109,122)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 1, 1); ggml TP/FP/FN=(2, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [71,72) | 0 | O 0.999960; I-ORG 0.000008 | O 0.999960; I-ORG 0.000008 | O 0.999959; I-ORG 0.000008 |
| Out | [73,76) | 0 | B-ORG 0.972595; B-LOC 0.022632 | B-ORG 0.973049; B-LOC 0.022364 | B-ORG 0.972152; B-LOC 0.022983 |
| ##ag | [76,78) | 0 | B-ORG 0.948292; B-LOC 0.041328 | B-ORG 0.949380; B-LOC 0.040622 | B-ORG 0.945910; B-LOC 0.042990 |
| ##mie | [78,81) | 0 | B-ORG 0.934005; B-LOC 0.059894 | B-ORG 0.933103; B-LOC 0.060975 | B-ORG 0.932864; B-LOC 0.060828 |
| County | [82,88) | 0 | I-ORG 0.971977; O 0.015648 | I-ORG 0.972251; O 0.015186 | I-ORG 0.973258; O 0.014744 |
| Circuit | [89,96) | 0 | I-ORG 0.902130; O 0.086925 | I-ORG 0.903047; O 0.086204 | I-ORG 0.901172; O 0.087913 |
| Court | [97,102) | 0 | I-ORG 0.667771; O 0.319590 | I-ORG 0.668901; O 0.318480 | I-ORG 0.685186; O 0.302435 |
| Judge (context) | [103,108) | 0 | O 0.999696; I-ORG 0.000090 | O 0.999682; I-ORG 0.000096 | O 0.999685; I-ORG 0.000095 |

<a id="case-133"></a>
### 133. conll2003/en/1710 — (a)

Curr Wk Yr Ago Curr Wk Yr to Date Yr Ago

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Curr Wk Yr Ago Curr" [0,19)
- **ggml:** ORGANIZATION "Curr" [0,4)
- **fp32 public:** ORGANIZATION "Curr" [0,4)
- **Python q8_0/q6_K public:** ORGANIZATION "Curr" [0,4)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| C | [0,1) | 0 | B-ORG 0.952463; B-PER 0.025848 | B-ORG 0.949284; B-PER 0.027680 | B-ORG 0.949285; B-PER 0.027244 |
| ##ur | [1,3) | 0 | B-ORG 0.893116; B-PER 0.072379 | B-ORG 0.889763; B-PER 0.074834 | B-ORG 0.892798; B-PER 0.072370 |
| ##r | [3,4) | 0 | B-ORG 0.864860; O 0.072500 | B-ORG 0.860114; O 0.073751 | B-ORG 0.859971; O 0.076852 |
| W | [5,6) | 0 | O 0.580899; I-ORG 0.256704 | O 0.578470; I-ORG 0.255794 | O 0.567455; I-ORG 0.262955 |
| ##k | [6,7) | 0 | O 0.827450; B-ORG 0.140661 | O 0.828327; B-ORG 0.140283 | O 0.816151; B-ORG 0.151429 |
| Y | [8,9) | 0 | I-ORG 0.813194; O 0.087680 | I-ORG 0.800997; O 0.093500 | I-ORG 0.800834; O 0.098086 |
| ##r | [9,10) | 0 | I-ORG 0.464298; O 0.260896 | I-ORG 0.442121; O 0.273807 | I-ORG 0.473369; O 0.278555 |
| A | [11,12) | 0 | I-ORG 0.973875; O 0.019039 | I-ORG 0.973006; O 0.019519 | I-ORG 0.972166; O 0.020322 |
| ##go | [12,14) | 0 | I-ORG 0.939685; O 0.044460 | I-ORG 0.937608; O 0.046049 | I-ORG 0.935457; O 0.048145 |
| C | [15,16) | 0 | I-ORG 0.985386; O 0.011234 | I-ORG 0.985142; O 0.011358 | I-ORG 0.985212; O 0.011302 |
| ##ur | [16,18) | 0 | I-ORG 0.974650; O 0.019969 | I-ORG 0.973460; O 0.020873 | I-ORG 0.973011; O 0.021422 |
| ##r | [18,19) | 0 | I-ORG 0.983251; O 0.012821 | I-ORG 0.982848; O 0.013046 | I-ORG 0.982425; O 0.013415 |
| W (context) | [20,21) | 0 | O 0.966130; I-ORG 0.021946 | O 0.964950; I-ORG 0.022651 | O 0.960750; I-ORG 0.025710 |

<a id="case-134"></a>
### 134. conll2003/en/1713 — (a)

Oats 286.5 284.6 31.9 937.3 581.2

- **Gold:** ∅
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "Oats" [0,4)
- **fp32 public:** ORGANIZATION "Oats" [0,4)
- **Python q8_0/q6_K public:** ORGANIZATION "Oats" [0,4)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(0, 0, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| O | [0,1) | 0 | B-ORG 0.661118; O 0.309445 | B-ORG 0.705568; O 0.265919 | B-ORG 0.805266; O 0.169259 |
| ##ats | [1,4) | 0 | B-ORG 0.763909; O 0.228882 | B-ORG 0.807378; O 0.186011 | B-ORG 0.873582; O 0.120834 |
| 286 (context) | [5,8) | 0 | O 0.999946; I-MISC 0.000012 | O 0.999946; I-MISC 0.000011 | O 0.999945; I-MISC 0.000012 |

<a id="case-135"></a>
### 135. conll2003/en/1721 — (a)

Curr Wk YTD Yr Ago Curr Wk YTD Yr Ago

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Curr" [0,4)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| C | [0,1) | 0 | B-ORG 0.578661; O 0.254548 | B-ORG 0.560735; O 0.266347 | B-ORG 0.601341; O 0.231839 |
| ##ur | [1,3) | 0 | B-ORG 0.422292; O 0.264634 | B-ORG 0.413677; O 0.266983 | B-ORG 0.441458; B-PER 0.247352 |
| ##r | [3,4) | 0 | O 0.780519; B-ORG 0.145078 | O 0.787039; B-ORG 0.138636 | O 0.755689; B-ORG 0.160771 |
| W (context) | [5,6) | 0 | O 0.933688; B-ORG 0.024857 | O 0.934338; B-ORG 0.024840 | O 0.923534; B-ORG 0.029093 |

<a id="case-136"></a>
### 136. conll2003/en/1723 — (a)

Durum 129.0 1515.9 1220.6 4.6 75.8 73.3

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Durum" [0,5)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Du | [0,2) | 0 | B-ORG 0.375848; O 0.304014 | B-ORG 0.347614; O 0.329497 | B-ORG 0.371853; O 0.314018 |
| ##rum | [2,5) | 0 | B-ORG 0.387961; O 0.255862 | B-ORG 0.361659; O 0.270754 | B-ORG 0.386061; O 0.255765 |
| 129 (context) | [6,9) | 0 | O 0.999936; I-MISC 0.000020 | O 0.999937; I-MISC 0.000020 | O 0.999936; I-MISC 0.000020 |

<a id="case-137"></a>
### 137. conll2003/en/1750 — (a)

NYMEX said an estimated 35,662 Hub contracts traded , down from Thursday 's revised tally of 43,955 .

- **Gold:** ORGANIZATION "NYMEX" [0,5)
- **OpenVINO:** ORGANIZATION "NYMEX" [0,5); MISC "Hub" [31,34)
- **ggml:** ORGANIZATION "NYMEX" [0,5)
- **fp32 public:** ORGANIZATION "NYMEX" [0,5)
- **Python q8_0/q6_K public:** ORGANIZATION "NYMEX" [0,5)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(1, 1, 0); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ##2 (context) | [29,30) | 0 | O 0.999958; B-MISC 0.000010 | O 0.999958; B-MISC 0.000010 | O 0.999957; B-MISC 0.000011 |
| Hu | [31,33) | 0 | O 0.512846; B-MISC 0.398141 | O 0.488489; B-MISC 0.423277 | O 0.505914; B-MISC 0.400397 |
| ##b | [33,34) | 0 | B-MISC 0.653044; B-ORG 0.188487 | B-MISC 0.675012; B-ORG 0.180821 | B-MISC 0.644941; B-ORG 0.195486 |
| contracts (context) | [35,44) | 0 | O 0.999958; I-MISC 0.000010 | O 0.999958; I-MISC 0.000010 | O 0.999958; I-MISC 0.000010 |

<a id="case-138"></a>
### 138. conll2003/en/1752 — (a)

Physical prices for the weekend at the AECO storage hub were also down about 10 cents in the C$ 1.92-1.97 per gigajoule , or $ 1.52-1.56 per mmBtu range , pressured by unseasonably mild weather in western Canada .

- **Gold:** ORGANIZATION "AECO" [39,43); MISC "C$" [93,95); LOCATION "Canada" [205,211)
- **OpenVINO:** MISC "C" [93,94); MISC "mmBtu" [141,146); LOCATION "Canada" [205,211)
- **ggml:** ORGANIZATION "AECO" [39,43); MISC "C" [93,94); MISC "mmBtu" [141,146); LOCATION "Canada" [205,211)
- **fp32 public:** ORGANIZATION "AECO" [39,43); MISC "C" [93,94); MISC "mmBtu" [141,146); LOCATION "Canada" [205,211)
- **Python q8_0/q6_K public:** ORGANIZATION "AECO" [39,43); MISC "C" [93,94); MISC "mmBtu" [141,146); LOCATION "Canada" [205,211)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 2, 2); ggml TP/FP/FN=(2, 2, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [35,38) | 0 | O 0.999935; B-LOC 0.000019 | O 0.999935; B-LOC 0.000019 | O 0.999935; B-LOC 0.000019 |
| A | [39,40) | 0 | B-ORG 0.722401; B-LOC 0.270844 | B-ORG 0.742495; B-LOC 0.250929 | B-ORG 0.804762; B-LOC 0.189346 |
| ##EC | [40,42) | 0 | B-ORG 0.605077; B-LOC 0.388578 | B-ORG 0.619016; B-LOC 0.374667 | B-ORG 0.680671; B-LOC 0.313368 |
| ##O | [42,43) | 0 | B-ORG 0.799738; B-LOC 0.193543 | B-ORG 0.808620; B-LOC 0.184773 | B-ORG 0.846966; B-LOC 0.147110 |
| storage (context) | [44,51) | 0 | O 0.999852; I-ORG 0.000036 | O 0.999847; I-ORG 0.000038 | O 0.999843; I-ORG 0.000039 |

<a id="case-139"></a>
### 139. conll2003/en/1753 — (a)

NYMEX Permian natgas , also untraded , ended 10 cents lower at $ 2.90 .

- **Gold:** ORGANIZATION "NYMEX" [0,5); MISC "Permian" [6,13)
- **OpenVINO:** ORGANIZATION "NYMEX Permian" [0,13)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 2); ggml TP/FP/FN=(0, 0, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| NY | [0,2) | 0 | O 0.540502; B-ORG 0.436267 | O 0.561957; B-ORG 0.414199 | O 0.539959; B-ORG 0.435999 |
| ##ME | [2,4) | 0 | B-ORG 0.603240; O 0.370734 | B-ORG 0.571588; O 0.401110 | B-ORG 0.605226; O 0.367974 |
| ##X | [4,5) | 0 | B-ORG 0.755349; O 0.146646 | B-ORG 0.736207; O 0.157169 | B-ORG 0.747760; O 0.144046 |
| Per | [6,9) | 0 | I-ORG 0.673878; O 0.194748 | I-ORG 0.684641; O 0.180366 | I-ORG 0.665635; O 0.184996 |
| ##mian | [9,13) | 0 | I-ORG 0.721160; I-MISC 0.158160 | I-ORG 0.720940; I-MISC 0.161383 | I-ORG 0.693555; I-MISC 0.178380 |
| na (context) | [14,16) | 0 | O 0.980423; I-ORG 0.012752 | O 0.980600; I-ORG 0.012625 | O 0.983289; I-ORG 0.010755 |

<a id="case-140"></a>
### 140. conll2003/en/1807 — (a)

The Humane Society of the United States estimates that between 500,000 and one million bites are delivered by dogs each year , more than half of which are suffered by children .

- **Gold:** LOCATION "United States" [26,39)
- **OpenVINO:** ORGANIZATION "Humane Society of the" [4,25)
- **ggml:** ORGANIZATION "Humane Society of the United States" [4,39)
- **fp32 public:** ORGANIZATION "Humane Society of the United States" [4,39)
- **Python q8_0/q6_K public:** ORGANIZATION "Humane Society of the United States" [4,39)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| The (context) | [0,3) | 0 | O 0.597253; B-ORG 0.381403 | O 0.603150; B-ORG 0.375029 | O 0.609835; B-ORG 0.368672 |
| Human | [4,9) | 0 | B-ORG 0.996076; I-ORG 0.003536 | B-ORG 0.995977; I-ORG 0.003632 | B-ORG 0.995509; I-ORG 0.004084 |
| ##e | [9,10) | 0 | B-ORG 0.977367; I-ORG 0.021936 | B-ORG 0.979094; I-ORG 0.020233 | B-ORG 0.978394; I-ORG 0.020924 |
| Society | [11,18) | 0 | I-ORG 0.999508; O 0.000141 | I-ORG 0.999513; O 0.000139 | I-ORG 0.999508; B-ORG 0.000144 |
| of | [19,21) | 0 | I-ORG 0.999214; O 0.000350 | I-ORG 0.999213; O 0.000350 | I-ORG 0.999243; O 0.000342 |
| the | [22,25) | 0 | I-ORG 0.998739; I-LOC 0.000568 | I-ORG 0.998708; I-LOC 0.000588 | I-ORG 0.998781; I-LOC 0.000539 |
| United | [26,32) | 0 | I-ORG 0.658040; I-LOC 0.330375 | I-ORG 0.683452; I-LOC 0.305331 | I-ORG 0.748755; I-LOC 0.241724 |
| States | [33,39) | 0 | I-ORG 0.701541; I-LOC 0.295932 | I-ORG 0.685849; I-LOC 0.311605 | I-ORG 0.700838; I-LOC 0.296644 |
| estimates (context) | [40,49) | 0 | O 0.999961; I-ORG 0.000011 | O 0.999960; I-ORG 0.000011 | O 0.999960; I-ORG 0.000011 |

<a id="case-141"></a>
### 141. conll2003/en/1812 — (a)

Cornwell said 50 percent of reported bites were provoked by a person and 60 percent were suffered by children .

- **Gold:** NAME "Cornwell" [0,8)
- **OpenVINO:** ORGANIZATION "Cornwell" [0,8)
- **ggml:** NAME "Cornwell" [0,8)
- **fp32 public:** NAME "Cornwell" [0,8)
- **Python q8_0/q6_K public:** NAME "Cornwell" [0,8)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Co | [0,2) | 0 | B-PER 0.906812; B-ORG 0.086898 | B-PER 0.913612; B-ORG 0.080289 | B-PER 0.911108; B-ORG 0.082343 |
| ##rn | [2,4) | 0 | B-PER 0.697138; B-ORG 0.290288 | B-PER 0.710919; B-ORG 0.276620 | B-PER 0.700507; B-ORG 0.285955 |
| ##well | [4,8) | 0 | B-PER 0.871460; B-ORG 0.122922 | B-PER 0.878765; B-ORG 0.115738 | B-PER 0.872277; B-ORG 0.121595 |
| said (context) | [9,13) | 0 | O 0.999967; I-ORG 0.000007 | O 0.999967; I-ORG 0.000007 | O 0.999967; I-ORG 0.000007 |

<a id="case-142"></a>
### 142. conll2003/en/1834 — (a)

Dressed Basis Delivered not well tested .

- **Gold:** ∅
- **OpenVINO:** ∅
- **ggml:** NAME "Basis" [8,13)
- **fp32 public:** NAME "Basis" [8,13)
- **Python q8_0/q6_K public:** NAME "Basis" [8,13)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(0, 0, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ##essed (context) | [2,7) | 0 | O 0.999900; B-ORG 0.000032 | O 0.999901; B-ORG 0.000032 | O 0.999901; B-ORG 0.000032 |
| Ba | [8,10) | 0 | B-PER 0.899795; B-ORG 0.082398 | B-PER 0.915782; B-ORG 0.068048 | B-PER 0.902224; B-ORG 0.080378 |
| ##sis | [10,13) | 0 | B-PER 0.798480; B-ORG 0.173569 | B-PER 0.827864; B-ORG 0.146647 | B-PER 0.810533; B-ORG 0.163353 |
| Del (context) | [14,17) | 0 | O 0.998769; I-ORG 0.000545 | O 0.998789; I-ORG 0.000523 | O 0.998747; I-ORG 0.000550 |

<a id="case-143"></a>
### 143. conll2003/en/1867 — (a)

A Santa Claus distributing presents to workers in a German bank on Friday nearly ended up behind bars when a passing police patrol thought he was a robber in disguise .

- **Gold:** NAME "Santa Claus" [2,13); MISC "German" [52,58)
- **OpenVINO:** NAME "Claus" [8,13); MISC "German" [52,58)
- **ggml:** MISC "Santa Claus" [2,13); MISC "German" [52,58)
- **fp32 public:** MISC "Santa Claus" [2,13); MISC "German" [52,58)
- **Python q8_0/q6_K public:** MISC "Santa Claus" [2,13); MISC "German" [52,58)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| A (context) | [0,1) | 0 | O 0.998498; B-MISC 0.000349 | O 0.998590; B-MISC 0.000329 | O 0.998514; B-MISC 0.000350 |
| Santa | [2,7) | 0 | B-MISC 0.979758; B-ORG 0.012037 | B-MISC 0.981384; B-ORG 0.010828 | B-MISC 0.981758; B-ORG 0.010440 |
| Claus | [8,13) | 0 | I-MISC 0.977926; I-ORG 0.014827 | I-MISC 0.978702; I-ORG 0.014072 | I-MISC 0.979080; I-ORG 0.013818 |
| distributing (context) | [14,26) | 0 | O 0.999928; B-MISC 0.000013 | O 0.999929; B-MISC 0.000013 | O 0.999930; B-MISC 0.000013 |

<a id="case-144"></a>
### 144. conll2003/en/1879 — (a)

" The EU and Poland have now reached a final settlement regarding issues related to the Polish import regime in the oils sector , " the Commission said in a statement .

- **Gold:** ORGANIZATION "EU" [6,8); LOCATION "Poland" [13,19); MISC "Polish" [88,94); ORGANIZATION "Commission" [136,146)
- **OpenVINO:** LOCATION "Poland" [13,19); MISC "Polish" [88,94); ORGANIZATION "Commission" [136,146)
- **ggml:** ORGANIZATION "EU" [6,8); LOCATION "Poland" [13,19); MISC "Polish" [88,94); ORGANIZATION "Commission" [136,146)
- **fp32 public:** ORGANIZATION "EU" [6,8); LOCATION "Poland" [13,19); MISC "Polish" [88,94); ORGANIZATION "Commission" [136,146)
- **Python q8_0/q6_K public:** ORGANIZATION "EU" [6,8); LOCATION "Poland" [13,19); MISC "Polish" [88,94); ORGANIZATION "Commission" [136,146)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(3, 0, 1); ggml TP/FP/FN=(4, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| The (context) | [2,5) | 0 | O 0.999933; B-ORG 0.000019 | O 0.999932; B-ORG 0.000020 | O 0.999931; B-ORG 0.000020 |
| EU | [6,8) | 0 | B-ORG 0.727982; B-LOC 0.264479 | B-ORG 0.727492; B-LOC 0.264920 | B-ORG 0.749498; B-LOC 0.243046 |
| and (context) | [9,12) | 0 | O 0.999823; I-ORG 0.000077 | O 0.999821; I-ORG 0.000078 | O 0.999823; I-ORG 0.000078 |

<a id="case-145"></a>
### 145. conll2003/en/1898 — (a)

Crude petroleum 2,557 2,832 15,838 17,648

- **Gold:** ∅
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "Crude" [0,5)
- **fp32 public:** ORGANIZATION "Crude" [0,5)
- **Python q8_0/q6_K public:** ORGANIZATION "Crude" [0,5)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(0, 0, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| C | [0,1) | 0 | B-ORG 0.726435; O 0.208556 | B-ORG 0.743323; O 0.192109 | B-ORG 0.759140; O 0.176910 |
| ##rud | [1,4) | 0 | B-ORG 0.893853; O 0.066587 | B-ORG 0.899097; O 0.061165 | B-ORG 0.906451; O 0.055261 |
| ##e | [4,5) | 0 | B-ORG 0.638735; O 0.312348 | B-ORG 0.653899; O 0.294641 | B-ORG 0.665349; O 0.284613 |
| petroleum (context) | [6,15) | 0 | O 0.996168; I-ORG 0.002894 | O 0.996265; I-ORG 0.002826 | O 0.996065; I-ORG 0.002956 |

<a id="case-146"></a>
### 146. conll2003/en/1909 — (a)

Royal Clipper - 77,000 tonnes coal Maracaibo / Fos 19/12-2/1 $ 9.90 fio 20,000 shinc / 25,000 shinc Coe and Clerici .

- **Gold:** MISC "Royal Clipper" [0,13); LOCATION "Maracaibo" [35,44); LOCATION "Fos" [47,50); ORGANIZATION "Coe and Clerici" [100,115)
- **OpenVINO:** ORGANIZATION "Royal Clipper" [0,13); LOCATION "Maracaibo" [35,44); ORGANIZATION "Clerici" [108,115)
- **ggml:** ORGANIZATION "Royal Clipper" [0,13); LOCATION "Maracaibo" [35,44); LOCATION "Fos" [47,50); ORGANIZATION "Clerici" [108,115)
- **fp32 public:** ORGANIZATION "Royal Clipper" [0,13); LOCATION "Maracaibo" [35,44); LOCATION "Fos" [47,50); ORGANIZATION "Clerici" [108,115)
- **Python q8_0/q6_K public:** ORGANIZATION "Royal Clipper" [0,13); LOCATION "Maracaibo" [35,44); LOCATION "Fos" [47,50); ORGANIZATION "Clerici" [108,115)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 2, 3); ggml TP/FP/FN=(2, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| / (context) | [45,46) | 0 | O 0.716291; I-LOC 0.132628 | O 0.723526; I-LOC 0.129614 | O 0.699932; I-LOC 0.140455 |
| F | [47,48) | 0 | O 0.448804; B-LOC 0.266574 | O 0.447698; B-LOC 0.266765 | O 0.440312; B-LOC 0.265723 |
| ##os | [48,50) | 0 | B-LOC 0.737728; O 0.246071 | B-LOC 0.737140; O 0.246840 | B-LOC 0.751481; O 0.232003 |
| 19 (context) | [51,53) | 0 | O 0.999714; I-MISC 0.000135 | O 0.999717; I-MISC 0.000134 | O 0.999720; I-MISC 0.000133 |

<a id="case-147"></a>
### 147. conll2003/en/1926 — (a)

Returns on Treasuries were also in negative territory at minus 0.24 percent , the poorest result after Canada and British gilts which lost 0.28 percent .

- **Gold:** MISC "Treasuries" [11,21); LOCATION "Canada" [103,109); MISC "British" [114,121)
- **OpenVINO:** MISC "Treasuries" [11,21); LOCATION "Canada" [103,109); MISC "British" [114,121)
- **ggml:** LOCATION "Canada" [103,109); MISC "British" [114,121)
- **fp32 public:** LOCATION "Canada" [103,109); MISC "British" [114,121)
- **Python q8_0/q6_K public:** LOCATION "Canada" [103,109); MISC "British" [114,121)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(3, 0, 0); ggml TP/FP/FN=(2, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| on (context) | [8,10) | 0 | O 0.999942; B-MISC 0.000018 | O 0.999943; B-MISC 0.000018 | O 0.999944; B-MISC 0.000017 |
| T | [11,12) | 0 | B-MISC 0.572045; B-ORG 0.404243 | B-MISC 0.589804; B-ORG 0.386328 | B-MISC 0.588494; B-ORG 0.388555 |
| ##rea | [12,15) | 0 | B-ORG 0.638124; B-MISC 0.342997 | B-ORG 0.617002; B-MISC 0.363525 | B-ORG 0.603884; B-MISC 0.376810 |
| ##su | [15,17) | 0 | B-ORG 0.585378; B-MISC 0.389351 | B-ORG 0.570943; B-MISC 0.403009 | B-ORG 0.558111; B-MISC 0.416815 |
| ##ries | [17,21) | 0 | B-ORG 0.711547; B-MISC 0.258996 | B-ORG 0.705781; B-MISC 0.263004 | B-ORG 0.695185; B-MISC 0.275143 |
| were (context) | [22,26) | 0 | O 0.999966; B-MISC 0.000008 | O 0.999966; B-MISC 0.000008 | O 0.999966; B-MISC 0.000008 |

<a id="case-148"></a>
### 148. conll2003/en/1928 — (a)

German Bunds were not much better , offering returns of 0.05 percent , while Japanese government bonds managed a 0.38 percent gain .

- **Gold:** MISC "German" [0,6); MISC "Japanese" [77,85)
- **OpenVINO:** MISC "German Bunds" [0,12); MISC "Japanese" [77,85)
- **ggml:** MISC "Japanese" [77,85)
- **fp32 public:** MISC "Japanese" [77,85)
- **Python q8_0/q6_K public:** MISC "Japanese" [77,85)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(1, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| German | [0,6) | 0 | B-MISC 0.999223; B-ORG 0.000328 | B-MISC 0.999225; B-ORG 0.000325 | B-MISC 0.999212; B-ORG 0.000328 |
| B | [7,8) | 0 | I-MISC 0.743200; B-MISC 0.167489 | I-MISC 0.749666; B-MISC 0.162253 | I-MISC 0.739015; B-MISC 0.164860 |
| ##unds | [8,12) | 0 | B-MISC 0.511624; I-MISC 0.457166 | B-MISC 0.510457; I-MISC 0.458326 | B-MISC 0.511520; I-MISC 0.455852 |
| were (context) | [13,17) | 0 | O 0.999957; B-MISC 0.000010 | O 0.999957; B-MISC 0.000011 | O 0.999957; B-MISC 0.000010 |

<a id="case-149"></a>
### 149. conll2003/en/1940 — (a)

The basket comprises Algeria 's Saharan Blend , Indonesia 's Minas , Nigeria 's Bonny Light , Saudi Arabia 's Arabian Light , Dubai of the UAE , Venezuela 's Tia Juana and Mexico 's Isthmus .

- **Gold:** LOCATION "Algeria" [21,28); MISC "Saharan Blend" [32,45); LOCATION "Indonesia" [48,57); MISC "Minas" [61,66); LOCATION "Nigeria" [69,76); MISC "Bonny Light" [80,91); LOCATION "Saudi Arabia" [94,106); MISC "Arabian Light" [110,123); MISC "Dubai" [126,131); LOCATION "UAE" [139,142); LOCATION "Venezuela" [145,154); MISC "Tia Juana" [158,167); LOCATION "Mexico" [172,178); MISC "Isthmus" [182,189)
- **OpenVINO:** LOCATION "Algeria" [21,28); MISC "Saharan Blend" [32,45); LOCATION "Indonesia" [48,57); LOCATION "Nigeria" [69,76); NAME "Bonny Light" [80,91); LOCATION "Saudi Arabia" [94,106); LOCATION "Dubai" [126,131); LOCATION "UAE" [139,142); LOCATION "Venezuela" [145,154); LOCATION "Tia" [158,161); LOCATION "Mexico" [172,178); LOCATION "Isthmus" [182,189)
- **ggml:** LOCATION "Algeria" [21,28); MISC "Saharan Blend" [32,45); LOCATION "Indonesia" [48,57); LOCATION "Minas" [61,66); LOCATION "Nigeria" [69,76); NAME "Bonny Light" [80,91); LOCATION "Saudi Arabia" [94,106); LOCATION "Dubai" [126,131); LOCATION "UAE" [139,142); LOCATION "Venezuela" [145,154); NAME "Tia Juana" [158,167); LOCATION "Mexico" [172,178); LOCATION "Isthmus" [182,189)
- **fp32 public:** LOCATION "Algeria" [21,28); MISC "Saharan Blend" [32,45); LOCATION "Indonesia" [48,57); LOCATION "Minas" [61,66); LOCATION "Nigeria" [69,76); NAME "Bonny Light" [80,91); LOCATION "Saudi Arabia" [94,106); LOCATION "Dubai" [126,131); LOCATION "UAE" [139,142); LOCATION "Venezuela" [145,154); NAME "Tia Juana" [158,167); LOCATION "Mexico" [172,178)
- **Python q8_0/q6_K public:** LOCATION "Algeria" [21,28); MISC "Saharan Blend" [32,45); LOCATION "Indonesia" [48,57); LOCATION "Minas" [61,66); LOCATION "Nigeria" [69,76); NAME "Bonny Light" [80,91); LOCATION "Saudi Arabia" [94,106); LOCATION "Dubai" [126,131); LOCATION "UAE" [139,142); LOCATION "Venezuela" [145,154); NAME "Tia Juana" [158,167); LOCATION "Mexico" [172,178); LOCATION "Isthmus" [182,189)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(8, 4, 6); ggml TP/FP/FN=(8, 5, 6).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| s (context) | [59,60) | 0 | O 0.999833; I-ORG 0.000045 | O 0.999837; I-ORG 0.000044 | O 0.999836; I-ORG 0.000044 |
| Minas | [61,66) | 0 | B-LOC 0.892180; B-ORG 0.069960 | B-LOC 0.898306; B-ORG 0.066241 | B-LOC 0.893007; B-ORG 0.070148 |
| , (context) | [67,68) | 0 | O 0.999906; I-MISC 0.000026 | O 0.999906; I-MISC 0.000026 | O 0.999905; I-MISC 0.000026 |
| s (context) | [156,157) | 0 | O 0.999866; I-MISC 0.000036 | O 0.999868; I-ORG 0.000035 | O 0.999868; I-MISC 0.000035 |
| T | [158,159) | 0 | B-LOC 0.649247; B-PER 0.212828 | B-LOC 0.686135; B-PER 0.184768 | B-LOC 0.719255; B-PER 0.162283 |
| ##ia | [159,161) | 0 | B-PER 0.636523; B-ORG 0.313733 | B-PER 0.609944; B-ORG 0.332315 | B-PER 0.579920; B-ORG 0.356789 |
| Juan | [162,166) | 0 | I-PER 0.958167; I-ORG 0.022261 | I-PER 0.951752; I-ORG 0.026552 | I-PER 0.948279; I-ORG 0.029006 |
| ##a | [166,167) | 0 | I-PER 0.942290; I-ORG 0.027474 | I-PER 0.934909; I-ORG 0.031996 | I-PER 0.927194; I-ORG 0.037198 |
| and (context) | [168,171) | 0 | O 0.999911; I-MISC 0.000023 | O 0.999912; I-MISC 0.000023 | O 0.999913; I-MISC 0.000022 |

<a id="case-150"></a>
### 150. conll2003/en/2011 — (a)

Sales reported on 200 head steers ; 69,100 head confirmed for week to date which includes 14,000 formulated and 3,400 contracted cattle to be shipped this week .

- **Gold:** ∅
- **OpenVINO:** MISC "formulated" [97,107)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 000 (context) | [93,96) | 0 | O 0.999952; B-MISC 0.000013 | O 0.999952; B-MISC 0.000013 | O 0.999953; B-MISC 0.000013 |
| formulated | [97,107) | 0 | O 0.672355; B-MISC 0.323142 | O 0.722558; B-MISC 0.273298 | O 0.749625; B-MISC 0.246486 |
| and (context) | [108,111) | 0 | O 0.999970; I-MISC 0.000006 | O 0.999970; I-MISC 0.000006 | O 0.999970; I-MISC 0.000006 |

<a id="case-151"></a>
### 151. conll2003/en/2012 — (a)

Slaughter Steers : Pen Select and Choice 2-3 , 1150 lbs 67.00 .

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Pen Select" [19,29); ORGANIZATION "Choice" [34,40)
- **ggml:** ORGANIZATION "Pen Select" [19,29)
- **fp32 public:** ORGANIZATION "Pen Select" [19,29)
- **Python q8_0/q6_K public:** ORGANIZATION "Pen Select" [19,29)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 0); ggml TP/FP/FN=(0, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| and (context) | [30,33) | 0 | O 0.899285; I-ORG 0.092035 | O 0.881604; I-ORG 0.108940 | O 0.893026; I-ORG 0.098259 |
| Choice | [34,40) | 0 | B-ORG 0.457018; I-ORG 0.441434 | I-ORG 0.504764; B-ORG 0.391635 | I-ORG 0.454549; B-ORG 0.427546 |
| 2 (context) | [41,42) | 0 | O 0.997683; I-MISC 0.001852 | O 0.997580; I-MISC 0.001948 | O 0.997698; I-MISC 0.001827 |

<a id="case-152"></a>
### 152. conll2003/en/2028 — (a)

Aaa Aa A Baa

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Aaa Aa A Baa" [0,12)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| A | [0,1) | 0 | B-ORG 0.655235; B-PER 0.216608 | B-ORG 0.678675; B-PER 0.199008 | B-ORG 0.696619; B-PER 0.189389 |
| ##aa | [1,3) | 0 | B-ORG 0.517671; B-PER 0.267872 | B-ORG 0.537600; B-PER 0.252695 | B-ORG 0.553578; B-PER 0.251444 |
| A | [4,5) | 0 | I-ORG 0.451043; I-PER 0.334210 | I-ORG 0.480911; I-PER 0.309760 | I-ORG 0.474707; I-PER 0.321320 |
| ##a | [5,6) | 0 | I-ORG 0.437413; O 0.170329 | I-ORG 0.442361; O 0.172039 | I-ORG 0.446006; O 0.172752 |
| A | [7,8) | 0 | I-ORG 0.814899; I-PER 0.089305 | I-ORG 0.836254; I-PER 0.076758 | I-ORG 0.824043; I-PER 0.086471 |
| Ba | [9,11) | 0 | I-ORG 0.808567; I-PER 0.150425 | I-ORG 0.832219; I-PER 0.130484 | I-ORG 0.819927; I-PER 0.141864 |
| ##a | [11,12) | 0 | I-ORG 0.797665; O 0.070060 | I-ORG 0.809035; O 0.067302 | I-ORG 0.810524; O 0.064752 |

<a id="case-153"></a>
### 153. conll2003/en/2060 — (a)

Rashid , 46 , was sentenced to 18 years in prison by a Greek court in 1992 after being convicted of premeditated murder in the mid-air bombing of a Pan American airliner in 1982 .

- **Gold:** NAME "Rashid" [0,6); MISC "Greek" [55,60); MISC "Pan American" [148,160)
- **OpenVINO:** NAME "Rashid" [0,6); MISC "Greek" [55,60)
- **ggml:** NAME "Rashid" [0,6); MISC "Greek" [55,60); MISC "Pan" [148,151)
- **fp32 public:** NAME "Rashid" [0,6); MISC "Greek" [55,60); MISC "Pan" [148,151)
- **Python q8_0/q6_K public:** NAME "Rashid" [0,6); MISC "Greek" [55,60); MISC "Pan" [148,151)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 0, 1); ggml TP/FP/FN=(2, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| a (context) | [146,147) | 0 | O 0.999964; B-PER 0.000007 | O 0.999964; B-PER 0.000007 | O 0.999964; B-PER 0.000006 |
| Pan | [148,151) | 0 | B-MISC 0.799658; B-ORG 0.189293 | B-MISC 0.810623; B-ORG 0.178179 | B-MISC 0.821386; B-ORG 0.167311 |
| American (context) | [152,160) | 0 | I-ORG 0.527006; I-MISC 0.420774 | I-ORG 0.516701; I-MISC 0.428818 | I-ORG 0.486906; I-MISC 0.459830 |

<a id="case-154"></a>
### 154. conll2003/en/2068 — (a)

Mike Cito , 17 , was expelled from St Pius X High School in Albuquerque after an October game in which he used the sharpened chin strap buckles to injure two opposing players and the referee .

- **Gold:** NAME "Mike Cito" [0,9); ORGANIZATION "St Pius X High School" [35,56); LOCATION "Albuquerque" [60,71)
- **OpenVINO:** NAME "Mike Cito" [0,9); LOCATION "Albuquerque" [60,71)
- **ggml:** NAME "Mike Cito" [0,9); ORGANIZATION "St Pius X High School" [35,56); LOCATION "Albuquerque" [60,71)
- **fp32 public:** NAME "Mike Cito" [0,9); ORGANIZATION "St Pius X High School" [35,56); LOCATION "Albuquerque" [60,71)
- **Python q8_0/q6_K public:** NAME "Mike Cito" [0,9); ORGANIZATION "St Pius X High School" [35,56); LOCATION "Albuquerque" [60,71)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(2, 0, 1); ggml TP/FP/FN=(3, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| from (context) | [30,34) | 0 | O 0.999957; I-ORG 0.000009 | O 0.999957; I-ORG 0.000009 | O 0.999957; I-ORG 0.000009 |
| St | [35,37) | 0 | B-ORG 0.945882; B-LOC 0.042030 | B-ORG 0.943102; B-LOC 0.044674 | B-ORG 0.941845; B-LOC 0.045703 |
| Pius | [38,42) | 0 | I-ORG 0.652336; I-LOC 0.334600 | I-ORG 0.630740; I-LOC 0.356086 | I-ORG 0.622315; I-LOC 0.364757 |
| X | [43,44) | 0 | I-ORG 0.618192; I-LOC 0.363824 | I-ORG 0.597900; I-LOC 0.384045 | I-ORG 0.589694; I-LOC 0.392116 |
| High | [45,49) | 0 | I-ORG 0.778524; O 0.136695 | I-ORG 0.765603; O 0.146224 | I-ORG 0.766313; O 0.144461 |
| School | [50,56) | 0 | I-ORG 0.766699; I-LOC 0.126425 | I-ORG 0.752324; I-LOC 0.131821 | I-ORG 0.748789; I-LOC 0.135875 |
| in (context) | [57,59) | 0 | O 0.999837; I-ORG 0.000068 | O 0.999839; I-ORG 0.000066 | O 0.999840; I-ORG 0.000065 |

<a id="case-155"></a>
### 155. conll2003/en/2081 — (a)

Attempts by copyright-based industries to ensure they get a cut from online works led to a storm of protests by Internet companies and critics who say the pacts would curb public access to online information from soccer results to stock prices .

- **Gold:** MISC "Internet" [112,120)
- **OpenVINO:** MISC "Internet" [112,120)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(1, 0, 0); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| by (context) | [109,111) | 0 | O 0.999969; I-ORG 0.000005 | O 0.999969; I-ORG 0.000006 | O 0.999969; I-ORG 0.000005 |
| Internet | [112,120) | 0 | B-MISC 0.438946; B-ORG 0.358112 | B-MISC 0.434900; B-ORG 0.358092 | B-MISC 0.436593; B-ORG 0.350440 |
| companies (context) | [121,130) | 0 | O 0.999679; I-ORG 0.000185 | O 0.999675; I-ORG 0.000189 | O 0.999685; I-ORG 0.000181 |

<a id="case-156"></a>
### 156. conll2003/en/2095 — (a)

He too had never browsed the Net .

- **Gold:** ∅
- **OpenVINO:** ORGANIZATION "Net" [29,32)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 1, 0); ggml TP/FP/FN=(0, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [25,28) | 0 | O 0.999937; B-MISC 0.000014 | O 0.999936; B-MISC 0.000014 | O 0.999937; B-MISC 0.000014 |
| Net | [29,32) | 0 | B-ORG 0.545247; B-MISC 0.404258 | B-ORG 0.547809; B-MISC 0.397800 | B-ORG 0.533803; B-MISC 0.410797 |
| . (context) | [33,34) | 0 | O 0.999904; B-PER 0.000019 | O 0.999904; B-PER 0.000019 | O 0.999903; B-PER 0.000019 |

<a id="case-157"></a>
### 157. conll2003/en/2098 — (a)

A visit to the computer centre offering Internet services found a lone European official clicking away on his mouse .

- **Gold:** MISC "Internet" [40,48); MISC "European" [71,79)
- **OpenVINO:** MISC "European" [71,79)
- **ggml:** MISC "Internet" [40,48); MISC "European" [71,79)
- **fp32 public:** MISC "Internet" [40,48); MISC "European" [71,79)
- **Python q8_0/q6_K public:** MISC "Internet" [40,48); MISC "European" [71,79)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(2, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| offering (context) | [31,39) | 0 | O 0.999951; I-ORG 0.000016 | O 0.999951; I-ORG 0.000017 | O 0.999951; I-ORG 0.000016 |
| Internet | [40,48) | 0 | B-MISC 0.772422; O 0.175137 | B-MISC 0.760074; O 0.186649 | B-MISC 0.777834; O 0.172323 |
| services (context) | [49,57) | 0 | O 0.999640; I-ORG 0.000201 | O 0.999631; I-ORG 0.000208 | O 0.999603; I-ORG 0.000223 |

<a id="case-158"></a>
### 158. conll2003/en/2101 — (a)

People here do n't understand Internet technology .

- **Gold:** MISC "Internet" [30,38)
- **OpenVINO:** ∅
- **ggml:** MISC "Internet" [30,38)
- **fp32 public:** MISC "Internet" [30,38)
- **Python q8_0/q6_K public:** MISC "Internet" [30,38)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| understand (context) | [19,29) | 0 | O 0.999949; B-MISC 0.000011 | O 0.999949; B-MISC 0.000010 | O 0.999949; B-MISC 0.000010 |
| Internet | [30,38) | 0 | B-MISC 0.761283; B-ORG 0.154574 | B-MISC 0.763766; B-ORG 0.152235 | B-MISC 0.754197; B-ORG 0.155540 |
| technology (context) | [39,49) | 0 | O 0.999674; I-MISC 0.000160 | O 0.999684; I-MISC 0.000154 | O 0.999683; I-MISC 0.000154 |

<a id="case-159"></a>
### 159. conll2003/en/2124 — (a)

Italian President Oscar Luigi Scalfaro visited the symbolic heartland of the separatist Northern League on Friday and appealed to its supporters to drop their campaign for a breakaway state .

- **Gold:** MISC "Italian" [0,7); NAME "Oscar Luigi Scalfaro" [18,38); ORGANIZATION "Northern League" [88,103)
- **OpenVINO:** MISC "Italian" [0,7); NAME "Oscar Luigi Scalfaro" [18,38)
- **ggml:** MISC "Italian" [0,7); NAME "Oscar Luigi Scalfaro" [18,38); MISC "Northern League" [88,103)
- **fp32 public:** MISC "Italian" [0,7); NAME "Oscar Luigi Scalfaro" [18,38); MISC "Northern League" [88,103)
- **Python q8_0/q6_K public:** MISC "Italian" [0,7); NAME "Oscar Luigi Scalfaro" [18,38); MISC "Northern League" [88,103)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 0, 1); ggml TP/FP/FN=(2, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ##st (context) | [85,87) | 0 | O 0.999923; I-ORG 0.000019 | O 0.999923; I-ORG 0.000019 | O 0.999925; I-ORG 0.000019 |
| Northern | [88,96) | 0 | B-MISC 0.708407; B-ORG 0.285968 | B-MISC 0.742462; B-ORG 0.252251 | B-MISC 0.772862; B-ORG 0.222100 |
| League | [97,103) | 0 | I-MISC 0.727483; I-ORG 0.260601 | I-MISC 0.758717; I-ORG 0.230606 | I-MISC 0.780479; I-ORG 0.209516 |
| on (context) | [104,106) | 0 | O 0.999969; I-ORG 0.000007 | O 0.999970; I-ORG 0.000007 | O 0.999969; I-ORG 0.000007 |

<a id="case-160"></a>
### 160. conll2003/en/2174 — (a)

European Union rice experts on Thursday postponed discussion on area aid payments to rice producers because the documents were not available in all the EU languages , an EU offcial said on Friday .

- **Gold:** ORGANIZATION "European Union" [0,14); ORGANIZATION "EU" [152,154); ORGANIZATION "EU" [170,172)
- **OpenVINO:** ORGANIZATION "European Union" [0,14); ORGANIZATION "EU" [152,154); ORGANIZATION "EU" [170,172)
- **ggml:** ORGANIZATION "European Union" [0,14); ORGANIZATION "EU" [152,154); ORGANIZATION "EU offcial" [170,180)
- **fp32 public:** ORGANIZATION "European Union" [0,14); ORGANIZATION "EU" [152,154); ORGANIZATION "EU offcial" [170,180)
- **Python q8_0/q6_K public:** ORGANIZATION "European Union" [0,14); ORGANIZATION "EU" [152,154); ORGANIZATION "EU offcial" [170,180)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(3, 0, 0); ggml TP/FP/FN=(2, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| an (context) | [167,169) | 0 | O 0.999928; I-ORG 0.000020 | O 0.999927; I-ORG 0.000020 | O 0.999925; I-ORG 0.000021 |
| EU | [170,172) | 0 | B-ORG 0.998895; B-MISC 0.000669 | B-ORG 0.998977; B-MISC 0.000606 | B-ORG 0.998985; B-MISC 0.000609 |
| off | [173,176) | 0 | I-ORG 0.519491; O 0.429483 | I-ORG 0.544602; O 0.406302 | I-ORG 0.567385; O 0.387592 |
| ##cial | [176,180) | 0 | O 0.527807; I-ORG 0.394008 | O 0.501823; I-ORG 0.419720 | O 0.473648; I-ORG 0.452943 |
| said (context) | [181,185) | 0 | O 0.999958; I-ORG 0.000010 | O 0.999958; I-ORG 0.000010 | O 0.999957; I-ORG 0.000011 |

<a id="case-161"></a>
### 161. conll2003/en/2248 — (a)

Langmore , a persistent campaigner for interventionist economic policy , has been Labor member for Fraser since 1984 .

- **Gold:** NAME "Langmore" [0,8); NAME "Fraser" [99,105)
- **OpenVINO:** NAME "Langmore" [0,8); ORGANIZATION "Fraser" [99,105)
- **ggml:** NAME "Langmore" [0,8)
- **fp32 public:** NAME "Langmore" [0,8)
- **Python q8_0/q6_K public:** NAME "Langmore" [0,8)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(1, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| for (context) | [95,98) | 0 | O 0.999859; I-ORG 0.000050 | O 0.999857; I-ORG 0.000051 | O 0.999854; I-ORG 0.000052 |
| Fraser | [99,105) | 0 | B-ORG 0.544600; B-PER 0.264146 | B-ORG 0.540527; B-PER 0.264719 | B-ORG 0.559131; B-LOC 0.218980 |
| since (context) | [106,111) | 0 | O 0.999947; I-ORG 0.000011 | O 0.999947; I-ORG 0.000011 | O 0.999947; I-ORG 0.000011 |

<a id="case-162"></a>
### 162. conll2003/en/2268 — (a)

Seagramd ace 20/11/96 5,000 Japan

- **Gold:** MISC "Seagramd" [0,8); LOCATION "Japan" [28,33)
- **OpenVINO:** LOCATION "Japan" [28,33)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(0, 0, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 000 (context) | [24,27) | 0 | O 0.999730; B-MISC 0.000131 | O 0.999726; B-MISC 0.000136 | O 0.999725; B-MISC 0.000139 |
| Japan | [28,33) | 0 | B-MISC 0.471021; B-LOC 0.470006 | B-MISC 0.560185; B-LOC 0.383158 | B-MISC 0.529583; B-LOC 0.412785 |

<a id="case-163"></a>
### 163. conll2003/en/2270 — (c)

Algoa Day 21/11/96 6,000 Africa

- **Gold:** MISC "Algoa Day" [0,9); LOCATION "Africa" [25,31)
- **OpenVINO:** MISC "Algoa Day" [0,9); MISC "Africa" [25,31)
- **ggml:** LOCATION "Algoa" [0,5); MISC "Africa" [25,31)
- **fp32 public:** MISC "Africa" [25,31)
- **Python q8_0/q6_K public:** LOCATION "Algoa" [0,5); MISC "Africa" [25,31)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(0, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Al | [0,2) | 0 | B-LOC 0.698418; B-MISC 0.289321 | B-LOC 0.737330; B-MISC 0.251261 | B-LOC 0.721204; B-MISC 0.266546 |
| ##go | [2,4) | 0 | B-MISC 0.541685; B-LOC 0.442262 | B-MISC 0.517897; B-LOC 0.466366 | B-MISC 0.547910; B-LOC 0.435632 |
| ##a | [4,5) | 0 | B-MISC 0.760009; B-LOC 0.217638 | B-MISC 0.742300; B-LOC 0.235423 | B-MISC 0.753877; B-LOC 0.222920 |
| Day | [6,9) | 0 | O 0.525709; I-MISC 0.455238 | O 0.536182; I-MISC 0.444701 | O 0.541356; I-MISC 0.439213 |
| 21 (context) | [10,12) | 0 | O 0.999795; I-MISC 0.000123 | O 0.999797; I-MISC 0.000121 | O 0.999789; I-MISC 0.000127 |

<a id="case-164"></a>
### 164. conll2003/en/2273 — (a)

Budisuryana 22/11/96 3,800 Malaysia

- **Gold:** MISC "Budisuryana" [0,11); LOCATION "Malaysia" [27,35)
- **OpenVINO:** ORGANIZATION "Budisuryana" [0,11)
- **ggml:** ORGANIZATION "Budisuryana" [0,11); MISC "Malaysia" [27,35)
- **fp32 public:** ORGANIZATION "Budisuryana" [0,11); MISC "Malaysia" [27,35)
- **Python q8_0/q6_K public:** ORGANIZATION "Budisuryana" [0,11); MISC "Malaysia" [27,35)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 2); ggml TP/FP/FN=(0, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 800 (context) | [23,26) | 0 | O 0.999884; B-MISC 0.000029 | O 0.999884; B-MISC 0.000029 | O 0.999879; B-MISC 0.000031 |
| Malaysia | [27,35) | 0 | B-MISC 0.935941; B-LOC 0.059128 | B-MISC 0.940689; B-LOC 0.054676 | B-MISC 0.955302; B-LOC 0.040313 |

<a id="case-165"></a>
### 165. conll2003/en/2300 — (b)

When asked about the outlook for the fiscal year beginning in April , Nukaya said the economy may slow down in the early part of the fiscal year due to a planned consumption tax hike , but that would be only temporary .

- **Gold:** NAME "Nukaya" [70,76)
- **OpenVINO:** ∅
- **ggml:** NAME "Nukaya" [70,76)
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** NAME "Nukaya" [70,76)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [68,69) | 0 | O 0.999964; B-PER 0.000010 | O 0.999964; B-PER 0.000010 | O 0.999964; B-PER 0.000010 |
| N | [70,71) | 0 | B-PER 0.677183; B-ORG 0.318532 | B-PER 0.722124; B-ORG 0.273905 | B-PER 0.757366; B-ORG 0.238912 |
| ##uka | [71,74) | 0 | B-PER 0.738884; B-ORG 0.255185 | B-PER 0.774564; B-ORG 0.220022 | B-PER 0.798831; B-ORG 0.196066 |
| ##ya | [74,76) | 0 | B-PER 0.573581; B-ORG 0.419388 | B-PER 0.620458; B-ORG 0.372883 | B-PER 0.652719; B-ORG 0.341086 |
| said (context) | [77,81) | 0 | O 0.999965; I-ORG 0.000007 | O 0.999965; I-ORG 0.000007 | O 0.999965; I-ORG 0.000007 |

<a id="case-166"></a>
### 166. conll2003/en/2314 — (a)

Bre-X , Barrick said to continue Busang talks .

- **Gold:** ORGANIZATION "Bre-X" [0,5); ORGANIZATION "Barrick" [8,15); LOCATION "Busang" [33,39)
- **OpenVINO:** ORGANIZATION "Bre-X" [0,5); NAME "Barrick" [8,15); MISC "Busang" [33,39)
- **ggml:** ORGANIZATION "Bre-X" [0,5); MISC "Busang" [33,39)
- **fp32 public:** ORGANIZATION "Bre-X" [0,5); MISC "Busang" [33,39)
- **Python q8_0/q6_K public:** ORGANIZATION "Bre-X" [0,5); MISC "Busang" [33,39)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 2, 2); ggml TP/FP/FN=(1, 1, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [6,7) | 0 | O 0.999463; I-ORG 0.000269 | O 0.999450; I-ORG 0.000279 | O 0.999450; I-ORG 0.000282 |
| Barr | [8,12) | 0 | B-PER 0.660022; B-ORG 0.329338 | B-PER 0.657132; B-ORG 0.331586 | B-PER 0.568198; B-ORG 0.419698 |
| ##ick | [12,15) | 0 | B-ORG 0.525386; B-PER 0.467484 | B-ORG 0.503893; B-PER 0.488713 | B-ORG 0.572757; B-PER 0.419711 |
| said (context) | [16,20) | 0 | O 0.999954; I-ORG 0.000013 | O 0.999954; I-ORG 0.000013 | O 0.999954; I-ORG 0.000014 |

<a id="case-167"></a>
### 167. conll2003/en/2350 — (a)

In a stand some analysts linked to controversy over Singapore 's caning of an American teenager for vandalism , then-U.S. Trade Representative Mickey Kantor had said the meeting ought to be held where the WTO was going to be headquartered .

- **Gold:** LOCATION "Singapore" [52,61); MISC "American" [78,86); MISC "then-U.S." [112,121); NAME "Mickey Kantor" [143,156); ORGANIZATION "WTO" [205,208)
- **OpenVINO:** LOCATION "Singapore" [52,61); MISC "American" [78,86); LOCATION "then-U.S" [112,120); NAME "Mickey Kantor" [143,156); ORGANIZATION "WTO" [205,208)
- **ggml:** LOCATION "Singapore" [52,61); MISC "American" [78,86); LOCATION "then-U.S." [112,121); NAME "Mickey Kantor" [143,156); ORGANIZATION "WTO" [205,208)
- **fp32 public:** LOCATION "Singapore" [52,61); MISC "American" [78,86); LOCATION "then-U.S." [112,121); NAME "Mickey Kantor" [143,156); ORGANIZATION "WTO" [205,208)
- **Python q8_0/q6_K public:** LOCATION "Singapore" [52,61); MISC "American" [78,86); LOCATION "then-U.S." [112,121); NAME "Mickey Kantor" [143,156); ORGANIZATION "WTO" [205,208)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(4, 1, 1); ggml TP/FP/FN=(4, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [110,111) | 0 | O 0.999960; B-PER 0.000007 | O 0.999960; B-PER 0.000007 | O 0.999960; B-PER 0.000007 |
| then | [112,116) | 0 | O 0.999002; B-MISC 0.000623 | O 0.999001; B-MISC 0.000620 | O 0.998916; B-MISC 0.000686 |
| - | [116,117) | 0 | O 0.835523; B-MISC 0.121299 | O 0.829614; B-MISC 0.126301 | O 0.819112; B-MISC 0.134579 |
| U | [117,118) | 0 | B-LOC 0.965927; B-ORG 0.032441 | B-LOC 0.967559; B-ORG 0.030823 | B-LOC 0.965556; B-ORG 0.032775 |
| . | [118,119) | 0 | B-LOC 0.968511; B-ORG 0.030265 | B-LOC 0.969484; B-ORG 0.029299 | B-LOC 0.967374; B-ORG 0.031362 |
| S | [119,120) | 0 | B-LOC 0.971318; B-ORG 0.027845 | B-LOC 0.971485; B-ORG 0.027674 | B-LOC 0.968820; B-ORG 0.030301 |
| . | [120,121) | 0 | B-LOC 0.827672; B-ORG 0.168048 | B-LOC 0.831129; B-ORG 0.164646 | B-LOC 0.818867; B-ORG 0.176698 |
| Trade (context) | [122,127) | 0 | O 0.971784; I-ORG 0.020158 | O 0.971214; I-ORG 0.020738 | O 0.968046; I-ORG 0.023305 |

<a id="case-168"></a>
### 168. conll2003/en/2367 — (a)

Japan NTT says hopes to start int'l business soon .

- **Gold:** LOCATION "Japan" [0,5); ORGANIZATION "NTT" [6,9)
- **OpenVINO:** LOCATION "Japan" [0,5); ORGANIZATION "NTT" [6,9)
- **ggml:** LOCATION "Japan" [0,5)
- **fp32 public:** LOCATION "Japan" [0,5)
- **Python q8_0/q6_K public:** LOCATION "Japan" [0,5)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(2, 0, 0); ggml TP/FP/FN=(1, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Japan (context) | [0,5) | 0 | B-LOC 0.997653; B-ORG 0.001715 | B-LOC 0.997443; B-ORG 0.001899 | B-LOC 0.997160; B-ORG 0.002143 |
| N | [6,7) | 0 | I-ORG 0.495510; B-ORG 0.495461 | I-ORG 0.507727; B-ORG 0.483157 | I-ORG 0.517751; B-ORG 0.473361 |
| ##TT | [7,9) | 0 | I-ORG 0.985406; B-ORG 0.012230 | I-ORG 0.986213; B-ORG 0.011447 | I-ORG 0.987242; B-ORG 0.010453 |
| says (context) | [10,14) | 0 | O 0.999954; I-ORG 0.000016 | O 0.999954; I-ORG 0.000017 | O 0.999954; I-ORG 0.000017 |

<a id="case-169"></a>
### 169. conll2003/en/2379 — (b)

Dutch supermarkets group Ahold NV said on Friday it had launched a second food store format for Asian consumers today , opening 16 BILO food discount stores in Malaysia .

- **Gold:** MISC "Dutch" [0,5); ORGANIZATION "Ahold NV" [25,33); MISC "Asian" [96,101); MISC "BILO" [131,135); LOCATION "Malaysia" [160,168)
- **OpenVINO:** MISC "Dutch" [0,5); ORGANIZATION "Ahold NV" [25,33); MISC "Asian" [96,101); ORGANIZATION "BILO" [131,135); LOCATION "Malaysia" [160,168)
- **ggml:** MISC "Dutch" [0,5); ORGANIZATION "Ahold NV" [25,33); MISC "Asian" [96,101); LOCATION "Malaysia" [160,168)
- **fp32 public:** MISC "Dutch" [0,5); ORGANIZATION "Ahold NV" [25,33); MISC "Asian" [96,101); ORGANIZATION "BILO" [131,135); LOCATION "Malaysia" [160,168)
- **Python q8_0/q6_K public:** MISC "Dutch" [0,5); ORGANIZATION "Ahold NV" [25,33); MISC "Asian" [96,101); LOCATION "Malaysia" [160,168)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(4, 1, 1); ggml TP/FP/FN=(4, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 16 (context) | [128,130) | 0 | O 0.999955; B-ORG 0.000008 | O 0.999955; B-ORG 0.000008 | O 0.999955; B-ORG 0.000008 |
| B | [131,132) | 0 | B-ORG 0.668174; B-MISC 0.319860 | B-ORG 0.647318; B-MISC 0.340084 | B-ORG 0.653620; B-MISC 0.333377 |
| ##IL | [132,134) | 0 | B-ORG 0.585382; B-MISC 0.404298 | B-ORG 0.558363; B-MISC 0.430990 | B-ORG 0.547363; B-MISC 0.441582 |
| ##O | [134,135) | 0 | B-ORG 0.851691; B-MISC 0.142105 | B-ORG 0.843323; B-MISC 0.150358 | B-ORG 0.835746; B-MISC 0.157593 |
| food (context) | [136,140) | 0 | O 0.999932; I-ORG 0.000021 | O 0.999932; I-ORG 0.000021 | O 0.999932; I-ORG 0.000021 |

<a id="case-170"></a>
### 170. conll2003/en/2595 — (a)

Brian Shimer piloted USA III to a surprise victory in a World Cup two-man bobsleigh race on Saturday .

- **Gold:** NAME "Brian Shimer" [0,12); ORGANIZATION "USA III" [21,28); MISC "World Cup" [56,65)
- **OpenVINO:** NAME "Brian Shimer" [0,12); MISC "USA" [21,24); MISC "World Cup" [56,65)
- **ggml:** NAME "Brian Shimer" [0,12); MISC "USA III" [21,28); MISC "World Cup" [56,65)
- **fp32 public:** NAME "Brian Shimer" [0,12); MISC "USA III" [21,28); MISC "World Cup" [56,65)
- **Python q8_0/q6_K public:** NAME "Brian Shimer" [0,12); MISC "USA III" [21,28); MISC "World Cup" [56,65)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 1, 1); ggml TP/FP/FN=(2, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ##ed (context) | [18,20) | 0 | O 0.999941; B-PER 0.000012 | O 0.999941; B-PER 0.000012 | O 0.999941; B-PER 0.000012 |
| USA | [21,24) | 0 | B-MISC 0.884099; B-ORG 0.096310 | B-MISC 0.882676; B-ORG 0.097318 | B-MISC 0.901602; B-ORG 0.080728 |
| III | [25,28) | 0 | I-MISC 0.825525; B-MISC 0.155572 | I-MISC 0.809405; B-MISC 0.171102 | I-MISC 0.799736; B-MISC 0.181713 |
| to (context) | [29,31) | 0 | O 0.999964; B-PER 0.000009 | O 0.999964; B-PER 0.000009 | O 0.999965; B-PER 0.000009 |

<a id="case-171"></a>
### 171. conll2003/en/2597 — (a)

First run leaders Guenther Huber and breakman Antonio Tartaglia in the Italy I sleigh finished second two-hundredths of a second behind the Americans .

- **Gold:** NAME "Guenther Huber" [18,32); NAME "Antonio Tartaglia" [46,63); LOCATION "Italy" [71,76); MISC "Americans" [140,149)
- **OpenVINO:** NAME "Guenther Huber" [18,32); NAME "Antonio Tartaglia" [46,63); LOCATION "Italy" [71,76); NAME "sleigh" [79,85); MISC "Americans" [140,149)
- **ggml:** NAME "Guenther Huber" [18,32); NAME "Antonio Tartaglia" [46,63); LOCATION "Italy" [71,76); NAME "I" [77,78); MISC "Americans" [140,149)
- **fp32 public:** NAME "Guenther Huber" [18,32); NAME "Antonio Tartaglia" [46,63); LOCATION "Italy" [71,76); NAME "I" [77,78); MISC "Americans" [140,149)
- **Python q8_0/q6_K public:** NAME "Guenther Huber" [18,32); NAME "Antonio Tartaglia" [46,63); LOCATION "Italy" [71,76); NAME "I" [77,78); MISC "Americans" [140,149)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(4, 1, 0); ggml TP/FP/FN=(4, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Italy (context) | [71,76) | 0 | B-LOC 0.998144; B-MISC 0.001014 | B-LOC 0.998131; B-MISC 0.001017 | B-LOC 0.998264; B-MISC 0.000901 |
| I | [77,78) | 0 | B-PER 0.804729; O 0.129428 | B-PER 0.800902; O 0.129693 | B-PER 0.811403; O 0.127890 |
| s | [79,80) | 0 | O 0.813843; B-PER 0.108879 | O 0.785578; B-PER 0.123141 | O 0.800567; B-PER 0.113356 |
| ##leigh | [80,85) | 0 | B-PER 0.585530; O 0.157288 | B-PER 0.577849; I-PER 0.160561 | B-PER 0.586726; O 0.154553 |
| finished (context) | [86,94) | 0 | O 0.999954; I-MISC 0.000010 | O 0.999954; I-MISC 0.000010 | O 0.999954; I-MISC 0.000010 |

<a id="case-172"></a>
### 172. conll2003/en/2598 — (a)

Canada I , represented by Pierre Lueders and breakman Dave MacEachern , completed the third World cup event of the winter a further one-hundredth of a second behind the Italians .

- **Gold:** ORGANIZATION "Canada I" [0,8); NAME "Pierre Lueders" [26,40); NAME "Dave MacEachern" [54,69); MISC "World cup" [92,101); MISC "Italians" [169,177)
- **OpenVINO:** LOCATION "Canada" [0,6); NAME "I" [7,8); NAME "Pierre Lueders" [26,40); NAME "Dave MacEachern" [54,69); MISC "World cup" [92,101); MISC "Italians" [169,177)
- **ggml:** LOCATION "Canada" [0,6); NAME "Pierre Lueders" [26,40); NAME "Dave MacEachern" [54,69); MISC "World cup" [92,101); MISC "Italians" [169,177)
- **fp32 public:** LOCATION "Canada" [0,6); NAME "Pierre Lueders" [26,40); NAME "Dave MacEachern" [54,69); MISC "World cup" [92,101); MISC "Italians" [169,177)
- **Python q8_0/q6_K public:** LOCATION "Canada" [0,6); NAME "Pierre Lueders" [26,40); NAME "Dave MacEachern" [54,69); MISC "World cup" [92,101); MISC "Italians" [169,177)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(4, 2, 1); ggml TP/FP/FN=(4, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Canada (context) | [0,6) | 0 | B-LOC 0.998971; B-ORG 0.000326 | B-LOC 0.998942; B-ORG 0.000340 | B-LOC 0.998934; B-ORG 0.000335 |
| I | [7,8) | 0 | B-PER 0.593177; O 0.292120 | B-PER 0.583178; O 0.303042 | B-PER 0.547272; O 0.332985 |
| , (context) | [9,10) | 0 | O 0.999931; B-MISC 0.000015 | O 0.999931; B-MISC 0.000015 | O 0.999928; B-MISC 0.000016 |

<a id="case-173"></a>
### 173. conll2003/en/2614 — (a)

1. United States III ( Brian Shimer , Randy Jones ) one

- **Gold:** ORGANIZATION "United States III" [3,20); NAME "Brian Shimer" [23,35); NAME "Randy Jones" [38,49)
- **OpenVINO:** ORGANIZATION "United States III" [3,20); NAME "Brian Shimer" [23,35); NAME "Randy Jones" [38,49)
- **ggml:** ORGANIZATION "United" [3,9); NAME "Brian Shimer" [23,35); NAME "Randy Jones" [38,49)
- **fp32 public:** ORGANIZATION "United" [3,9); NAME "Brian Shimer" [23,35); NAME "Randy Jones" [38,49)
- **Python q8_0/q6_K public:** ORGANIZATION "United" [3,9); NAME "Brian Shimer" [23,35); NAME "Randy Jones" [38,49)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(3, 0, 0); ggml TP/FP/FN=(2, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| . (context) | [1,2) | 0 | O 0.999866; B-PER 0.000031 | O 0.999870; B-PER 0.000031 | O 0.999870; B-PER 0.000030 |
| United | [3,9) | 0 | B-ORG 0.937745; B-LOC 0.058104 | B-ORG 0.934345; B-LOC 0.061404 | B-ORG 0.926222; B-LOC 0.069491 |
| States | [10,16) | 0 | I-LOC 0.656158; I-ORG 0.333404 | I-LOC 0.674230; I-ORG 0.315430 | I-LOC 0.668619; I-ORG 0.321140 |
| III | [17,20) | 0 | O 0.796167; I-ORG 0.096368 | O 0.812922; I-ORG 0.085769 | O 0.833541; I-ORG 0.078675 |
| ( (context) | [21,22) | 0 | O 0.999819; B-PER 0.000057 | O 0.999820; B-PER 0.000056 | O 0.999818; B-PER 0.000057 |

<a id="case-174"></a>
### 174. conll2003/en/2618 — (a)

3. Canada I ( Pierre Lueders , Dave MacEachern ) 1:45.94

- **Gold:** ORGANIZATION "Canada I" [3,11); NAME "Pierre Lueders" [14,28); NAME "Dave MacEachern" [31,46)
- **OpenVINO:** LOCATION "Canada" [3,9); NAME "Pierre Lueders" [14,28); NAME "Dave MacEachern" [31,46)
- **ggml:** NAME "Pierre Lueders" [14,28); NAME "Dave MacEachern" [31,46)
- **fp32 public:** NAME "Pierre Lueders" [14,28); NAME "Dave MacEachern" [31,46)
- **Python q8_0/q6_K public:** NAME "Pierre Lueders" [14,28); NAME "Dave MacEachern" [31,46)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(2, 1, 1); ggml TP/FP/FN=(2, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| . (context) | [1,2) | 0 | O 0.999871; B-PER 0.000031 | O 0.999872; B-PER 0.000031 | O 0.999872; B-PER 0.000032 |
| Canada | [3,9) | 0 | B-MISC 0.584904; B-LOC 0.320135 | B-MISC 0.573814; B-LOC 0.332861 | B-MISC 0.592526; B-LOC 0.308601 |
| I (context) | [10,11) | 0 | O 0.899127; B-MISC 0.046147 | O 0.895944; B-MISC 0.046634 | O 0.889722; B-MISC 0.048851 |

<a id="case-175"></a>
### 175. conll2003/en/2652 — (a)

Woolmer said the hospital where he was born is close to the stadium where the India-South Africa test will be played .

- **Gold:** NAME "Woolmer" [0,7); MISC "India-South Africa" [78,96)
- **OpenVINO:** NAME "Woolmer" [0,7); MISC "India-South Africa" [78,96)
- **ggml:** NAME "Woolmer" [0,7); MISC "India-South" [78,89)
- **fp32 public:** NAME "Woolmer" [0,7); MISC "India-South" [78,89)
- **Python q8_0/q6_K public:** NAME "Woolmer" [0,7); MISC "India-South" [78,89)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(2, 0, 0); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [74,77) | 0 | O 0.999962; I-MISC 0.000009 | O 0.999963; I-MISC 0.000008 | O 0.999962; I-MISC 0.000008 |
| India | [78,83) | 0 | B-MISC 0.513718; B-LOC 0.479865 | B-MISC 0.518621; B-LOC 0.475002 | B-MISC 0.541849; B-LOC 0.451925 |
| - | [83,84) | 0 | B-MISC 0.943628; B-LOC 0.053327 | B-MISC 0.944392; B-LOC 0.052605 | B-MISC 0.947078; B-LOC 0.050011 |
| South | [84,89) | 0 | B-LOC 0.534056; B-MISC 0.459809 | B-LOC 0.536355; B-MISC 0.457589 | B-LOC 0.535578; B-MISC 0.458475 |
| Africa | [90,96) | 0 | I-MISC 0.683815; I-LOC 0.311651 | I-MISC 0.678554; I-LOC 0.316891 | I-MISC 0.683097; I-LOC 0.312389 |
| test (context) | [97,101) | 0 | O 0.999864; I-MISC 0.000048 | O 0.999864; I-MISC 0.000048 | O 0.999863; I-MISC 0.000048 |

<a id="case-176"></a>
### 176. conll2003/en/2778 — (a)

6 - Andreas Thom ( Celtic ) , Dean Windass ( Aberdeen ) ,

- **Gold:** NAME "Andreas Thom" [4,16); ORGANIZATION "Celtic" [19,25); NAME "Dean Windass" [30,42); ORGANIZATION "Aberdeen" [45,53)
- **OpenVINO:** NAME "Andreas Thom" [4,16); ORGANIZATION "Celtic" [19,25); NAME "Dean Windass" [30,42); ORGANIZATION "Aberdeen" [45,53)
- **ggml:** NAME "Andreas Thom" [4,16); NAME "Dean Windass" [30,42); ORGANIZATION "Aberdeen" [45,53)
- **fp32 public:** NAME "Andreas Thom" [4,16); NAME "Dean Windass" [30,42); ORGANIZATION "Aberdeen" [45,53)
- **Python q8_0/q6_K public:** NAME "Andreas Thom" [4,16); NAME "Dean Windass" [30,42); ORGANIZATION "Aberdeen" [45,53)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(4, 0, 0); ggml TP/FP/FN=(3, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ( (context) | [17,18) | 0 | O 0.999920; B-PER 0.000015 | O 0.999919; B-PER 0.000015 | O 0.999917; I-ORG 0.000015 |
| Celtic | [19,25) | 0 | B-ORG 0.613297; B-MISC 0.347865 | B-ORG 0.557303; B-MISC 0.404838 | B-ORG 0.628036; B-MISC 0.335199 |
| ) (context) | [26,27) | 0 | O 0.999909; B-PER 0.000032 | O 0.999910; B-PER 0.000032 | O 0.999910; B-PER 0.000031 |

<a id="case-177"></a>
### 177. conll2003/en/2790 — (a)

( Newcastle )

- **Gold:** ORGANIZATION "Newcastle" [2,11)
- **OpenVINO:** LOCATION "Newcastle" [2,11)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ( (context) | [0,1) | 0 | O 0.999640; I-ORG 0.000094 | O 0.999635; I-ORG 0.000096 | O 0.999632; I-ORG 0.000096 |
| Newcastle | [2,11) | 0 | B-ORG 0.654774; B-LOC 0.325825 | B-ORG 0.655245; B-LOC 0.324755 | B-ORG 0.662190; B-LOC 0.317996 |
| ) (context) | [12,13) | 0 | O 0.999719; I-ORG 0.000133 | O 0.999723; I-ORG 0.000132 | O 0.999712; I-ORG 0.000137 |

<a id="case-178"></a>
### 178. conll2003/en/2791 — (a)

8 - Matthew Le Tissier ( Southampton ) , Dwight Yorke ( Aston

- **Gold:** NAME "Matthew Le Tissier" [4,22); ORGANIZATION "Southampton" [25,36); NAME "Dwight Yorke" [41,53); ORGANIZATION "Aston" [56,61)
- **OpenVINO:** NAME "Matthew Le Tissier" [4,22); ORGANIZATION "Southampton" [25,36); NAME "Dwight Yorke" [41,53)
- **ggml:** NAME "Matthew Le Tissier" [4,22); ORGANIZATION "Southampton" [25,36); NAME "Dwight Yorke" [41,53); ORGANIZATION "Aston" [56,61)
- **fp32 public:** NAME "Matthew Le Tissier" [4,22); ORGANIZATION "Southampton" [25,36); NAME "Dwight Yorke" [41,53); ORGANIZATION "Aston" [56,61)
- **Python q8_0/q6_K public:** NAME "Matthew Le Tissier" [4,22); ORGANIZATION "Southampton" [25,36); NAME "Dwight Yorke" [41,53); ORGANIZATION "Aston" [56,61)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(3, 0, 1); ggml TP/FP/FN=(4, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ( (context) | [54,55) | 0 | O 0.999907; B-PER 0.000029 | O 0.999907; B-PER 0.000029 | O 0.999906; B-PER 0.000029 |
| Aston | [56,61) | 0 | B-ORG 0.870145; B-LOC 0.116526 | B-ORG 0.865184; B-LOC 0.120930 | B-ORG 0.862578; B-LOC 0.123283 |

<a id="case-179"></a>
### 179. conll2003/en/2796 — (a)

Sutton ( Blackburn )

- **Gold:** NAME "Sutton" [0,6); ORGANIZATION "Blackburn" [9,18)
- **OpenVINO:** ORGANIZATION "Blackburn" [9,18)
- **ggml:** ORGANIZATION "Sutton" [0,6); ORGANIZATION "Blackburn" [9,18)
- **fp32 public:** ORGANIZATION "Sutton" [0,6); ORGANIZATION "Blackburn" [9,18)
- **Python q8_0/q6_K public:** ORGANIZATION "Sutton" [0,6); ORGANIZATION "Blackburn" [9,18)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Sutton | [0,6) | 0 | B-ORG 0.836978; B-PER 0.153573 | B-ORG 0.796075; B-PER 0.193418 | B-ORG 0.795733; B-PER 0.193653 |
| ( (context) | [7,8) | 0 | O 0.998349; I-ORG 0.001229 | O 0.998387; I-ORG 0.001200 | O 0.998458; I-ORG 0.001130 |

<a id="case-180"></a>
### 180. conll2003/en/2799 — (a)

SOCCER - NORTHERN IRELAND PREMIER DIVISION RESULTS / STANDINGS .

- **Gold:** LOCATION "NORTHERN IRELAND" [9,25)
- **OpenVINO:** MISC "NORTHERN" [9,17); LOCATION "IRELAND" [18,25)
- **ggml:** MISC "NORTHERN" [9,17)
- **fp32 public:** MISC "NORTHERN" [9,17)
- **Python q8_0/q6_K public:** MISC "NORTHERN" [9,17)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 1); ggml TP/FP/FN=(0, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ##N (context) | [16,17) | 0 | B-MISC 0.805455; B-LOC 0.189889 | B-MISC 0.810327; B-LOC 0.184999 | B-MISC 0.794174; B-LOC 0.201055 |
| I | [18,19) | 0 | I-LOC 0.747086; B-LOC 0.096841 | I-LOC 0.742879; B-LOC 0.093930 | I-LOC 0.748352; B-LOC 0.096686 |
| ##RE | [19,21) | 0 | B-LOC 0.551916; I-LOC 0.310450 | B-LOC 0.536777; I-LOC 0.320992 | B-LOC 0.565708; I-LOC 0.303064 |
| ##LA | [21,23) | 0 | I-LOC 0.548896; B-LOC 0.342649 | I-LOC 0.552596; B-LOC 0.337062 | I-LOC 0.502499; B-LOC 0.390484 |
| ##ND | [23,25) | 0 | I-LOC 0.870520; B-LOC 0.066014 | I-LOC 0.862737; B-LOC 0.069097 | I-LOC 0.872157; B-LOC 0.066471 |
| PR (context) | [26,28) | 0 | O 0.999788; I-MISC 0.000092 | O 0.999785; I-MISC 0.000094 | O 0.999788; I-MISC 0.000091 |

<a id="case-181"></a>
### 181. conll2003/en/2860 — (a)

I 've also got a contract to play for New South Wales in the Super 12 next year . "

- **Gold:** ORGANIZATION "New South Wales" [38,53)
- **OpenVINO:** ORGANIZATION "New" [38,41); MISC "Super 12" [61,69)
- **ggml:** ORGANIZATION "New South Wales" [38,53); MISC "Super 12" [61,69)
- **fp32 public:** ORGANIZATION "New South Wales" [38,53); MISC "Super 12" [61,69)
- **Python q8_0/q6_K public:** ORGANIZATION "New South Wales" [38,53); MISC "Super 12" [61,69)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 2, 1); ggml TP/FP/FN=(1, 1, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| for (context) | [34,37) | 0 | O 0.999928; B-ORG 0.000020 | O 0.999927; B-ORG 0.000021 | O 0.999926; B-ORG 0.000021 |
| New | [38,41) | 0 | B-ORG 0.977510; B-LOC 0.019808 | B-ORG 0.980209; B-LOC 0.017251 | B-ORG 0.978154; B-LOC 0.019256 |
| South | [42,47) | 0 | I-ORG 0.719449; I-LOC 0.276733 | I-ORG 0.756629; I-LOC 0.239724 | I-ORG 0.730054; I-LOC 0.266194 |
| Wales | [48,53) | 0 | I-ORG 0.945906; I-LOC 0.047514 | I-ORG 0.957171; I-LOC 0.036464 | I-ORG 0.945648; I-LOC 0.048097 |
| in (context) | [54,56) | 0 | O 0.999936; I-MISC 0.000023 | O 0.999936; I-MISC 0.000022 | O 0.999936; I-MISC 0.000023 |

<a id="case-182"></a>
### 182. conll2003/en/2923 — (a)

Hamilton 15 9 4 2 31 11 31

- **Gold:** ORGANIZATION "Hamilton" [0,8)
- **OpenVINO:** NAME "Hamilton" [0,8)
- **ggml:** ∅
- **fp32 public:** ∅
- **Python q8_0/q6_K public:** ∅
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 1); ggml TP/FP/FN=(0, 0, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Hamilton | [0,8) | 0 | B-ORG 0.595437; B-PER 0.402836 | B-ORG 0.580099; B-PER 0.418167 | B-ORG 0.557206; B-PER 0.441058 |
| 15 (context) | [9,11) | 0 | O 0.999950; I-ORG 0.000012 | O 0.999950; I-ORG 0.000012 | O 0.999950; I-ORG 0.000012 |

<a id="case-183"></a>
### 183. conll2003/en/3016 — (a)

Wycombe 22 4 5 13 17 33 17

- **Gold:** ORGANIZATION "Wycombe" [0,7)
- **OpenVINO:** ∅
- **ggml:** ORGANIZATION "Wycombe" [0,7)
- **fp32 public:** ORGANIZATION "Wycombe" [0,7)
- **Python q8_0/q6_K public:** ORGANIZATION "Wycombe" [0,7)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(0, 0, 1); ggml TP/FP/FN=(1, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| W | [0,1) | 0 | B-ORG 0.951017; B-PER 0.048044 | B-ORG 0.953643; B-PER 0.045424 | B-ORG 0.952248; B-PER 0.046795 |
| ##y | [1,2) | 0 | B-ORG 0.935548; B-PER 0.063514 | B-ORG 0.939744; B-PER 0.059337 | B-ORG 0.936874; B-PER 0.062178 |
| ##combe | [2,7) | 0 | B-ORG 0.966625; B-PER 0.032726 | B-ORG 0.968730; B-PER 0.030636 | B-ORG 0.966629; B-PER 0.032714 |
| 22 (context) | [8,10) | 0 | O 0.999954; I-ORG 0.000011 | O 0.999954; I-ORG 0.000011 | O 0.999954; I-ORG 0.000011 |

<a id="case-184"></a>
### 184. conll2003/en/3157 — (a)

214 Steven Waltman 72 70 72 , Bradford Vaughan 72 71

- **Gold:** NAME "Steven Waltman" [4,18); NAME "Bradford Vaughan" [30,46)
- **OpenVINO:** NAME "Steven Waltman" [4,18); NAME "Bradford Vaughan" [30,46)
- **ggml:** NAME "Steven Waltman" [4,18); NAME "Bradford" [30,38)
- **fp32 public:** NAME "Steven Waltman" [4,18); NAME "Bradford" [30,38)
- **Python q8_0/q6_K public:** NAME "Steven Waltman" [4,18); NAME "Bradford" [30,38)
- **Gold match:** OpenVINO exactly. OpenVINO TP/FP/FN=(2, 0, 0); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| , (context) | [28,29) | 0 | O 0.999944; B-PER 0.000020 | O 0.999944; B-PER 0.000020 | O 0.999944; B-PER 0.000020 |
| Bradford | [30,38) | 0 | B-PER 0.984512; B-ORG 0.014897 | B-PER 0.983470; B-ORG 0.015925 | B-PER 0.983434; B-ORG 0.015952 |
| Vaughan | [39,46) | 0 | I-ORG 0.501903; I-PER 0.483399 | I-ORG 0.559900; I-PER 0.425957 | I-ORG 0.556034; I-PER 0.428856 |
| 72 (context) | [47,49) | 0 | O 0.999944; I-MISC 0.000012 | O 0.999944; I-ORG 0.000012 | O 0.999944; I-ORG 0.000012 |

<a id="case-185"></a>
### 185. conll2003/en/3172 — (a)

CRICKET - JONES HITS CENTURY AS VICTORIA FIGHT BACK .

- **Gold:** NAME "JONES" [10,15); ORGANIZATION "VICTORIA" [32,40)
- **OpenVINO:** NAME "JONES" [10,15)
- **ggml:** NAME "JONES" [10,15); MISC "VICTORIA" [32,40)
- **fp32 public:** NAME "JONES" [10,15); MISC "VICTORIA" [32,40)
- **Python q8_0/q6_K public:** NAME "JONES" [10,15); MISC "VICTORIA" [32,40)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| AS (context) | [29,31) | 0 | O 0.997018; B-ORG 0.000817 | O 0.996974; B-ORG 0.000826 | O 0.996794; B-ORG 0.000874 |
| VI | [32,34) | 0 | B-MISC 0.679277; B-LOC 0.298527 | B-MISC 0.658900; B-LOC 0.318448 | B-MISC 0.689212; B-LOC 0.289445 |
| ##CT | [34,36) | 0 | B-MISC 0.722937; B-LOC 0.262925 | B-MISC 0.712242; B-LOC 0.273588 | B-MISC 0.728816; B-LOC 0.257405 |
| ##OR | [36,38) | 0 | B-MISC 0.859313; B-LOC 0.126831 | B-MISC 0.858496; B-LOC 0.127684 | B-MISC 0.864907; B-LOC 0.121569 |
| ##IA | [38,40) | 0 | B-MISC 0.770749; B-LOC 0.197635 | B-MISC 0.764987; B-LOC 0.203365 | B-MISC 0.773901; B-LOC 0.194405 |
| F (context) | [41,42) | 0 | O 0.991059; I-MISC 0.007052 | O 0.990741; I-MISC 0.007338 | O 0.990526; I-MISC 0.007556 |

<a id="case-186"></a>
### 186. conll2003/en/3233 — (a)

United Arab Emirates 3 Kuwait 2 ( halftime 0-2 )

- **Gold:** LOCATION "United Arab Emirates" [0,20); LOCATION "Kuwait" [23,29)
- **OpenVINO:** ORGANIZATION "United Arab Emirates" [0,20); LOCATION "Kuwait" [23,29)
- **ggml:** ORGANIZATION "United Arab Emirates" [0,20)
- **fp32 public:** ORGANIZATION "United Arab Emirates" [0,20)
- **Python q8_0/q6_K public:** ORGANIZATION "United Arab Emirates" [0,20)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(0, 1, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| 3 (context) | [21,22) | 0 | O 0.999952; I-ORG 0.000011 | O 0.999951; I-ORG 0.000011 | O 0.999951; I-ORG 0.000011 |
| Kuwait | [23,29) | 0 | B-LOC 0.552431; B-ORG 0.444936 | B-LOC 0.616527; B-ORG 0.380878 | B-LOC 0.569699; B-ORG 0.427673 |
| 2 (context) | [30,31) | 0 | O 0.999957; I-ORG 0.000010 | O 0.999956; I-ORG 0.000011 | O 0.999956; I-ORG 0.000011 |

<a id="case-187"></a>
### 187. conll2003/en/3315 — (a)

Indiana 86 GOLDEN STATE 71

- **Gold:** ORGANIZATION "Indiana" [0,7); ORGANIZATION "GOLDEN STATE" [11,23)
- **OpenVINO:** LOCATION "Indiana" [0,7); ORGANIZATION "GOLDEN STATE" [11,23)
- **ggml:** ORGANIZATION "Indiana" [0,7); ORGANIZATION "GOLDEN STATE" [11,23)
- **fp32 public:** ORGANIZATION "Indiana" [0,7); ORGANIZATION "GOLDEN STATE" [11,23)
- **Python q8_0/q6_K public:** ORGANIZATION "Indiana" [0,7); ORGANIZATION "GOLDEN STATE" [11,23)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(1, 1, 1); ggml TP/FP/FN=(2, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| Indiana | [0,7) | 0 | B-ORG 0.857070; B-LOC 0.133146 | B-ORG 0.844245; B-LOC 0.145332 | B-ORG 0.869179; B-LOC 0.120913 |
| 86 (context) | [8,10) | 0 | O 0.999930; I-ORG 0.000017 | O 0.999929; I-ORG 0.000017 | O 0.999929; I-ORG 0.000017 |

<a id="case-188"></a>
### 188. conll2003/en/3382 — (a)

Vancouver Canucks star right wing Pavel Bure was suspended for one game by the National Hockey League and fined $ 1,000 Friday for his hit on Buffalo Sabres defenceman Garry Galley on Wednesday .

- **Gold:** ORGANIZATION "Vancouver Canucks" [0,17); NAME "Pavel Bure" [34,44); ORGANIZATION "National Hockey League" [79,101); ORGANIZATION "Buffalo Sabres" [142,156); NAME "Garry Galley" [168,180)
- **OpenVINO:** ORGANIZATION "Vancouver Canucks" [0,17); NAME "Pavel Bure" [34,44); MISC "National Hockey" [79,94); ORGANIZATION "Buffalo Sabres" [142,156); NAME "Garry Galley" [168,180)
- **ggml:** ORGANIZATION "Vancouver Canucks" [0,17); NAME "Pavel Bure" [34,44); MISC "National Hockey League" [79,101); ORGANIZATION "Buffalo Sabres" [142,156); NAME "Garry Galley" [168,180)
- **fp32 public:** ORGANIZATION "Vancouver Canucks" [0,17); NAME "Pavel Bure" [34,44); MISC "National Hockey League" [79,101); ORGANIZATION "Buffalo Sabres" [142,156); NAME "Garry Galley" [168,180)
- **Python q8_0/q6_K public:** ORGANIZATION "Vancouver Canucks" [0,17); NAME "Pavel Bure" [34,44); MISC "National Hockey League" [79,101); ORGANIZATION "Buffalo Sabres" [142,156); NAME "Garry Galley" [168,180)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(4, 1, 1); ggml TP/FP/FN=(4, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| the (context) | [75,78) | 0 | O 0.999906; B-MISC 0.000023 | O 0.999906; B-MISC 0.000023 | O 0.999905; B-MISC 0.000023 |
| National | [79,87) | 0 | B-MISC 0.899676; B-ORG 0.097303 | B-MISC 0.911076; B-ORG 0.086060 | B-MISC 0.911033; B-ORG 0.086096 |
| Hockey | [88,94) | 0 | I-MISC 0.868443; I-ORG 0.122333 | I-MISC 0.882926; I-ORG 0.108314 | I-MISC 0.879602; I-ORG 0.111396 |
| League | [95,101) | 0 | I-MISC 0.716971; I-ORG 0.273195 | I-MISC 0.742670; I-ORG 0.247909 | I-MISC 0.730065; I-ORG 0.260281 |
| and (context) | [102,105) | 0 | O 0.999967; B-PER 0.000006 | O 0.999967; B-PER 0.000006 | O 0.999966; B-PER 0.000006 |

<a id="case-189"></a>
### 189. conll2003/en/3387 — (a)

Bure , who is struggling with only nine goals and 12 assists in 26 games , will miss Saturday 's home game against Ottawa .

- **Gold:** NAME "Bure" [0,4); ORGANIZATION "Ottawa" [115,121)
- **OpenVINO:** NAME "Bure" [0,4)
- **ggml:** NAME "Bure" [0,4); ORGANIZATION "Ottawa" [115,121)
- **fp32 public:** NAME "Bure" [0,4); ORGANIZATION "Ottawa" [115,121)
- **Python q8_0/q6_K public:** NAME "Bure" [0,4); ORGANIZATION "Ottawa" [115,121)
- **Gold match:** ggml exactly. OpenVINO TP/FP/FN=(1, 0, 1); ggml TP/FP/FN=(2, 0, 0).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| against (context) | [107,114) | 0 | O 0.999967; B-PER 0.000007 | O 0.999967; B-PER 0.000007 | O 0.999967; B-PER 0.000007 |
| Ottawa | [115,121) | 0 | B-ORG 0.782145; B-LOC 0.209032 | B-ORG 0.764115; B-LOC 0.226904 | B-ORG 0.749783; B-LOC 0.240998 |
| . (context) | [122,123) | 0 | O 0.999951; B-PER 0.000011 | O 0.999951; B-PER 0.000011 | O 0.999951; B-PER 0.000011 |

<a id="case-190"></a>
### 190. conll2003/en/3388 — (a)

BOXING - SCHULZ DEFEATS RIBALTA IN IBF HEAVYWEIGHT FIGHT .

- **Gold:** NAME "SCHULZ" [9,15); NAME "RIBALTA" [24,31); ORGANIZATION "IBF" [35,38)
- **OpenVINO:** NAME "SCHULZ" [9,15); MISC "IBF" [35,38)
- **ggml:** NAME "SCHULZ" [9,15); ORGANIZATION "RIBALTA" [24,31); MISC "IBF" [35,38)
- **fp32 public:** NAME "SCHULZ" [9,15); ORGANIZATION "RIBALTA" [24,31); MISC "IBF" [35,38)
- **Python q8_0/q6_K public:** NAME "SCHULZ" [9,15); ORGANIZATION "RIBALTA" [24,31); MISC "IBF" [35,38)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(1, 1, 2); ggml TP/FP/FN=(1, 2, 2).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| ##TS (context) | [21,23) | 0 | O 0.991271; B-PER 0.002814 | O 0.991067; B-PER 0.002829 | O 0.991211; B-PER 0.002789 |
| R | [24,25) | 0 | B-ORG 0.675777; B-LOC 0.270081 | B-ORG 0.710331; B-LOC 0.241170 | B-ORG 0.703524; B-LOC 0.246612 |
| ##IB | [25,27) | 0 | B-ORG 0.768649; B-LOC 0.182538 | B-ORG 0.800822; B-LOC 0.157254 | B-ORG 0.792256; B-LOC 0.165365 |
| ##AL | [27,29) | 0 | B-ORG 0.700560; B-LOC 0.250687 | B-ORG 0.738050; B-LOC 0.219042 | B-ORG 0.723982; B-LOC 0.232661 |
| ##TA | [29,31) | 0 | B-ORG 0.899915; B-LOC 0.066251 | B-ORG 0.913608; B-LOC 0.057693 | B-ORG 0.909328; B-LOC 0.060721 |
| IN (context) | [32,34) | 0 | O 0.996977; I-MISC 0.000924 | O 0.997192; I-MISC 0.000851 | O 0.997049; I-MISC 0.000875 |

<a id="case-191"></a>
### 191. conll2003/en/3411 — (a)

The Doetinchem side , dubbed " The Super Peasants " , are one of the surprise packages of the season .

- **Gold:** ORGANIZATION "Doetinchem" [4,14); ORGANIZATION "The Super Peasants" [31,49)
- **OpenVINO:** MISC "Super Peasants" [35,49)
- **ggml:** ORGANIZATION "Doetinchem" [4,14); MISC "Super Peasants" [35,49)
- **fp32 public:** ORGANIZATION "Doetinchem" [4,14); MISC "Super Peasants" [35,49)
- **Python q8_0/q6_K public:** ORGANIZATION "Doetinchem" [4,14); MISC "Super Peasants" [35,49)
- **Gold match:** neither exactly. OpenVINO TP/FP/FN=(0, 1, 2); ggml TP/FP/FN=(1, 1, 1).

| Token | Character span | Window | fp32 top labels (probability) | Python q8_0/q6_K top labels | Native ggml top labels |
| --- | --- | ---: | --- | --- | --- |
| The (context) | [0,3) | 0 | O 0.999700; B-ORG 0.000080 | O 0.999695; B-ORG 0.000081 | O 0.999704; B-ORG 0.000078 |
| Do | [4,6) | 0 | B-ORG 0.778497; B-MISC 0.216132 | B-ORG 0.771056; B-MISC 0.223033 | B-ORG 0.753587; B-MISC 0.240207 |
| ##eti | [6,9) | 0 | B-ORG 0.569841; B-MISC 0.425922 | B-ORG 0.563555; B-MISC 0.431893 | B-ORG 0.533817; B-MISC 0.461533 |
| ##nch | [9,12) | 0 | B-ORG 0.800908; B-MISC 0.191959 | B-ORG 0.799068; B-MISC 0.192951 | B-ORG 0.768962; B-MISC 0.222991 |
| ##em | [12,14) | 0 | B-ORG 0.806524; B-MISC 0.187652 | B-ORG 0.800616; B-MISC 0.193056 | B-ORG 0.771437; B-MISC 0.221833 |
| side (context) | [15,19) | 0 | O 0.999873; I-ORG 0.000052 | O 0.999871; I-ORG 0.000053 | O 0.999875; I-ORG 0.000050 |

## Reproducibility artifacts

All scratch outputs are local and uncommitted under `/tmp/ner-f1-investigation/`: `diffs.json`, `enriched.json`, `prepared.jsonl`, `fp32.json/.npz`, `python_q6.json/.npz`, `ggml.jsonl`, `*-metrics.json`, native `*-lower.json`, and readable logs. `measure.py` runs the original fp32 model and the export-check oracle; `replay.cpp`/`replay` use the compiled production span path; `replay_lower.py` scores native variants. No model cache or repository implementation was edited. This report is the only repository file written.
