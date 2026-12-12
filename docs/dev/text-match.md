# BGE-large text matching

Current product scope: separate optional ~2.24 GB BGE-large fp32 download for
vendor/company names and same-language text. Catalogue mapping does not use it.
Cross-language first hits were 52% and 55% on heldout2; that verdict remains FAIL.
The material candidate experiments below are historical evaluation evidence,
not the mapping product design.

The sole/default optional match model is `BAAI/bge-reranker-large`, revision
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
These validation numbers predate the freeze; the immutable heldout2 FAIL is reported below.

See [export instructions](../../tools/export_text/bge_large/README.md) and
[SQL contract](../api/12-text.md#text_match_score). The pure layer supports rejecting
truncation; SQL always keeps the first 254 tokens per side. Catalogue mapping
does not use BGE-large. Identity checks use the maximum of the two argument orders.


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

Throughput, peak RSS and k=10/k=50 per-row costs are deferred by owner instruction while other builds run. The prepared runner checks load1 <4 and records a skip otherwise; no throughput claim is made.

Vocabulary-only q8_0 is rejected by the frozen parity gate: small-set score error
0.003142832546 exceeds the frozen 0.001 limit. Fp32 remains the only shipped
precision. The interrupted full q8 validation run will not be restarted. This
decision was recorded before heldout2 access. Throughput is deferred by owner
instruction while other builds run.

Incremental evaluation now saves raw HF scores, E5 vectors and ggml logits in
atomic, fsynced batch checkpoints. Resume attempts are logged and bound to input,
model and executable hashes. Completed pairs are restored without inference.
The split has no catalogue of its own; queries run against the shared
`materials_catalogue.csv`.

Heldout2 verdict: **FAIL** ([full floor table and diagnostics](../../bench/text/heldout2.md),
[machine-readable evidence](../../bench/text/match-heldout2.json)). BGE-large ggml
fp32 and HF have exactly equal quality metrics. Both fail EN→DE top-1 at
37/71 = 0.5211267606 (95% Wilson CI 0.4068599735–0.6332247609; floor
0.5466666667) and DE→EN at 50/91 = 0.5494505495 (CI
0.4472928937–0.6476023147; floor 0.70). All remaining quality floors pass;
DE top-1 is exactly 0.85.

Score parity passes: maximum absolute score error 0.0000402116273 versus 0.001
(raw-logit error 0.000413417816). Strict complete-ranking identity **fails**:
538/540 lists match. The differences occur at ranks 42/43 and 23/24; all 540
top-1 candidates match HF. No tolerance or tie-breaking change was made.

E5-small candidate recall@50 is 1.0 for EN (n=260), 0.9928571429 for DE (n=280),
1.0 for EN→DE (n=71), and 0.9780219780 for DE→EN (n=91). Overall it is
0.9962962963 (n=540). The frozen evaluation excludes 60 no-match queries.
GLEIF alias AUC is 1.0; diagnostic rename/all-pairs AUC is 0.7829371817 /
0.8337018730. Counts and token-overlap diagnostics are in the full report.

Throughput and per-row costs remain unmeasured in this follow-up. The prepared
quiet-host command is documented in the [export README](../../tools/export_text/bge_large/README.md).


The separately proposed `text_match_v2` gate scopes acceptance to names and
same-language text. Its reserved split remains closed until a freeze commit and
separate owner go. The saved-heldout2 swap-rule replay is a software test only:
540/540 first hits match; both inversions have HF gaps below 0.002. It does not
replace the heldout2 FAIL or apply new quality floors to that split. Evidence:
[swap-rule software test](../../bench/text/match-v2-swap-rule-test.json).
