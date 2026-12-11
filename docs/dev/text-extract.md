# GLiNER2 extraction preparation (Lane C, phase 1)

This phase adds no SQL function, model registry entry or setting. The owner chose
`fastino/gliner2-multi-v1` at revision
`ce747d79a8e362d3dee0b0b26d1201f7f1a8615a`, Apache-2.0, as an optional download.
Artifacts stay in local staging until reviewed. They are never bundled.

`src/include/anofox_text_extract.hpp` exposes pure preprocessing/decoding helpers.
They use the existing Unigram tokenizer and never load a runtime or download a
model. The adapter uses the checkpoint's maximum span width of eight words and a
512-subword total budget. The maximum number of unique labels is 32; a long schema
can exhaust the token budget earlier. Duplicates retain first occurrence and
labels retain their spelling. NULL handling belongs to the later SQL binder.

The splitter reproduces GLiNER2 2.2.0's Python regex: URLs, email addresses,
mentions, Unicode word/mark/joiner runs with hyphen continuations, then individual
non-whitespace characters. Unicode 15 property and lowercase tables are generated
by `tools/export_text/gliner2/unicode_tables.py` under Python 3.12. Lowercasing
includes dotted I and contextual final sigma. Original byte offsets are retained;
neither NFC normalization nor NFKC normalization is applied to source offsets.

Each schema slot is tokenized separately, without CLS/SEP:
`( [P] entities ( [E] label ... ) ) [SEP_TEXT]`, followed by individually tokenized
lowercase words. Only structural slots contribute schema gather indices. The
upstream processor appends a final period unless the raw input ends in `.`, `!`
or `?`. An appended standalone period has a zero-width source range and cannot produce
an empty output span. The URL regex may absorb the period into a URL word; its
end offset is clamped to the original input length. Empty subword encodings raise
an error rather than gathering a different word accidentally. Word embeddings gather the first subword. Span indices are
start-major, width-minor and clamp invalid ends for the graph; decoding excludes
those invalid candidates.

The count head's first argmax is used: class zero abstains, and other classes do
not cap the number of spans. Sigmoid scores at or above 0.5 qualify. Greedy
selection runs separately per label, in descending confidence order, with ties
broken by ascending byte start, end and label. Different labels may overlap.
Output is sorted by byte start, end and label.

## Long notes

Windows contain whole words, reserving the schema and the full subword cost of an appended
period (two for this tokenizer). Their overlap retains at least 64 subwords **and** seven words, so any
representable eight-word span crossing a cut is present in the next window.
Insufficient capacity for progress raises an error instead of truncating. Each
window is independently preprocessed by the upstream processor in the Python
oracle. C++ compares every input tensor against that oracle. Window offsets are
added back before a global confidence-first greedy merge per label; duplicate
spans keep the highest score. No boundary stitching is applied. The optional
unit-period pass below runs once after merging against the entire original note,
so window cuts cannot be mistaken for sentence ends. Synthetic terminal periods
never extend original bytes.

This guarantees candidate coverage, not model correctness at a boundary. The
quality report separately records crossing-span coverage and exact extraction.
The fixture sidecar's BERT WordPiece cuts differ from GLiNER2's actual cuts.

## Export and verification

See [the tooling README](../../tools/export_text/gliner2/README.md) for reproduction.
Source file hashes and package versions are pinned. The exporter checks the
encoder architecture and a fingerprint of every node/attribute/constant in the
audited graph, then validates the Q/K inequality conditions and `[batch,1,1]`
repeat vectors. It rejects any other graph. The 12 self-attention `If` nodes become
identities; the 24 batch-repeat `Tile` nodes become Expand/Reshape sequences.
Changing a dependency or architecture requires a new audit, not updating a hash
blindly. The entity head and all trained parameters are retained.

The q8 candidate uses the shared NER quantizer/layout rules, with q8_0 embedding
and matrix weights and fp32 fallback tensors. safetensors headers are serialized
in sorted order to avoid nondeterministic metadata-map ordering. Two independent
exports must match every artifact SHA-256, including their manifests.

Small validation goldens include word byte ranges, schema tokens, all five input
tensors, raw span/count logits and upstream decoded spans. Larger files are
locally generated. `ANOFOX_TEXT_EXTRACT_FIXTURES` points to the staged model for
optional C++ golden/parity tests; absent assets produce a WARN. Always-on tests
cover the splitter, schema layout, window coverage, count gate, invalid widths,
threshold validation, ties and overlapping labels. The test harness calls
`GgmlExecutor` with inputs built by C++, and requires identical decoded fp32 spans
and maximum sigmoid-probability error at most 1e-4.

## Quality limitations

Validation freezes the threshold and language floors before held-out inference.
The scorer runs the fixture SQL exact scorer and independent maximum one-to-one
matching for relaxed byte IoU ≥ 0.5. Seen/unseen surfaces are label-specific and
measured only against validation notes. Per-language and per-label tables include
all cohorts. Synthetic fixture scores are integration evidence, not estimates of
accuracy on real orders.

Measured per-label/language results are in [the quality report](../../bench/text/quality.md),
with frozen floors in [gates.json](../../bench/text/gates.json) and the acceptance
decision in [verdict.json](../../bench/text/verdict.json). Local CPU measurements
and their workload/host limitations are in [benchmark.json](../../bench/text/benchmark.json).

## Optional unit abbreviation periods

`Postprocess(original_text, merged_spans, extend_unit_periods = true)` is a pure
C++ host operation. Passing `false` preserves the supplied spans exactly. `Decode`
continues to expose raw model bounds; callers apply `Postprocess` once after all
windows have been merged. No SQL setting or registry entry is added.

Only an exact `unit` label is eligible. Unicode case-folding of its original
span must equal one of the reviewed constants `stck, stk, st, pck, pkt, ktn, kart,
fl, rl, btl, gb, pcs, pc, pkg, ctn, ea, qty`. These are German commerce forms for
Stück, Packung/Paket, Karton, Flasche, Rolle, Beutel and Gebinde, and English forms
for piece(s), package, carton, each and quantity. The owner supplied this general
vocabulary; it was not mined from fixtures. Written abbreviations and SI symbols
are distinguished following [Duden D1/D2](https://www.duden.de/sprachwissen/rechtschreibregeln/abkuerzungen);
English PC/PCS/PKG usage is documented in
[CBP's trade abbreviation list](https://www.cbp.gov/sites/default/files/2024-11/ACE%20CATAIR%20Appendix%20B_15Oct2024_508.pdf).
The list accepts prose forms with periods, without prescribing punctuation for
trade codes. `kg`, `mm` and other SI symbols are deliberately absent. Ambiguous
forms such as `gb` rely on the model's `unit` label; this is not a unit parser.

Under the owner's Duden D2 policy, the next original byte must already be a
period, and it always belongs to an eligible written abbreviation. Increase the
span end by exactly one byte, including at sentence end, before an uppercase
noun, before a newline, or before another period. There is no continuation test.
This never inserts punctuation. An already-included period prevents another
extension because the complete span text no longer equals an entry in the list.

URLs and decimals with non-unit labels are unchanged, as are SI symbols, other
labels and all spans when the flag is false. There is no URL/context exception
for text the model has actually labelled `unit` and that matches the list; this
pass does not reclassify model predictions. Scores and start offsets are retained,
and per-label greedy merging preserves the overlap contract. The pass is idempotent.

Rule2 is **validation only** at this stage. Its new commitment and scores are in
[rule2-protocol.md](../../bench/text/rule2-protocol.md) and
[rule2-validation.json](../../bench/text/rule2-validation.json). No old held-out
split or fresh split has been evaluated with rule2. The prepared `rule2_gate.py`
requires an explicit fresh split name and a separately generated oracle with a
matching split tag, source hash, record IDs and text. Its once-only ledger is
separate from rule1 and shared across output directories. It must not be invoked
until the orchestrator authorizes the fresh split.

### Historical conservative rule (not the current implementation)

[The old protocol](../../bench/text/rule-protocol.md), its ledger and the existing
quality/verdict files describe the failed conservative rule committed as 5fe908b.
They remain unchanged as historical evidence, not measurements of rule2.

DN diameters receive **no rule**. Their measured held-out exact recall before and
after the historical conservative rule is 50/140 (35.71%) EN and 11/165 (6.67%) DE, identical for fp32 and q8.
This remains a known model gap, not an offset correction opportunity.

The historical conservative-rule held-out run failed the unchanged English floor: exact
F1 is 0.892610 fp32 and 0.891837 q8 versus 0.90. This conservative rule changes no
validation or held-out prediction on these fixtures. No tuning or second held-out
run followed the failure; [the run ledger](../../bench/text/rule-run.json) records
one launch per variant.

The historical fixture distinguishes abbreviation periods from sentence punctuation:
validation includes `Stk.` and `St.`, while held-out has `Stk` without a period in
its gold bounds, including 45 occurrences followed by a sentence period. Held-out
has no `St.` examples and adds `Stck.`. The report retains these distinctions;
extending every unit over a period would contradict the held-out annotations.
