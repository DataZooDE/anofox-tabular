# Task 19: frozen abstaining result

No product-kind mechanism is admitted. The frozen result applies no additional cap; it retains the existing material comparison and attribute rule. This is a negative development finding, not a successful generalising detector. Independent blind probes remain with the orchestrator.

## Frozen configuration
`{"tau": 0.6, "mu": 0.2, "enabled": [], "positive_residual": 0.0, "partof_cap": 0.25, "role_cap": 0.6, "status": "frozen abstaining baseline; no mechanism admitted", "model_revision": "a9cb5338491faf32b73dd17b714a31821c021bbf", "source_sha256": "aa1efe5f0798207471dd6eba72a79e40ead503b8c932b7d96515f87a75c1f25b"}`

SHA-256 of frozen-parameters.json: `bc68ba755e6a99d67a7a62f88a2ef6d5e18dfd7afe613087d005d8952c265300`

The cap constants .25/.60 and margin .20 are inactive placeholders in the abstaining configuration, not successfully calibrated constants. The highest duplicate-only threshold passing the residual gate is .60. No negative labels select this threshold. All 1,632 positives (960 original same-language, 192 cross-language, 480 new hard positives) have empty residuals at this setting. Higher thresholds are recorded in evaluation.json. The residual substrate loses discrimination; there is no evidence this implementation solves generalisation.

## Method and limitations

Granite HF fp32 token vectors and token-in-context role/plain-product margins; DuckDB built-in Jaro-Winkler >= .9; prefix/consonant matching for >=3-character abbreviations. Casefold, remove digit-bearing attributes, align verbatim shared tokens (including series), then pair-conditioned compound splitting. Many-to-many token alignment supports expanded phrases. The small inherited KR/Kreisel normalization is explicit in the source. This remains a heuristic, not a full morphological parser. Unknown embeddings do not align. No vocabulary from the secondary probes was added.

Compound and one-sided closed-role evidence plus experimental Granite-margin evidence are separate diagnostics. No diagnostic mechanism is enabled. In particular a broad token-prototype margin is not sufficient proof of role asymmetry. This failure must not be hidden by choosing a threshold on negatives or weakening zero-loss admission.

## Guards and evaluation

Initial import failure, then required compound guard failure, then green after pair-conditioned compound handling repair. Two guard test functions pass; the eight named historical typo/abbreviation rows separately have zero fires (historical-guards.json). Uppercase, reordered attributes and suffix-head duplicate protections are tested. Guard success without semantic alignment does not establish an admitted semantic rule.

Leave-one-family-out excludes each entire family across both languages and cohorts. All 38 families accounted for: 34 with scored rows evaluated; four undecidable-only families excluded from binary metrics (their exclusion leaves training unchanged); legacy rows remain development training support. Re-select alignment on remaining positive rows only. See evaluation.json for each fold, row/template support and capped-positive counts. These are development diagnostics, not the independent exam.

| Language | Cohort | Rows | Templates | Positives | Newly capped positives | Negative detections |
|---|---|---:|---:|---:|---:|---:|
| DE | a | 225 | 45 | 0 | 0 | 0 |
| DE | b | 320 | 64 | 0 | 0 | 0 |
| DE | c | 240 | 48 | 240 | 0 | 0 |
| DE | legacy | 2208 | 13 | 480 | 0 | 0 |
| DE_EN | legacy | 192 | 1 | 192 | 0 | 0 |
| EN | a | 225 | 45 | 0 | 0 | 0 |
| EN | b | 320 | 64 | 0 | 0 | 0 |
| EN | c | 240 | 48 | 240 | 0 | 0 |
| EN | legacy | 2208 | 13 | 480 | 0 | 0 |

The separate 40 identical-text/different-MTART rows are outside binary AUC. An abstaining text rule cannot resolve them. No new score AUC is claimed: this experiment measures conflict activation and retains the previous score unchanged. Twenty diagnostic examples are in examples.json.

## Policy questions

1. One-sided role on otherwise identical product text: should this be procurement identity (soft cap) or tolerated omission? The development cohort stipulates separate procurement identity, not a universal language rule. Recommend report-only role evidence unless the caller explicitly requests procurement identity.
2. Pumpenaggregat versus Pumpe: assembly extent may differ but cannot be assumed from this pair alone. Recommend abstention without explicit component evidence.
3. Replacement pump versus Pump: replacement describes a role, and the replacement can be a complete pump. Recommend distinguish role evidence from part-of evidence, and abstain by default.

Concrete fixture examples follow; the labels are development procurement labels, not owner policy decisions:
- replacement: `REPL. PUMP MODULE VARO DN40 PN16 GG25` / `Replacement pump module VARO DN40 PN16 GG25` (D3KP00001, match=true).
- ersatzteil: `Ersatzteil für Pumpenbaugruppe VARO DN40 PN16 GG25` / `Pumpenbaugruppe VARO DN40 PN16 GG25` (D3KP00039, match=false).
- pumpenaggregat: `Wellenhülse f. Pumpe VARO DN65 PN40 GG25` / `Kreiselpumpenaggregat VARO DN65 PN40 GG25` (D3KP00007, match=false).

Secondary task18 probes remain unscored and hash-frozen as authorized. No blind probes, commits, uploads or product code changes.

At tau=.60, each mechanism has zero positive and zero negative activations for every tested mu (0,.05,.10,.15,.20), as recorded in mechanism-admission.json. This is alignment collapse, not useful zero-loss detection.
