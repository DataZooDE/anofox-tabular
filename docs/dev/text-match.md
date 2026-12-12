# BGE-large text matching

The sole/default reranker is `BAAI/bge-reranker-large`, revision
`55611d7bca2a7133960a6d3b71e083071bbfc312` (MIT), using fp32 weights.
The runtime delta through `521fd6a` (PR #159) was applied onto the lane's `45bc608`
base, retaining the fixture update and local match work. No commits or uploads.

The 44-pair HF parity set covers vendor/GLEIF, EN/DE materials, empty inputs,
longest-first/half-budget truncation, and swapped order. Direct ggml fp32 passes
at batches 1 and 3; maximum score error is 4.40e-6 and raw-logit error 1.90e-5,
with identical rankings for both material groups. Linear-and-vocabulary q8_0 fails:
score error 0.02760, raw-logit error 0.19743, and only one of two rankings matches.
Consequently q8 is a benchmark candidate only; the registry selects fp32.

A separate real SQL regression exposed automatic q8 conversion in the shared
runtime (maximum score error 0.04368). BGE now explicitly preserves fp32 weights;
NER retains its existing default. Validation uses the spike's validation-only E5
fp32 top-50 candidate lists and compares all ggml scores to its saved HF logits.
This verifies the reranker port, not a new ggml embedding execution.

Owner floors are in `bench/text/gates.json`, under `text_match` only. EN and DE
candidate recall@50 must reach .98 and top-1 .85. Cross-language top-1 floors are
.5466666667 (EN→DE) and .70 (DE→EN). GLEIF alias AUC and every available two-class
vendor country/language cohort AUC must reach .95. Rename/all-pair GLEIF AUC and
zero-overlap counts are diagnostic. All floors pass; see [the validation gate table](../../bench/text/validation.md).
Across 16,362 validation pairs the maximum score error is 5.69556e-6 and raw-logit
error 8.96454e-5. All 279 complete material rankings match HF. Every reported
quality metric is exactly equal to the spike reference.
No held-out rows are opened or scored; the owner's freeze commit is still required.

See [export instructions](../../tools/export_text/bge_large/README.md) and
[SQL contract](../api/12-text.md#text_match_score). The pure layer supports rejecting
truncation; the SQL signature does not yet expose that option. The mapping design's
general symmetry proposal also needs reconciliation with the owner's ordered
spike harness before implementing mapping SQL (`top_k := 50`, `rerank := true|false`).


Validation material top-1: EN 106/119 (89.08%), DE 145/160 (90.625%), EN→DE
17/30 (56.67%), DE→EN 36/50 (72%). E5 candidate recall@50 is 100% in every
cohort. Vendor AUC is .995949 overall; the lowest available country/language
cohort is CZ/CS at .984694. PL has no positive pairs, so its AUC is unavailable.
GLEIF alias AUC is .994318; rename AUC .836538 and all-pair AUC .854468 are
diagnostic. Counts and unavailable mixed-country cohorts are in the full report.

Two independent exports have identical manifests and artifact hashes. Weight
sizes are 2,239,662,508 bytes fp32 and 597,476,788 bytes q8_0. The ONNX graph is
480,810 bytes and tokenizer 17,098,107 bytes. q6_K was not evaluated in this
BGE-only phase. The [parity evidence](../../bench/text/parity.json) records the
small set, SQL regression, candidate rejection and reproducibility check.

Material evaluation covers the spike's 279 matched queries. Its 30 no-match queries
are excluded; no catalogue rejection threshold is calibrated in this phase.

Quiet-host throughput, peak RSS and k=10/k=50 per-row costs remain pending at this
report checkpoint. Ambient activity has stayed above the benchmark's two-core
limit, with additional contention bursts. No timing is accepted under the owner's
quiet-host-only requirement. The runner waits automatically; after all 12 accepted
measurements, `render_benchmark.py` writes the cost/RSS table and raw observations.
