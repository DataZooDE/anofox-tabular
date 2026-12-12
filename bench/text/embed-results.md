# E5 phase-1 results

Source: `intfloat/multilingual-e5-small` revision `614241f622f53c4eeff9890bdc4f31cfecc418b3` (MIT). Linux CPU results; no upload, SQL API, registry or runtime changes.

## Parity and determinism

18 committed EN/DE query/passage goldens (442842 bytes) cover empty inputs, Unicode and 512-token truncation. Token IDs match HF exactly. Canonical unpadded singleton execution gives bit-identical vectors across batch compositions/order and the tested 1/4-thread case. Native padded dynamic batches also pass cosine gates. Mean pooling and L2 normalization run on the host.

| Split | Inputs per backend | fp32 minimum cosine vs HF | q8 vocab minimum cosine vs HF |
|---|---:|---:|---:|
| Validation | 1361 | 1.0000000000 | 0.9999971360 |
| Held-out (once) | 1280 | 1.0000000000 | 0.9999974470 |

fp32 floor: 0.999; q8 floor: 0.995 per vector. The q8 maximum permitted recall@10 drop is 0.005 in every cohort.

## Frozen quality gates

The validation-derived absolute floor is `max(0, floor(100*(validation_HF_metric - 0.02))/100)` for every nonempty cohort. The rule was written before validation; the resulting `text_embed` key was frozen before the exclusive held-out marker. No held-out retuning or replay occurred. Numerical parity does not establish useful task accuracy: cross-language material recall and GLEIF identity quality are weak in the original fp32 model. A zero validation score yields a vacuous zero floor, explicitly visible below.

Materials use one catalogue text per key, joining available EN/DE strings with ` | `. The 30 no-match queries in each split are excluded from recall; no abstention threshold is claimed. Vendors use name and address text, country blocking, no VAT/IBAN/phone/email features, exclude self and singleton queries, and count retrieval of any true duplicate. GLEIF uses passage prefixes on both sides; language is und. Rename/other-alias AUC use all same-split negatives. Vendor duplicates have no cross-language-labelled pairs.

### Materials

| Cohort / metric | Frozen floor | Validation HF | Validation ggml fp32 | Validation q8 | Held-out HF | Held-out ggml fp32 | Held-out q8 |
|---|---:|---:|---:|---:|---:|---:|---:|
| DE.recall_at_1 | 0.360 | 0.3812 | 0.3812 | 0.3812 | 0.4250 | 0.4250 | 0.4250 |
| DE.recall_at_10 | 0.640 | 0.6625 | 0.6625 | 0.6625 | 0.7167 | 0.7167 | 0.7167 |
| DE_to_EN.recall_at_1 | 0.120 | 0.1400 | 0.1400 | 0.1400 | 0.0976 | 0.0976 | 0.0976 |
| DE_to_EN.recall_at_10 | 0.280 | 0.3000 | 0.3000 | 0.3000 | 0.2927 | 0.2927 | 0.2927 |
| EN.recall_at_1 | 0.470 | 0.4958 | 0.4958 | 0.4958 | 0.6454 | 0.6454 | 0.6454 |
| EN.recall_at_10 | 0.760 | 0.7815 | 0.7815 | 0.7815 | 0.8227 | 0.8227 | 0.8227 |
| EN_to_DE.recall_at_1 | 0.000 | 0.0000 | 0.0000 | 0.0000 | 0.1951 | 0.1951 | 0.1951 |
| EN_to_DE.recall_at_10 | 0.110 | 0.1333 | 0.1333 | 0.1333 | 0.4146 | 0.4146 | 0.4146 |
| all.recall_at_1 | 0.410 | 0.4301 | 0.4301 | 0.4301 | 0.5441 | 0.5441 | 0.5441 |
| all.recall_at_10 | 0.690 | 0.7133 | 0.7133 | 0.7133 | 0.7739 | 0.7739 | 0.7739 |
| cross_language.recall_at_1 | 0.060 | 0.0875 | 0.0875 | 0.0875 | 0.1463 | 0.1463 | 0.1463 |
| cross_language.recall_at_10 | 0.210 | 0.2375 | 0.2375 | 0.2375 | 0.3537 | 0.3537 | 0.3537 |

Denominators: `{"heldout": {"DE": {"n": 120}, "DE_to_EN": {"n": 41}, "EN": {"n": 141}, "EN_to_DE": {"n": 41}, "all": {"n": 261}, "cross_language": {"n": 82}}, "validation": {"DE": {"n": 160}, "DE_to_EN": {"n": 50}, "EN": {"n": 119}, "EN_to_DE": {"n": 30}, "all": {"n": 279}, "cross_language": {"n": 80}}}`.

### Vendors

| Cohort / metric | Frozen floor | Validation HF | Validation ggml fp32 | Validation q8 | Held-out HF | Held-out ggml fp32 | Held-out q8 |
|---|---:|---:|---:|---:|---:|---:|---:|
| DE.recall_at_1 | 0.980 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| DE.recall_at_10 | 0.980 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| EN.recall_at_1 | 0.980 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| EN.recall_at_10 | 0.980 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| all.recall_at_1 | 0.980 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| all.recall_at_10 | 0.980 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| other.recall_at_1 | 0.980 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| other.recall_at_10 | 0.980 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

Denominators: `{"heldout": {"DE": {"n": 95}, "EN": {"n": 19}, "all": {"n": 143}, "other": {"n": 29}}, "validation": {"DE": {"n": 113}, "EN": {"n": 14}, "all": {"n": 143}, "other": {"n": 16}}}`.

### Gleif

| Cohort / metric | Frozen floor | Validation HF | Validation ggml fp32 | Validation q8 | Held-out HF | Held-out ggml fp32 | Held-out q8 |
|---|---:|---:|---:|---:|---:|---:|---:|
| all.auc | 0.680 | 0.7088 | 0.7088 | 0.7092 | 0.6986 | 0.6986 | 0.6988 |
| other_alias.auc | 0.860 | 0.8875 | 0.8875 | 0.8875 | 0.7224 | 0.7224 | 0.7235 |
| rename.auc | 0.660 | 0.6859 | 0.6859 | 0.6863 | 0.6931 | 0.6931 | 0.6931 |

Denominators: `{"heldout": {"all": {"negative": 69, "positive": 69}, "other_alias": {"negative": 69, "positive": 13}, "rename": {"negative": 69, "positive": 56}}, "validation": {"all": {"negative": 88, "positive": 88}, "other_alias": {"negative": 88, "positive": 10}, "rename": {"negative": 88, "positive": 78}}}`.

## Verdicts

| Backend | Validation | Held-out absolute and parity gates | Failed held-out criteria |
|---|---|---|---|
| f32 | PASS | FAIL | gleif.other_alias.auc: 0.7224 < 0.8600; materials.DE_to_EN.recall_at_1: 0.0976 < 0.1200 |
| hf | PASS | FAIL | gleif.other_alias.auc: 0.7224 < 0.8600; materials.DE_to_EN.recall_at_1: 0.0976 < 0.1200 |
| q8 | PASS | FAIL | gleif.other_alias.auc: 0.7235 < 0.8600; materials.DE_to_EN.recall_at_1: 0.0976 < 0.1200 |

q8 relative recall@10 maximum drop: **0.000000**. q8 is **not eligible to ship under these gates**, even if relative parity passes. Keep fp32 as the owner-selected default candidate; failures remain visible for phase 2.

q6_K: **unsupported for 384-column rows**, confirmed by both shared packer and adapter rejection tests. The authorized q8 fallback was evaluated instead. Padding to 512 plus slicing/metadata work is estimated at 2–4 engineering days; native partial blocks at 5–10. Padded q6 would take 420 bytes/row versus q8’s 408, so it offers no size benefit here. No adapter changes were made.

## Artifacts and reproducibility

Two independent exports have identical SHA-256 for all 12 artifacts, including the manifest. The q8 file changes one table; all 196 other tensors are bit-identical fp32. Source and output manifests pin bytes. Artifacts remain under `~/.cache/anofox-text-embed/`.

| Artifact | Bytes | Decimal MB |
|---|---:|---:|
| f32.safetensors | 470,069,288 | 470.069 |
| q8.safetensors | 188,027,552 | 188.028 |
| graph.onnx | 199,363 | 0.199 |
| tokenizer.json | 17,082,730 | 17.083 |

## Indicative throughput and memory

Measured only after quality runs. Four CPU threads, four fixed short texts, two warmup rounds and five measured rounds (20 records); includes tokenization and pooling, excludes model loading. Peak RSS includes model load and process overhead. HF includes its Python/tensor-list overhead. These are host observations, not capacity guarantees. fp32 reads mmap-backed vocabulary rows on demand, while the adapter copies the full packed q8 table during preload. This short vocabulary workload can therefore show higher q8 RSS despite its smaller file; these RSS values are not full-vocabulary memory budgets.

| Backend | Records/s | Peak RSS MiB | Host load before (1/5/15 min) | Host load after |
|---|---:|---:|---|---|
| f32 | 32.88 | 173.2 | 4.82/7.23/6.65 | 4.82/7.23/6.65 |
| hf | 88.97 | 729.5 | 4.63/7.24/6.65 | 4.82/7.23/6.65 |
| q8 | 30.53 | 360.1 | 4.82/7.23/6.65 | 4.82/7.23/6.65 |

Host: Linux-7.3.5-arch1-1-x86_64-with-glibc2.44; 32 logical CPUs.

## Validation and open work

- Release build succeeds with Ninja and parallelism 8; model-enabled C++ contract/parity tests pass, and missing-asset runs WARN skip only model cases. Export/scoring tests pass. `make check-docs`: 342 PASS, 59 EXPECTED-ERROR, 0 FAIL, 0 STALE.
- Phase 2 must integrate with the merged shared runtime and preserve canonical-row determinism. Native batching would need a separate exact-invariance solution before replacing this policy.
- Evaluate Linux/macOS/Windows and both DuckDB versions before distribution; this run covers Linux only.
- Poor cross-language material and legal-name-change retrieval requires a product decision, reranking or a separately frozen future experiment. Do not reuse this held-out split for tuning.
- Model card declares MIT; upstream supplies no separate checkpoint LICENSE/NOTICE. The included LICENSE retains the Microsoft unilm MIT notice; training-corpus rights/provenance remain as documented upstream.

Evidence: [gates](gates.json), [validation](embed-validation.json), [held-out](embed-heldout.json), [single-use protocol](embed-heldout-protocol.json), [reproducibility](embed-export-reproducibility.json), [artifact audit](embed-artifact-audit.json), [benchmark](embed-benchmark.json).
