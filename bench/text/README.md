# GLiNER2 unit-period follow-up results

**Historical rule1 results below.** The current implementation is rule2 (written
abbreviation periods, with no continuation test). Only validation has been run
for rule2; see [its new protocol](rule2-protocol.md). No fresh gate verdict exists
until the orchestrator authorizes the separate once-only evaluation.

The optional unit-abbreviation period rule was frozen after validation and then
evaluated exactly once per held-out variant. **It changes zero validation or
held-out predictions on these fixtures.** All F1 values below are consequently
unchanged from [before rule](before-rule/quality.md). Development stopped after
this failed gate; no rule, list, model, threshold or gate was adjusted afterwards.

**Do not release either candidate under these gates.** English held-out exact F1
is 0.892610 for PyTorch/ggml fp32 and 0.891837 for ggml q8, below the frozen 0.90
floor. German passes its 0.78 floor (0.869738 / 0.868848). The floors were derived
from validation only, before held-out scoring, and have not been relaxed.

q8 passes its additional relative checks: held-out exact F1 drops are 0.000772
EN and 0.000891 DE, each below 0.01. Exact span-tuple agreement is 99.8835%
overall (99.8254% EN, 99.8834% DE), above 98%. Agreement is the minimum of
precision and recall against fp32, excluding confidence differences. The shared
absolute quality failure still blocks q8 distribution.

## Evidence

- [rule-protocol.md](rule-protocol.md) and [rule-protocol.json](rule-protocol.json):
  final rule/list, validation scores, source/binary hashes and the pre-run freeze.
  Rule SHA-256: `c03165510119e2e1c8374b37ea5c08618d23e38e76d7861a2991c6acde498f4b`.
- [rule-run.json](rule-run.json): one successful held-out launch per mode,
  captured protocol hashes, timestamps and output/log hashes.
- [rule-impact.json](rule-impact.json): zero changed span tuples in either split
  for either variant; fresh raw parity measurements remain within the fp32 bound.
- [rule-validation.json](rule-validation.json): all validation-only scores recorded
  before held-out. Raw upstream PyTorch spans receive the same C++ pass as ggml;
  raw logits and pre-rule decoded spans are still independently parity-checked.
- [quality.md](quality.md): all three backends, validation/held-out/unseen cohorts,
  every language and label, exact and relaxed F1, before/after comparison tables,
  and boundary weakness slices. The old metrics/verdict remain under `before-rule/`.
- [f1.csv](f1.csv): 540 metric rows with unrounded F1, precision, recall and counts.
  The three `*-metrics.json` files also include the fixture SQL scorer's output
  and concrete weakness examples.
- [gates.json](gates.json): frozen criteria and validation prediction/fixture hashes.
- [verdict.json](verdict.json): absolute and relative decisions, agreement counts,
  end-to-end span equality and crossing-span coverage.
- [parity.json](parity.json): 440 notes / 582 windows; all 6,393 final fp32 spans
  identical to upstream PyTorch. Maximum span sigmoid error 3.63011e-5 and count
  sigmoid error 5.60777e-6 (both below 1e-4). The q8 maximum span error is 0.154944;
  568/582 windows have identical decoded spans before merging.
- [benchmark.json](benchmark.json): warm, four-thread, batch-one throughput/RSS
  **before rule**, retained without rebenchmarking. PyTorch: 1.820 notes/s, 2,954,076 KiB RSS;
  ggml fp32: 1.886 notes/s, 668,884 KiB; ggml q8: 2.648 notes/s, 858,012 KiB.
  Other work was active on the shared host; these are local observations.
- [export-reproducibility.json](export-reproducibility.json): two independent
  exports, identical hashes, final artifact sizes and provenance. Weight files:
  fp32 1,223,657,904 bytes; q8 368,236,648 bytes. Shared graph: 927,202 bytes;
  tokenizer: 16,337,353 bytes. Artifacts are optional local downloads, never bundled.

## Long-note and boundary limitations

All actual GLiNER window-crossing gold spans are fully covered by overlap (one
validation, three held-out). Of the three held-out spans, fp32 extracts two
exactly; the remaining model error is also present in PyTorch. The separate
fixture WordPiece sidecar has 24 held-out spans crossing window ends, of which
20 are exact for all three backends (38/46 when also counting overlap-start cuts).
Candidate coverage and oracle parity therefore pass, but perfect gold recall at
window ends does not. The optional unit-period rule has no effect on these
fixtures; no boundary stitching or DN rule was added.

Held-out DN exact recall is 50/140 (35.71%) EN and 11/165 (6.67%) DE. German
`Stck.` exact recall is 1/99 (1.01%) although all 99 match at relaxed overlap.
For `Stk` followed by a sentence period, exact recall is 45/45 fp32 and 44/45 q8.
There are no held-out `St.` examples. Annotation bounds distinguish abbreviation
periods from sentence punctuation; see the quality report before considering a
unit-boundary adjustment.

Reproduce using [the exporter README](../../tools/export_text/gliner2/README.md).
Build/test evidence and remaining regression-check limitations are in
[the checkpoint record](../../.codex-commits.md). No SQL integration, uploads or
commits are part of this phase.
