# Cross-version classical-measure compatibility decision

The final v2.1 C++ sources match in both worktrees. Both full suites and model
suites pass. DuckDB's host Jaro–Winkler implementation differs between the two
supported lines for Unicode operands:

| Direct host query | 2.0.1 | 1.5.6 |
|---|---:|---:|
| `jaro_winkler_similarity('karolin wiek','gordana müller')` | 0.5992063492063493 | 0.5777777777777778 |
| `jaro_winkler_similarity('wiek','müller')` | 0.47222222222222215 | 0.0 |

## Initial comparison against 2.0.1 classical features (superseded)

V3 parity on 2.0.1: all 8,840 pairs pass, maximum delta
3.549691828252932e-7. On 1.5.6, comparison with the cached 2.0.1 classical
components fails for 175 person and 58 material pairs (233 total); maximum delta
0.03869056398327114. Company parity uses independently recomputed host token JW
and passes on both lines; address also passes. Granite cosines still agree in
the inspected failures (approximately 1e-7).

Concrete example D3P0291, Karolin Wiek / Gordana Müller: cached-reference score
0.5245314190868636, 1.5.6 SQL 0.4858408551035925. Its token ME changes from
0.490079365079365 to 0.3611111111111111 because of the host measure, not the new
company rule.

Original decision point (resolved below): retain native host measures and recompute classical
reference components per host, or explicitly authorize common 2.0.1 semantics
instead of the existing host-reuse contract. No thresholds, comparison tolerances,
or reference scores have been silently relaxed to declare a pass.

## Final owner decision

Retain the stock host Jaro–Winkler implementation. The independent implementation
and its tests were removed. All F1–F11 corrections and selected .10/.85/.05
weights remain. Recompute JW and token ME independently on each host while
retaining the cached fp32 Granite cosine. Cross-line final-score differences
are measured separately from within-line SQL/reference parity.

## Record validation execution

The full-record and without-company projections run sequentially in separate CLI
processes, with eight DuckDB threads configured for each. Combining them with
`UNION ALL` triggered a native libpostal heap failure on both builds. A standalone
`postal_parse_address` UNION ALL query reproduced the failure without the matcher
or Granite (`/tmp/jw-postal-union.log`). This benchmark avoids concurrent entry
into libpostal's shared parser state; it does not establish parallel-parser safety
and changes no postal product code. Both projections still cover all 3,200 record
pairs, for 6,400 checked record outputs per host.

Measured on 16,023 v3 and spent6 scalar pairs (including 423 supplementary
vendor pairs), comparing DuckDB 2.0.1 with 1.5.6:

| Kind | Pairs | Different (> 1e-6) | Max score delta | Mean score delta |
|---|---:|---:|---:|---:|
| address | 3200 | 0 | 0 | 0 |
| company_name | 2895 | 206 | 0.0740537969 | 0.0003228694074 |
| material_text | 6728 | 353 | 0.01702517789 | 7.26482589e-05 |
| person_name | 3200 | 427 | 0.05069444444 | 0.0006234123226 |

Means include unchanged pairs. Differences are usually small, but the measured
maximum is 0.074054 for company names. These are cross-host differences, not
SQL/reference errors: each host is checked against its own classical primitives
with the unchanged 0.001 parity tolerance. Exact unequal counts (including
floating-point noise) and per-population breakdowns are recorded in
`bench/text/match-v3/host-score-differences.json`.

## Completed native-host validation

Both release builds and full suites pass. DuckDB 2.0.1: 38,515 assertions in 497
cases (98 environment-gated skips); DuckDB 1.5.6: 34,420 assertions in 457 cases
(108 skips). Each model-enabled text_match suite passes 446 assertions in 29
cases; the postal-unavailable case separately passes six assertions on each.

Each host passes all 8,840 v3 scalar pairs, 423 supplementary vendors and 6,760
spent6 pairs. Maximum scalar SQL/reference error is 3.7429815069600636e-7.
All 6,400 record outputs per host pass (3,200 pairs, full and without-company
projections); maximum record error is 2.8614211639022e-7. The .001 tolerance is
unchanged. See `phase-x-validation.json` for per-host and per-population results.

The retained native-host differences are reported separately above. The combined
CV and company selection remain based on the 2.0.1 reference: no protocol,
weights, thresholds or score rounding were changed for host compatibility.
