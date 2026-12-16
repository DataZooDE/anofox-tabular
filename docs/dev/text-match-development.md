# Typed text comparison: development evidence and proposed exam

**Historical task-13 note. Task 14 owner decisions supersede its rule recommendations and
record coverage proposal:** require two jointly filled fields, no .75 coverage threshold;
choose fixed weighted type rules by repeated grouped development CV, not max or plain mean.
See [current selection protocol](text-match-selection.md) and the amended design. Tables
below remain the original ablation evidence; they are not task-14 performance or frozen floors.

Task 13, 2026-12-16. **Research only; no new gate is frozen.** The
[contract](text-models-design.md#lane-b-task-13-typed-comparison-contract) keeps the owner's
single STRUCT, `auto` default, shared Granite embedder and scalar plus records in #162.
The [reuse survey](text-match-survey.md) is separate from the contract.

## Evidence and limits

The spike uses the existing **Round 8 original validation snapshots**, partitioned into
development/check by the existing entity hash. It does not read heldout4, heldout5 or
heldout6 fixtures, rescore a spent exam, or change any old verdict/floor. Check and full
results are reused validation, not independent confirmation. Recommendations below use
development only. The original fixture split documentation describes disjoint business
keys; a fixture-owner attestation of entity-disjointness against the fresh sealed exam is
still required before a freeze. This analysis does not claim to have inspected sealed IDs.

Reproducible outputs:

- [Aggregate JSON](../../bench/text/match-v3/task13-results.json): protocol, hashes, sample
  sizes, scores, absolute/paired intervals and coverage.
- [Complete tables](../../bench/text/match-v3/task13-results.md): every method, development,
  check and full, including GLEIF all-pairs and cross-language materials.
- [Research harness](../../bench/text/match-v3/spike.py) and
  [synthetic tests](../../bench/text/match-v3/test_spike.py). Raw contact fields and pair
  scores stay in the local staging cache, not the repository.

Only nine visible-link alias positives and one no-link alias positive exist in the full
reused validation population; development has eight and one. The alias uncertainty is
substantial. There is no independent customer-pair or person-name validation set in this
run. Customer-like results use the **same validation vendor pairs**, expanded with their
email, phone and address fields. They are a coverage stress test, not a second independent
success. Historical BGE for that proxy is **name-only**; no historical multi-field BGE score
is invented. Dedicated customer/person development fixtures remain a prerequisite for
claims about those use cases.

### Inputs and fixed definitions

The harness explicitly reads `round8/inputs.json`, cached raw Granite/BGE scores and Granite
vectors, `round8/vendor-cohorts.json`, `round3/validation/vendors.csv`, and the frozen
`round6/scoring_rules.py` from the spike checkout. Input and rule hashes are checked against
the existing round freezes. The rule hash is
`7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511`.
No new alias dictionary, exam-derived pattern or learned weight was added.

Visible-link classification reuses `alias_link_reasons` unchanged: nonempty normalized
cores and at least one frozen acronym, legal-form equivalence, shared distinctive token,
or normalized orthographic similarity ≥0.90 reason. The exact token exclusions/expansions
are those in that hashed module. Filter **positive aliases only**; retain all designated
negative pairs. Exclude labelled renames from alias metrics. No-link aliases are labelled
**“not recognisable from the name”**, report-only under the owner's operational rule.
Renames/all-pairs remain diagnostics, not grounds for changing this split.

Granite is `ibm-granite/granite-embedding-278m-multilingual`, revision
`a9cb5338491faf32b73dd17b714a31821c021bbf`, HF CPU fp32, CLS pooling, L2 normalization,
512-token limit, eager attention. The run reused Round 8 scores/vectors and encoded 1,295
additional contact strings with the same local source model, at most eight threads. This
is a formula/quality spike, **not ggml parity evidence**. Implementation must reuse #161
and separately prove the parity gates below.

`C=max(0,cosine)`. JW calls DuckDB **v2.0.1** `jaro_winkler_similarity`, no Python port.
Company operands use the frozen `legal_name_tokens` normalization: NFKC/casefold, reviewed
legal-form expansion, legal and generic tokens retained. The visible-link classifier's
token exclusions are not the JW normalization. General contact JW uses trim/NFC/lowercase.
Granite embeds original strings. Baselines are C, JW, max(C,JW), and mean(C,JW).
Levenshtein does not participate in a max. Identity BGE uses sigmoid of the historical raw
logit and max over its two argument orders, as Round 8; monotonic sigmoid preserves AUC.
Symmetric Granite/JW pairs collapse to the same identity pair population.

The `type_rules` candidate is fixed before scoring:

- Company: mean(C,JW), including the name field of the customer proxy.
- Material: C if neither side has NUMBER tokens; otherwise .5 C + .5 NUMBER Jaccard,
  using the existing normalizer. These are Round 3 fixed lexical top-10 pair lists, **not
  catalogue mapping** or a new candidate-retrieval evaluation. Cross-language top-1 includes
  requests whose gold item is absent from that list; their missed retrieval is not erased.
- Customer proxy: equal mean of validated name/email/phone/address fields, minimum .75
  field coverage. Email local part is preserved/domain lowercased; phone equality includes
  extension and uses each fixture's known country. A future record call with mixed national
  countries must normalize phones upstream or run region-scoped calls. Address parsing
  retains units/sub-building labels; known conflicts score zero, otherwise mean(C,parts).

Contact C/JW/max/mean baselines average available fields without typed-validation vetoes.
They therefore have different abstention behavior from type rules. Both common-scored
and full-population tables are supplied; the comparison does not imply a pure formula
ablation when validation policy differs. Email research SQL ran in a fresh connection
with the default regex; the proposed product pins that default grammar independently of
the mutable setting. No new product detector or parser was implemented.

### Bootstrap and missingness

Use the Round 8 partition: first eight hex digits of
SHA256(`round8-20261215:` + entity key), modulo 10 <6 is development, otherwise check.
GLEIF uses connected LEI components over **positive and negative** links. Vendor pairs
whose endpoints have different partitions are excluded from development/check, retained
only in descriptive full results. Material partition is by gold key.

Intervals are 10,000 paired cluster-bootstrap percentile replicates. Identity seed is
625814; material seed is 48392017. All methods share draws. GLEIF resamples entire connected
components. Vendor/customer resamples the stored pair's **source entity**, conditional on
the fixed candidate pool. It is not an unconditional sample of all possible negatives.
Materials resample gold keys, retaining each key's requests and candidate rows. Tied scores
get half credit for AUC; material top-1 breaks score ties by candidate ID. Discard bootstrap
replicates with no positive or no negative; report valid counts. A one-class cohort is
undefined, never zero or a pass. Intervals are not adjusted for selecting among candidates.
An interval including zero is not evidence of equivalence or noninferiority.

Worked vendor ownership fixture: rows A→A, A→B, B→A have source clusters A,A,B. A bootstrap
draw containing A twice and B zero times gives row multiplicities **2,2,0**, not endpoint
products 4,0,0. A positive/negative comparison in the AUC then receives the product of its
two *row* multiplicities. GLEIF instead unites linked A and B before drawing. The synthetic
tests pin this difference and test AUC ties, undefined AUC and material tie-breaking.

For records, ordinary AUC is reported on the common scored subset. To ensure abstentions
cannot improve the gate by dropping difficult examples, also calculate **penalized
concordance** over all positive×negative comparisons: standard AUC credit when both scores
exist, zero when either abstains. This is not ordinary ROC AUC. The research JSON stores it
under `customer_proxy/abstentions_as_misses` with the generic `auc` field; the rendered report
labels the distinction. Abstained positives and coverage are reported separately. This
conservative proposed gate interpretation needs owner approval before freezing; it uses
labels only in evaluation, never to fill an inference score.

## Development results

Point estimates below are AUC, except the last row. Full confidence/paired intervals for
all methods and cohorts are in the linked tables. Company type_rules equals mean exactly.

| Development cohort | n (positive) | Historical BGE | C | JW | max | mean | Type rules |
|---|---:|---:|---:|---:|---:|---:|---:|
| GLEIF visible-link | 72 (8) | .9980 | .9805 | .9375 | .9844 | .9766 | .9766 |
| GLEIF no-link, report only | 65 (1) | .9531 | .8750 | .0313 | .8750 | .2969 | .2969 |
| Vendors | 423 (103) | .9998 | .9886 | .9939 | .9980 | .9988 | .9988 |
| Material pairs EN | 520 (52) | .9947 | .9623 | .6584 | .9505 | .8602 | .9989 |
| Material pairs DE | 570 (57) | .9886 | .9659 | .6171 | .9476 | .8187 | .9979 |
| Customer proxy, common scored subset | 349 (67) | .9998¹ | .9998 | .9934 | .9999 | .9989 | .9968 |
| Customer proxy, penalized concordance | 423 (103) | .9998¹ | .9954 | .9752 | .9983 | .9964 | **.5714** |

¹ Name-only historical BGE, not a multi-field comparator.

| Recommended candidate, development | 95% CI | Paired Δ vs BGE, 95% CI |
|---|---|---|
| Visible-link mean | [.9253, 1.0000] | [-.0741, .0037] |
| Vendor mean | [.9969, .9999] | [-.0029, .0003] |
| EN material type rule | [.9972, 1.0000] | [-.0005, .0102] |
| DE material type rule | [.9953, .9997] | [.0011, .0200] |
| Customer proxy scored type rule | [.9909, 1.0000] | [-.0086, .0000] |
| Customer proxy penalized concordance | [.4510, .6936] | [-.5487, -.3064] |

Mean is the recommended **company** rule: it has strong vendor discrimination and a
visible-link point estimate above .95. Max has a slightly higher visible-link estimate;
with eight positives this is not a robust superiority claim. C-only is significantly
below historical BGE on vendor development pairs (paired CI [-.0254,-.0014]). Neither
mean nor max has proved preservation of BGE performance. Do not claim that a spent alias
failure is repaired: the owner changed the gated population, and this is reused development.
No-link's one positive cannot support generalization; its large drop remains visible.

Retain the fixed NUMBER rule for material comparisons. Its DE pair-AUC improvement over
BGE has a positive paired interval; both EN/DE top-1 are already 1.0 for BGE, C and the type
rule (52/57 development queries). Thus there is no top-1 improvement claim. Do not substitute
this symmetric rule for #165's directional mapping formula.

**Records are not ready for a freeze.** At .75 minimum coverage, 74/423 development pairs
abstain, including 36/103 positives. Coverage counts are .50:74, .75:93, 1.00:256. Scored AUC
.9968 hides that loss; penalized concordance is .5714. In full reused validation, 167/1,030
abstain, including 58 positives. Missingness, not a tuned decision threshold, is the main
issue exposed by this proxy. Do not lower coverage or discard these positives to report a
pass. Obtain representative customer development data and agree the abstention metric first.

### Rules and floors proposed for review, not yet frozen

Floors apply to point estimates; always report cluster intervals and support. Minimum support
proposal: ≥20 positives and ≥20 negatives for an AUC cohort. Mandatory cohorts below support
block a freeze/exam verdict; optional subdivisions are report-only. This minimum is an
operational guard, not a power calculation. More aliases and a precision/power plan are needed.

| Type/task | Recommended fixed rule | Proposed floor | Readiness |
|---|---|---|---|
| Company/vendor | mean(C,JW), reviewed normalization | AUC ≥.95 overall and each prespecified supported country/language cohort | Overall/DE development support adequate; EN has 14 positives, other 1. Collect support for mandatory cohorts. |
| Company/visible-link aliases | Same mean; unchanged visible-link split | AUC ≥.95 | Point estimate passes; eight development positives insufficient to freeze confidently. No-link and rename/all-pairs report only. |
| Material EN/DE pair comparison | C or .5 C+.5 NUMBER Jaccard | Pair AUC ≥.95 per language | Development supports this conservative target; fixed candidate definition must be frozen. Cross-language report only. |
| Strict email/phone/VAT/IBAN/number/date/money/identifier | Validated normalized equality | 100% exact contract cases, malformed/ambiguous abstentions | No fuzzy threshold; synthetic/type-detection set still to implement. |
| Address | Parts preserved; strict unit/sub-building conflicts; mean(C,A) | 100% conflict/unavailable contract cases; standalone quality floor pending dedicated data | Proxy is not an address-labelled evaluation. |
| Person/free text | Provisional mean for person, C for free text | Quality floor pending representative development pairs | No company-to-person quality extrapolation. |
| Records | Equal mean, minimum field coverage .75 | Scored AUC ≥.95 **and** penalized concordance ≥.95, with per-pair coverage enforced | Proposed interpretation of abstentions-as-misses; proxy fails badly. Do not freeze yet. |

Granite parity proposal: reuse #161's exact tokenizer/pooling/precision path; against HF fp32
require max absolute embedding-component error ≤1e-3 and cosine error ≤1e-3 on fixed goldens,
and final composite score error ≤1e-3 for each embedding-using kind. Strict/equality fields
match exactly. Classic components must be **identical to DuckDB on the same host version and
normalized operands**, including NULL/error behavior. 2.0.1 is the quality reference; 1.5.6
has its own host-parity tests and documented non-ASCII differences, not an EN/DE quality claim.
No obsolete BGE pair-rank or q8 floor silently becomes a Granite contract.

Remaining owner decisions: (1) accept mean versus max for company names—recommend mean,
without a noninferiority claim; (2) obtain dedicated customer/person/address and more
visible-link development data before freezing—recommend this over weakening floors;
(3) adopt the conservative penalized-concordance gate, or specify another explicit
abstention-loss budget alongside scored AUC—recommend the conservative definition until
representative data establish a reason for another policy. Both scalar and records still
land in #162; this is a readiness block, not a proposal to defer records against instructions.

## Crew disposition

The entire `20261216_054936_review_review-this-design-for-reworking-text-ma/result.md` was
read, including disagreements and open questions. Each finding is addressed as follows.

| Finding | Resolution |
|---|---|
| F1 | Development ablation above; no claim that historical failure is cured. Visible-link split unchanged. Small alias sample, proxy-only customers and fresh-exam disjointness attestation remain explicit limitations. |
| F2 | One module extracted from SemanticColumnSQL, parameterized denominator/labels; guarded decide consumes the same sample/results. Required red fixture: 15 distinct phones + 5 distinct dates gives .75 matching support, not profiler's eligible-only 1.0. |
| F3 | Owner overrides DOUBLE/details recommendation: retain one slim STRUCT. Move version/model fingerprints to one-row status; demonstrate `.score` extraction. |
| F4 | Either native side authoritative; validate opposite VARCHAR; number/identifier disjoint. Red DATE/bad text and quantity 1/1.0 cases. |
| F5 | Owner retains auto default. Conflicting structured evidence abstains ambiguous/NULL; formula variation documented, pin-kind example provided. |
| F6 | L removed from max; C/JW/max/mean measured, no fitted weights. Mean recommended with limitations. |
| F7 | Equal mean, flat missing/conflict counts, minimum coverage; AUC plus explicit abstention penalty proposal. P/R calibration downstream, no hidden record veto. |
| F8 | Flat record_* outputs, one slim field array, detection once via text_match_types, scalar scoring path, flatten/join-back examples; no mapping match_score collision. |
| F9 | 2.0.1 quality reference; exact per-host classic parity; 1.5.6 non-ASCII limitation explicit. |
| F10 | Shared parser helper must preserve unit/sub-building labels and conflict veto. Missing parser abstains for explicit and auto address. Raw libpostal synthetic Apt 1/2 probe retained distinct units. |
| F11 | Pinned built-in email grammar plus structural @ check; fingerprint/cache metadata, custom-regex regression required. No mutable validator setting can change matching silently. |
| F12 | Owner overrides scope cut: scalar and records remain #162. Survey/procedure moved out of the contract; no product work yet. |
| F13 | Exact Round 8 source ownership/connected-component rules and worked fixture above; paired bootstrap tests pass. |
| F14 | Material detection per value, not token intersection; disjoint-specifications assertion passes. |
| F15 | Closed per-kind component keys, NULL unavailable diagnostics, score-affecting versus diagnostic keys documented; implementation schema tests required. |
| F16 | Shared setting intentionally replaces per-call embed_model; MONEY exact STRUCT defined; minimum class support proposed; errors name function/pair/column/side without field values. |

## Red/green sequence and one fresh exam

1. Freeze accepted *development* formulas/resources, not release claims from this spike.
   Write red detector tests: 15 phones+5 dates, either-side DATE authority, number/identifier
   exclusivity, auto valid/malformed email, disjoint NUMBER specifications. Refactor the
   common detector preserving profiler output under its policy; no fallback reclassification.
2. Red scalar STRUCT/named-option/alias/NULL/closed-key tests; implement the single shared
   scoring path and pinned normalization. Red custom email-regex setting and no-download tests.
3. Red address Apt 1/Apt 2, level/entrance conflicts, parser-unavailable and missing-part
   cases; extend the shared helper without changing the existing public postal STRUCT.
4. Red record schema, coverage/abstention/conflict counts, native coercion, detection-once,
   snapshot consistency, and flattening tests. Green by composing the scalar path, not
   copying formulas. Synthetic cases must exercise all supported strict kinds.
5. Prove Granite/HF and host-core parity on both DuckDB versions. Evaluate representative
   development fixtures and finish the cohort-support/power plan. Capture rules, resources,
   model/version, candidate definitions, metrics, seeds and missingness policies.
6. Remove BGE live registry/download/settings/specific tests as proposed in the contract;
   keep shared tokenizer/runtime code and immutable historical evidence. Align API/README,
   configuration/skill/model-card docs; run product tests, check-docs and check-plugin.
7. Owner commits a new `text_match_v3` gate only after readiness gaps are resolved. Old
   `text_match`/v2 floors and FAIL verdicts remain unchanged. The fixture owner attests fresh
   heldout6 entity separation and adequate per-class support without revealing its contents.
8. **Separate owner go** opens heldout6 once: exclusive start marker; fixed candidate pool,
   HF reference alongside ggml; incremental immutable raw scores and resumable unfinished
   stages. No tuning/re-runs after seeing scores. A genuine bug stops for owner review.
   Report every floor, n, intervals, parity and coverage, including all abstentions and
   no-link/rename diagnostics. heldout4/5 remain spent; no row is read in this task.

## Reproduction and checks

Set `SPIKE_ROOT` to the spike checkout's `spike/text` and `MATCH_STAGE` to a new local cache
directory. These commands are development-only, not an exam or benchmark:

```bash
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  TOKENIZERS_PARALLELISM=false DATAZOO_DISABLE_TELEMETRY=1 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  python bench/text/match-v3/spike.py --spike-root "$SPIKE_ROOT" --stage "$MATCH_STAGE" \
  --duckdb "$PWD/build/release/duckdb" \
  --extension "$PWD/build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension" \
  --output bench/text/match-v3/task13-results.json
uv run --offline --frozen --project tools/export_text/bge_large python bench/text/match-v3/render.py
env OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=8 MKL_NUM_THREADS=8 \
  uv run --offline --frozen --project tools/export_text/bge_large \
  pytest -q bench/text/match-v3/test_spike.py
```

The legacy export environment is reused only for research dependencies, not to ship BGE.
The completed run also restricted CPU affinity to eight cores. No throughput was measured.
Four synthetic harness tests pass. The SQL denominator probe reports .75 versus 1.0; the
disjoint NUMBER assertion passes. A raw libpostal probe returned `unit=apt 1` versus
`unit=apt 2` with identical other parts, confirming the data the shared wrapper must retain.

Development harness corrections: the first pass encoded and cached contact vectors but
stopped at its synthetic phone assertion because the phone parser can accept ISO-shaped
dates. The probe now applies the required date veto before measuring the denominator.
The harness also resolves the configured existing libpostal data directory rather than
assuming its compiled default. It then reused cached vectors and completed analysis.
These are development corrections, not blind-exam restarts. Product red/green tests remain
future work; design-only checks do not claim a green product implementation.
