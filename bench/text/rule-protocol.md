# Frozen unit-period rule protocol

Frozen UTC: `2026-12-11T18:52:18.587878+00:00`. New held-out inference has not started.

## Final rule and reviewed list

Postprocess(original_text, merged_spans, extend_unit_periods = true).

Case-fold the exact `unit` span and require membership in this closed list:

`stck, stk, st, pck, pkt, ktn, kart, fl, rl, btl, gb, pcs, pc, pkg, ctn, ea, qty`.

Original following byte must be period. After it, skip only tab or Unicode Zs without crossing any other whitespace. Accept comma, semicolon or colon; or accept Unicode Ll or Nd only if at least one horizontal whitespace character was skipped. Reject all other continuations and end-of-text.

Increase eligible end by one original UTF-8 byte; retain label, start and confidence; repeat per-label greedy Merge. Apply once after window merging against the full note. Flag false returns input spans unchanged.

No DN rule, SI-symbol expansion, model changes, threshold changes or gate changes.

The list is the owner-supplied general EN/DE commerce vocabulary, reviewed independently of fixture surfaces: Stück; Packung/Paket; Karton; Flasche; Rolle; Beutel; Gebinde; piece(s); package; carton; each; quantity. It was not derived from held-out data. Sources: [Duden D1/D2](https://www.duden.de/sprachwissen/rechtschreibregeln/abkuerzungen) for written-abbreviation periods versus SI symbols, and [CBP ACE CATAIR Appendix B](https://www.cbp.gov/sites/default/files/2024-11/ACE%20CATAIR%20Appendix%20B_15Oct2024_508.pdf) for PC/PCS/PKG commerce usage. Periods are accepted when already present, not prescribed for trade codes.

This is a conservative continuation heuristic, not complete sentence segmentation. Uppercase German nouns are intentionally ambiguous; lowercase sentence starts can still be misclassified. Newline/CR/Unicode line separators, end-of-text, uppercase starts, quotes, and ellipses fail the continuation test. Domain and decimal fragments without separating whitespace fail it too.

## SHA-256 commitments

Rule SHA-256: `c03165510119e2e1c8374b37ea5c08618d23e38e76d7861a2991c6acde498f4b`.
Computed from the `rule` object in `rule-protocol.json` as UTF-8 JSON with sorted keys, compact separators, ensure_ascii=False and no trailing newline.

Implementation (`src/anofox_text_extract.cpp`): `859c90a90bb8a91983e221a7bae735438200a2fb29e42c8a105444a2177cd359`.

Unchanged gates: `264356ac6c575e72d294533696e7d3302a8aad7475ef87cf47b89fe0e9602be4`.

The machine-readable protocol also freezes the header, C++ test/runner, binary, scorer, once-only runner, validation evidence, model manifest and prediction hashes. The run ledger will record this protocol and Markdown hashes before launching either model.

## Validation only

210 validation notes. One validation inference pass per ggml mode. Threshold 0.5. All per-label validation scores and prediction hashes are in [rule-validation.json](rule-validation.json).

| Backend | Language | Exact before | Exact after | Relaxed before | Relaxed after |
|---|---|---:|---:|---:|---:|
| pytorch | EN | 0.954783748 | 0.954783748 | 0.959370904 | 0.959370904 |
| pytorch | DE | 0.836203985 | 0.836203985 | 0.940222898 | 0.940222898 |
| ggml-f32 | EN | 0.954783748 | 0.954783748 | 0.959370904 | 0.959370904 |
| ggml-f32 | DE | 0.836203985 | 0.836203985 | 0.940222898 | 0.940222898 |
| ggml-q8 | EN | 0.954754098 | 0.954754098 | 0.959344262 | 0.959344262 |
| ggml-q8 | DE | 0.838230328 | 0.838230328 | 0.940898345 | 0.940898345 |

Validation scores are unchanged. Inspection was restricted to validation: the remaining St./Stk. boundary errors include capitalized German nouns and sentence punctuation. The conservative test retains those bounds. No candidate list or rule was tuned using new held-out predictions. Raw fp32 parity remains 273/273 windows, maximum span sigmoid error 3.63011e-5; q8 is 264/273 windows before post-processing.

## Single held-out evaluation plan

One new ggml run per mode after this freeze, no retries or rule iteration after seeing results. Reuse pinned upstream raw goldens; apply the same C++ rule to oracle spans in the fp32 run. Score each backend once. Earlier baseline measurements were already known.

Use `rule_gate.py` with the staged model, cached original held-out goldens, and the evaluation directory. Its exclusive `heldout-run.json` ledger prevents a second launch. The fp32 oracle sidecar contains upstream PyTorch spans passed through the same deterministic C++ rule. The original raw golden logits/spans remain independently checked. Frozen floors remain EN 0.90 / DE 0.78; q8 additionally needs at most 0.01 F1 drop per language and at least 98% overall prediction agreement. Stop and report after that run even if a gate fails. This protocol will not be edited after held-out results; outcomes belong in verdict.json and rule-run.json.
