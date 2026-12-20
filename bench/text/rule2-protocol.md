# Rule2 protocol: written unit-abbreviation periods (Duden D2)

Frozen UTC: `2026-12-11T20:39:24.464250+00:00`.

**Validation only. No old heldout or fresh split was evaluated.** The new runner is prepared, not invoked. No rule2 gate verdict exists. Old `rule-protocol.md`/`.json` remain unedited historical evidence.

## Final rule and reviewed list

Postprocess(original_text, merged_spans, extend_unit_periods = true).

`stck, stk, st, pck, pkt, ktn, kart, fl, rl, btl, gb, pcs, pc, pkg, ctn, ea, qty`.

Exact unit label; complete case-folded span text is in the reviewed closed list; next original byte is ASCII period. No continuation, sentence, capitalization, URL or decimal context test.

Always extend end by exactly one existing period byte, including at sentence end, before uppercase nouns, newlines or another period. Retain label/start/score; repeat per-label greedy Merge after all windows. False flag returns spans unchanged.

SI symbols are not in the list. Non-unit labels, unlisted text, already-included periods and missing periods are unchanged. No DN rule, model, threshold or gate change.

The 17 entries are unchanged from the previously reviewed owner-supplied EN/DE commerce list; none were learned from any fixture split. Meanings include Stück, Packung/Paket, Karton, Flasche, Rolle, Beutel, Gebinde, piece(s), package, carton, each and quantity. The owner explicitly replaced the conservative continuation heuristic with this unconditional written-abbreviation policy. Existing source references remain in the C++ constant and development documentation. Ambiguous forms rely on the model label; a URL or decimal with a non-unit label is untouched, but the rule does not repair a misclassified unit span.

## SHA-256 commitments

Rule SHA-256: `110904118f9aefdbd37ba1adce54665ffe87f00ba779cbcf9393e2010ea15fcb`.
Hash definition: UTF-8 JSON of the `rule` object in rule2-protocol.json, sorted keys, compact separators, ensure_ascii=False, no trailing newline.

Implementation (`src/anofox_text_extract.cpp`): `b4c95947e3746abf1be701775fe358627e90e75e02a7882a0e60a4772fcc55b7`.

Unchanged gates: `264356ac6c575e72d294533696e7d3302a8aad7475ef87cf47b89fe0e9602be4`.

The JSON also freezes the header, C++ test/runner, binary, future runner and helpers, scorer, oracle generator, validation evidence, model manifest and validation prediction/input hashes.

## Validation results

210 validation notes only, using the staged fp32/q8 graphs and existing validation oracle tensors. PyTorch rows mean upstream raw oracle spans passed through the same deterministic C++ rule; raw graph parity is checked independently. The fp32 post-processed spans equal the oracle on all 210 notes. All per-label scores and exact counts are in [rule2-validation.json](rule2-validation.json). Before means the conservative rule1 validation result.

| Backend | Language | Exact before | Exact rule2 | Relaxed before | Relaxed rule2 | Unit exact before | Unit exact rule2 |
|---|---|---:|---:|---:|---:|---:|---:|
| pytorch | EN | 0.954783748 | 0.944298820 | 0.959370904 | 0.959370904 | 1.000000000 | 0.931034483 |
| pytorch | DE | 0.836203985 | 0.924012158 | 0.940222898 | 0.940222898 | 0.420353982 | 0.995575221 |
| ggml-f32 | EN | 0.954783748 | 0.944298820 | 0.959370904 | 0.959370904 | 1.000000000 | 0.931034483 |
| ggml-f32 | DE | 0.836203985 | 0.924012158 | 0.940222898 | 0.940222898 | 0.420353982 | 0.995575221 |
| ggml-q8 | EN | 0.954754098 | 0.944262295 | 0.959344262 | 0.959344262 | 1.000000000 | 0.931034483 |
| ggml-q8 | DE | 0.838230328 | 0.926038501 | 0.940898345 | 0.940898345 | 0.420353982 | 0.995575221 |

The new policy improves German exact F1 but reduces English exact F1 on validation. Relaxed F1 is unchanged. The owner-defined semantics and reviewed list were not adjusted to remove this tradeoff. Threshold stays 0.5 and frozen floors stay EN 0.90 / DE 0.78; validation results are not a fresh-split gate result.

Raw validation parity: fp32 273/273 identical windows, maximum span sigmoid error 3.63011e-5 and count error 4.84162e-6. q8 264/273 identical raw windows, maximum span sigmoid error 0.154944 and count error 0.0256718.

## Deferred fresh-split run

Do not invoke the runner until the orchestrator explicitly authorizes the new split. `rule2_gate.py` requires `--split`, `--notes`, `--goldens`, `--assets` and `--run-dir`. It rejects `heldout` and `validation`. Its goldens must carry the exact requested split tag and matching source hash, record IDs and text. The oracle generator supports a future explicit split name, but no fresh oracle has been generated here.

After authorization, the runner will check frozen hashes and exclusively create `bench/text/rule2-<split>-run.json` before launching one fp32 and one q8 evaluation. Its ledger is separate from rule1 and cannot be bypassed by choosing another output directory. Failed or partial runs retain the claim. Guard unit tests used only synthetic temporary files; the runner entry point has not been executed. Fresh-split scoring must use its actual name, not relabel old data or rerun legacy heldout.
