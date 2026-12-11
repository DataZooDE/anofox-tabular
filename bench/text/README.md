# GLiNER2 fresh heldout2 gate

**fp32 and q8 pass the frozen gates on heldout2.** One upstream PyTorch oracle
traversal and one ggml run per variant evaluated all 220 notes at threshold 0.5.
No tuning or inference rerun followed. The Duden D2 rule, reviewed abbreviation
list, original protocols and [gates.json](gates.json) remain unchanged.

| Backend | EN exact, off → on | DE exact, off → on | EN relaxed, on | DE relaxed, on |
|---|---:|---:|---:|---:|
| PyTorch / ggml fp32 | 0.851852 → 0.905615 | 0.772714 → 0.864421 | 0.930108 | 0.908576 |
| ggml q8 | 0.852361 → 0.906157 | 0.772624 → 0.864253 | 0.930663 | 0.908371 |

The exact F1 floors are EN 0.90 and DE 0.78. q8 agreement with fp32 is
99.5812% overall (EN 99.6552%, DE 99.4035%), above 98%. Agreement is the minimum
of precision and recall over exact label/start/end tuples, excluding confidence.
The q8 F1 drop is −0.000541 EN (an improvement) and 0.000168 DE, each ≤ 0.01.

fp32 matches upstream decoded spans with the rule both off and on. All 302 raw
windows match; maximum sigmoid errors are 0.0000274846 for spans and
0.00000408842 for counts, within 0.0001. q8 matches 279/302 raw windows; its
maximum span/count errors are 0.177256 / 0.0212083. q8 is assessed by the frozen
quality/agreement gates, not the fp32 numerical tolerance.

## Diagnostic results and remaining gaps

Unseen-surface exact F1 with the rule on is EN/DE 0.914729 / 0.866001 for
PyTorch and fp32, and 0.915756 / 0.867080 for q8. The unseen lexicon contains
validation gold only, matched by label and exact UTF-8 surface.

Written-unit abbreviation exact recall changes from 0/117 to 90/117 (76.92%)
in EN, and from 2/164 to 164/164 (100%) in DE, for all three backends.
The frozen-list subset reaches 100% in both languages. The 27 remaining EN
examples are `ctns.`, outside the frozen list. No list change was made.
DN exact recall is 54/57 (94.74%) EN and 59/73 (80.82%) DE for PyTorch/fp32;
q8 reaches 55/57 (96.49%) EN and the same 59/73 DE. The period rule has no
DN effect; no diameter rule was added. These diagnostics are not gates.

See [quality.md](quality.md) for all per-language/per-label exact and relaxed F1,
unseen-surface tables, DN recall and abbreviation recall, paired rule off/on for
each backend. Off metrics use the same inference run's raw merged spans.

## Audit evidence

- [rule2-protocol.md](rule2-protocol.md) and [rule2-protocol.json](rule2-protocol.json):
  unchanged validation-only freeze and reviewed rule/list.
- [rule2-run.json](rule2-run.json): owner-pinned fixture hashes verified before
  inference, original frozen hashes, observation-only runner amendment, one launch
  per backend, output/log hashes, reporting correction and final verdict.
- [rule2-heldout2-run.json](rule2-heldout2-run.json): exclusive once-only claim.
- [verdict.json](verdict.json): absolute, relative and parity decisions.
- [heldout2-metrics.json](heldout2-metrics.json) and [heldout2-f1.csv](heldout2-f1.csv):
  complete counts and 720 F1 rows. All six backend/rule combinations pass the
  fixture SQL exact-score cross-check for overall and unseen cohorts.

Both frozen fixture files were read from the main worktree, without copying them
here. The runner's sole change saves raw merged spans alongside rule-on output;
its original and amended hashes are explicitly recorded. An initial reporting
attempt stopped on a SQL column-name mismatch before writing a verdict. The
mapping was corrected to derive predicted/expected totals from tp/fp/fn; scoring
then completed from the same saved predictions. No inference was repeated.

## Historical evidence

The original heldout rule1 gate failed; [rule-run.json](rule-run.json),
[rule-impact.json](rule-impact.json), [rule-validation.json](rule-validation.json),
[f1.csv](f1.csv), and the original backend metrics remain historical evidence.
The old quality report is retained in Git; [before-rule/](before-rule/) contains
the earlier baseline. No old heldout evaluation was run during this task.

[benchmark.json](benchmark.json) remains the earlier four-thread warm benchmark,
not a fresh heldout2 measurement: PyTorch 1.820 notes/s and 2,954,076 KiB peak RSS;
fp32 1.886 notes/s and 668,884 KiB; q8 2.648 notes/s and 858,012 KiB.
[export-reproducibility.json](export-reproducibility.json) records identical
independent exports: fp32 weights 1,223,657,904 bytes; q8 368,236,648 bytes;
shared graph 927,202 bytes; tokenizer 16,337,353 bytes. Artifacts remain optional
local downloads, never bundled. Nothing was uploaded or committed.
