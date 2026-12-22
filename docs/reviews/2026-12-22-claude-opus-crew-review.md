# Consolidated Code Review: Claude Opus Crew — anofox-tabular

- **Date:** 2026-12-22
- **Repo snapshot:** `main` at `6421a18`; every `file:line` below refers to that commit
- **Reviewers:** five independent Claude Code Opus personas, each reviewing read-only
- **Scope:** all C++ modules in `src/`, the PEG dialect, the Python package, tests, CI and release workflows, docs, examples and Claude Code skills
- **Goal:** one deduplicated, prioritized list of defects, with the remediation wave of each
- **Previous review:** [2026-06-12 Codex review](2026-06-12-codex-code-review.md)

**Result:** 153 verified persona findings, 0 false positives, merged into **133 canonical findings: 19 P0, 42 P1, 49 P2, 23 P3**.

---

## 1. Methodology and accounting

Each persona reviewed the repository on its own. Every report was then fact-checked against the source at `6421a18`; for `opus-test-ci` also against live GitHub Actions logs. `opus-correct` reproduced 11 of its 22 findings on DuckDB 2.0.1 (`CORR-01` to `CORR-09`, `CORR-17`, `CORR-18`) and confirmed the others by reading the code.

| Persona | Focus | ID format | P0 | P1 | P2 | P3 | Total | Verified | False positives discarded |
|---------|-------|-----------|---:|---:|---:|---:|------:|---------:|--------------------------:|
| `opus-perf` | Performance and memory | `PERF-nn` | 3 | 17 | 16 | 3 | 39 | 39 | 0 |
| `opus-correct` | Correctness, edge cases, concurrency | `CORR-nn` | 1 | 5 | 10 | 6 | 22 | 22 | 0 |
| `opus-peg-sec` | PEG dialect, SQL lowering, security | `P0-nn` to `P3-nn` | 6 | 9 | 13 | 12 | 40 | 40 | 0 |
| `opus-ux-api` | SQL ergonomics, API, composability | `UX-nn` | 8 | 9 | 6 | 3 | 26 | 26 | 0 |
| `opus-test-ci` | Tests, CI, operations | `CI P0-n` to `CI P3-n` | 3 | 10 | 10 | 3 | 26 | 26 | 0 |
| **Total** | | | **21** | **50** | **55** | **27** | **153** | **153** | **0** |

- **Raw to verified.** The personas raised 152 findings. Fact-checking added one, `P1-09` in `opus-peg-sec` (39 raw, 40 verified), and discarded none.
- **Verified to canonical.** 16 groups of overlapping findings were merged, which removes 20 duplicates: 153 − 20 = 133.
- **Late checks.** 12 lower-severity findings had no individual check mark in their reports: `PERF-23`, `PERF-26`, `PERF-28`, `PERF-32`, `PERF-33`, `PERF-35`, `PERF-37`, `UX-20`, `UX-22`, `UX-23`, `UX-25`, `UX-26`. Each was confirmed in the source during consolidation.
- **Corrected citations.** `opus-peg-sec` cites `src/anofox_sql_utils.cpp:85-98` in `P1-05` and `:222-241` in `P2-05`. At `6421a18` the code is at `:92-105` and `:246-266`, which is what this report uses.
- **Performance figures** are estimates from operation counts, not measurements. Measure a baseline before changing code.

---

## 2. Executive summary

The foundations are sound: shared SQL quoting, bounded and verified model downloads, statement-level settings and a large SQL test suite (section 5). The serious defects cluster in seven themes.

### T1 — Guards that report success without checking (P0)
Quality gates and compliance functions fail open. `VOLUME > 0` passes on an empty table (`UX-03`), and a row rule without a bound always passes (`UX-02`). `QUARANTINE` can filter on an old `_failed_checks` column (`P0-05`). `anofox_ner_required = true` returns "no entities" when inference fails (`P0-06`), and `pii_audit_table` skips columns it cannot read (`P1-01`).

### T2 — Quoting lost at the PEG dialect boundary (P0)
The older modules quote identifiers consistently. The dialect flattens parsed names and drops the quotes, so `"orders archive"` reads table `orders` (`P0-01`). In the check suite, `params.k` goes into the SQL after only its numeric prefix was checked (`P0-02`).

### T3 — Network access outside DuckDB's security model (P0)
Only the text runtime honors `enable_external_access = false`. Email, postal and telemetry do not (`P0-03`). SMTP accepts control characters in commands (`P0-04`) and connects to private addresses (`P1-06`).

### T4 — Reads through a sibling connection (P0)
Ten table functions read user tables through a second connection that cannot see `TEMP` tables or uncommitted changes (`UX-07`). The PII functions then read a permanent table of the same name without an error (`UX-08`), and prepared statements skip the guards altogether (`CORR-03`).

### T5 — One cell or one dense column can end the process (P0)
Long cell values overflow the stack in `std::regex` (`CORR-01`). DBSCAN queues grow quadratically outside `memory_limit` (`PERF-01`), and a `NaN` weight makes Isolation Forest loop forever (`CORR-04`).

### T6 — Batching and parallelism exist but are bypassed (P1)
NER and embeddings have batch paths that most PII scalars and `text_embed` do not use fully (`PERF-05`, `PERF-07`). Only one table function state in the codebase overrides `MaxThreads()`.

### T7 — Tests that exist but do not run (P0)
45 compiled C++ tests are never selected (`CI P0-1`), all six postal SQL tests skip on the only platform that ships postal (`CI P0-2`), and 33 of 36 Python test files never run in CI (`CI P1-5`).

### Cross-confirmed findings

Two or more personas reached these independently, which makes them the strongest signals of the review. **†** marks a finding of which only a part belongs to the row.

| Issue | Personas | Persona IDs | Severity |
|-------|---------:|-------------|----------|
| Strict bounds `>` and `<` treated as `>=` and `<=` | 3 | `UX-03`, `P1-02`, `CI P0-3` | P0 |
| `TEMP` table shadowing in `pii_scan_table` and `pii_audit_table` | 3 | `UX-08`, `CORR-02`, `P1-09` | P0 |
| `enable_external_access = false` not honored | 2 | `P0-03`, `UX-05`, `P2-10`† | P0 |
| `std::regex` stack overflow (SIGSEGV) | 2 | `CORR-01`, `P1-08` | P0 |
| PEG dialect splices identifiers unquoted | 2 | `P0-01`, `P1-05`, `UX-09` | P0 |
| Suite row rules without a bound always pass | 2 | `UX-02`, `P1-04` | P0 |
| SQL injection through `params.k` | 2 | `P0-02`, `CORR-17` | P0 |
| Dialect not composable with other DuckDB 2.0 grammars | 2 | `UX-01`, `P2-08` | P0 |
| Exact dedupe fallback is silent | 2 | `PERF-03`, `CI P2-9`† | P0 |
| Dialect options and clauses silently ignored | 2 | `UX-10`, `P2-04` | P1 |
| Postal download not atomic, not verified | 3 | `P1-07`, `P2-10`, `CI P1-3`, `UX-05`† | P1 |
| Debug strings built while tracing is off | 2 | `PERF-15`, `CI P2-8`† | P1 |
| Noisy `info` trace default | 2 | `UX-16`, `CI P2-9` | P1 |
| SMTP never tries the second address | 2 | `CORR-10`, `P2-09` | P2 |
| SMTP `send()` can raise `SIGPIPE` | 2 | `CORR-13`, `P2-01` | P2 |
| Network waits cannot be interrupted | 3 | `P2-13`, `PERF-12`†, `PERF-13`†, `CI P1-3`† | P2 |
| Column names containing a comma are split | 2 | `P2-05`, `CORR-21` | P2 |
| Raw PII and secrets in trace output | 2 | `CI P2-8`, `P3-09` | P2 |
| User mistakes raise `InternalException` | 2 | `UX-20`, `P3-02` | P2 |
| `profile_summary` scans the table at bind | 2 | `PERF-32`, `UX-07`† | P2 |
| `diff_hashdiff` runs the full `diff_joindiff` join | 2 | `PERF-33`, `UX-19`† | P2 |
| `spdlog` linked and documented but unused | 2 | `CI P3-2`, `UX-24`† | P3 |

---

## 3. Master findings catalog

**How to read the tables**

- **Persona IDs.** The first ID (bold) is the canonical one; the others are merged into it. `P1-01` (`opus-peg-sec`) and `CI P1-1` (`opus-test-ci`) are different findings.
- **†** Only a part of this finding belongs to the row. Its main entry is elsewhere and sets its severity. Every ID appears exactly once without †.
- **Severity** is the highest among the merged findings.
- **Status.** `W1 S1`–`W1 S6` is Wave 1; `W2 S1`–`W2 S7` is Wave 2 (both merged and verified on `fix/opus-crew-review`). Only two external-submodule items remain outside this repository (`PERF-04` adapter half in `vendor/anofox-ggml-adapter` and `CI P2-10` shutdown cancellation in `posthog-telemetry`).

### Wave 1 slices (merged on `fix/opus-crew-review`)

| Slice | Topic | Status |
|-------|-------|--------|
| W1 S1 | `fix-peg-dq`: PEG dialect, data quality | merged on `fix/opus-crew-review` |
| W1 S2 | `fix-anomaly-prof`: anomaly detection, profiling, tracing | merged on `fix/opus-crew-review` |
| W1 S3 | `fix-text-ml`: text models, matching, dedupe | merged on `fix/opus-crew-review` |
| W1 S4 | `fix-net-master`: email, postal, telemetry, phone, VAT, money | merged on `fix/opus-crew-review` |
| W1 S5 | `fix-pii-ner-2`: PII and NER | merged on `fix/opus-crew-review` |
| W1 S6 | `fix-ci-tests`: CI, build, Python test gating | merged on `fix/opus-crew-review` |

### Wave 2 slices (merged on `fix/opus-crew-review`)

| Slice | Topic | Status |
|-------|-------|--------|
| W2 S1 | `w2-prof-anomaly`: profiling `bind_replace`, anomaly `*_query` + flat matrix + KD-tree + parallel + `UX-13`/`UX-16`/`UX-18`/`CORR-15`/`16` | merged on `fix/opus-crew-review` |
| W2 S2 | `w2-pii-ner`: single-pass PII `bind_replace` + `*_query`, RE2 patterns, `anofox_pii_hash_key`, `PERF-28`/`29`/`37`, `CORR-22`, `UX-26`, trace scrubbing | merged on `fix/opus-crew-review` |
| W2 S3 | `w2-peg-dq-diff`: PEG composition test, subquery lowering, 21 contract producers + `include_metadata`, `CORR-09`/`16`, `P2-05`/`06`/`07`, `P3-01`/`03`/`05`, `UX-11`/`19`/`20`, `PERF-33` | merged on `fix/opus-crew-review` |
| W2 S4 | `w2-text-ml`: built-in IVF-Flat ANN prefilter, LRU embed cache, async pipelining, CV semaphore, `anofox_tab_text_max_workers`, spilled decoding, interned dedupe storage, SIMD prefilter, `PERF-38`, `UX-16`/`18`, `P3-06`/`07` | merged on `fix/opus-crew-review` |
| W2 S5 | `w2-net-master-2`: async c-ares batch + O(1) DNS cache, SMTP MX pooling + dead-host cache, postal chunk dedup + pinned v1.1.0 SHA-256 + sanitized tar, `UInt128` money + `PERF-39`, non-throwing phone, table-driven VAT + ES `K`/`L`/`M` mod-23, trace scrubbing | merged on `fix/opus-crew-review` |
| W2 S6 | `w2-python-sdk`: `anofox.text`, `anofox.postal`, quality/profile wrappers + `phonenumber_*` aliases, `diff.hashdiff(compare_columns)`, `connect(offline=True)`, refined `allow_unsigned`, `CREATE TEMP TABLE` staging | merged on `fix/opus-crew-review` |
| W2 S7 | `w2-ci-tests-docs`: `check_cpp_test_names.py`, hardened `Makefile`/`smoke_test.py`, folded C++ tests into `unittest`, weekly CI + `ci_perf_gates.py`, `nightly` deploy + SHA-pinned actions/libpostal, `test_fixture_env.hpp` + `test_telemetry_sink.cpp`, removed `spdlog` + `.disabled` tests, examples `11..16` + skills + docs | merged on `fix/opus-crew-review` |

All six Wave 1 slices and all seven Wave 2 slices are merged and verified together on `fix/opus-crew-review`. The status column below records the final disposition of every finding (131 of 133 canonical findings resolved in-repo; 2 external-submodule items tracked separately).

### 3.1 P0 — Critical (19)

| Persona IDs | Area | Location | Finding | Fix | Status |
|-------------|------|----------|---------|-----|--------|
| **`P0-01`**, `P1-05`, `UX-09` | PEG dialect | `src/anofox_peg_dialect.cpp:105-115,1000-1005,1165,1235,1273-1277`; `src/anofox_sql_utils.cpp:92-105` | `QualifiedNameToString` drops quotes. `MASK`, `ON VIOLATION` and `EXTRACT` splice the name into SQL: wrong table or injected `SELECT` clauses. As a string argument, `"sales.2025"` becomes schema `sales`, table `2025`. | `QualifiedNameToSql` with `QuoteIdent` per part; quote parts with dots, quotes or spaces in string arguments | W1 S1 |
| **`P0-02`**, `CORR-17` | Check suite | `src/anofox_check_suite.cpp:336-337,1607-1617,1628-1629` | `std::stod` checks only the numeric prefix of `params.k`, then the raw string goes into the IQR SQL. Negative values invert the bounds. | Cast the whole string to a finite, non-negative `DOUBLE`; emit the parsed value | W1 S1 |
| **`P0-03`**, `UX-05`, `P2-10`† | Network, telemetry | `src/anofox_email.cpp:412-414,446-447`; `src/anofox_postal.cpp:312-454`; `src/anofox_tabular_extension.cpp:45-52,103-134` | Email DNS/SMTP, postal downloads and `LOAD` telemetry ignore `enable_external_access = false`; only `src/anofox_text_runtime.cpp:139` checks it. `DATAZOO_DISABLE_TELEMETRY=TRUE` is not recognized. | Shared `RequireExternalAccess`; no telemetry when access is off; case-insensitive variable | W1 S4 |
| **`P0-04`** | Email SMTP | `src/anofox_email_smtp.cpp:625-633,880,898,916`; `src/anofox_email.cpp:275-293` | Control characters in the address (with a custom regex), HELO domain or `MAIL FROM` inject SMTP commands. | Reject control bytes in `SendCommand`; validate characters and length in the setters | W1 S4 |
| **`P0-05`** | PEG dialect | `src/anofox_peg_dialect.cpp:1003-1005` | `ON VIOLATION QUARANTINE` filters on `_failed_checks`. If the source has that column (after `TAG`), the old values decide: new failures are lost. | Filter with `WHERE NOT <all_pass>`, without the wrapper query | W1 S1 |
| **`P0-06`** | NER | `src/anofox_ner.cpp:667-670,718-723,1011-1014,1125-1131,1166-1167`; `src/anofox_pii.cpp:3347-3349,3591-3609` | `anofox_ner_required = true` checks only that the model is loaded. Runtime failures return no entities, so names pass through unmasked. | Pass `required` into the extraction calls and throw on every failure | W1 S5 |
| **`CORR-01`**, `P1-08` | Text matching, PII | `src/anofox_text_match.cpp:345-348,836-838`; `src/include/anofox_text_type_detection.hpp:30-37,46-50,57-60`; `src/anofox_pii.cpp:2349-2352`; `src/anofox_pii_recognizers_extra.cpp:736` | Six unbounded `std::regex` patterns recurse per character: values of 25k to 60k characters crash the process. The phone keyword pattern also backtracks quadratically on spaces. | Linear scanners in matching and type detection; bounded or linear patterns in `PhoneRecognizer` and `PostalCodeRecognizer`; 64 KB tests | W1 S3 (matching, type detection), W1 S5 (PII) |
| **`UX-08`**, `CORR-02`, `P1-09` | PII table functions | `src/anofox_pii.cpp:4712-4726,4854,5188` | The `TEMP` check runs only if the sibling query fails. If a `TEMP` table shadows a permanent one, the permanent table is scanned without an error. | `RejectTempTable` and column resolution at bind; repeat the guard at execution | W1 S5 |
| **`UX-01`**, `P2-08` | PEG dialect | `src/anofox_peg_dialect.cpp:1959-1984,2152-2155,2211-2217` | Only an exclusive `DialectExtension` is registered, so `TABULAR` cannot be combined with `similarity` or `scenario`. Two rules lack the `Tabular` prefix. | Register `GrammarExtension("tabular")` from one change list; keep the dialect as alias; rename to `TabularShow*` | W1 S1 + W2 S3 (done) |
| **`UX-02`**, `P1-04` | PEG dialect | `src/anofox_peg_dialect.cpp:469-471,482-486,500-505,569-575,951-962`; `src/anofox_check_suite.cpp:1779-1780,1807-1813` | `amount > 0`, `EXPECT`, `VALUES IN` and `REGEX` without a bound always return `pass`, even if every row fails. | Reject them in suite mode unless `WARN` is given | W1 S1 |
| **`UX-03`**, `P1-02`, `CI P0-3` | PEG dialect | `src/anofox_peg_dialect.cpp:386-391,706-711`; `src/anofox_check_suite.cpp:1769-1775` | `>` and `<` are lowered to `>=` and `<=`: `VOLUME > 0` passes on an empty table, `NULL_RATE(x) < 0.05` passes at 0.05. | Carry strictness through the JSON spec into both the `DOUBLE` and the exact comparison; boundary tests | W1 S1 |
| **`UX-04`** | Data quality | `src/anofox_check.cpp:860-876,1798-1804`; `src/anofox_check_suite.cpp:101` | `semantic_check` has no `allow_remote` guard. With a hosted default model, column values leave the machine without consent. | `allow_remote := false` in the function, suite and dialect, with bind and runtime guards | W1 S1 |
| **`UX-06`** | PII, NER | `src/anofox_ner.cpp:520-523,1237-1240,1263-1269`; `src/anofox_pii.cpp:2896-2930` | If the NER model is missing, `pii_mask` skips organizations, locations and other names without any message. | One warning that names `anofox_ner_required` and `text_download_model` | W1 S5 |
| **`UX-07`** | Anomaly, profiling, PII | `src/anofox_metric.cpp:945,1487`; `src/anofox_outlier_tree.cpp:926-927,1074`; `src/anofox_profile.cpp:247-254,719,869`; `src/anofox_pii.cpp:4715,4938,5272` | Ten table functions reject `TEMP` tables and transactions with uncommitted changes. Copying to a permanent table fails on read-only databases and writes PII to disk. | Profiling through `bind_replace`; `TABLE` overloads (`*_query`) and `bind_replace` for anomaly and PII functions | W2 S1 + W2 S2 (done) |
| **`PERF-01`** | DBSCAN | `src/anofox_dbscan.cpp:125,144-153` | Neighbors are queued without a visited check: about 3.2 GB for 20,000 equal values, outside `memory_limit`. | `in_queue` bitmap; two-pointer window in 1D | W1 S2 |
| **`PERF-02`** | DBSCAN | `src/anofox_dbscan.cpp:12-40,89-96`; `src/anofox_metric.cpp:1563-1567` | Multivariate DBSCAN compares all pairs on one thread, with a square root and pointer chasing per pair. | Flat matrix, squared distances, epsilon grid, interrupts, flat KD-tree (>4D), parallel search | W1 S2 + W2 S1 (done) |
| **`PERF-03`**, `CI P2-9`† | Dedupe | `src/include/anofox_text_dedupe_kernel.hpp:90-104`; `src/include/anofox_text_dedupe_candidates.hpp:23,77,125,364-374` | Without `duckir` or `vss`, `auto` falls back to an exact all-pairs search and says so only at `info` and `debug`. Each pair is computed twice. | Warn on the exact fallback; upper triangle; built-in deterministic IVF-Flat ANN prefilter | W1 S3 + W2 S4 (done) |
| **`CI P0-1`** | C++ tests | `Makefile:72`; `.github/workflows/Next20Tests.yml:88`; `test/cpp/test_tabular_peg_dialect.cpp:64,80,107,312`; `test/cpp/test_text_dedupe.cpp:22-150` | 45 compiled tests (4 PEG, 41 dedupe) lack the `test/` name prefix, so the filter `test/*` never selects them. | Add the `test/cpp/` prefix, run on both DuckDB lines, enforce via `check_cpp_test_names.py` in `audit.yml` | W1 S1 + W1 S3 + W2 S7 (done) |
| **`CI P0-2`** | libpostal in CI | `Makefile:63-75`; `CMakeLists.txt:46-108`; `scripts/install-deps-ci.sh:50-170` | All six postal SQL tests skip on Linux, the only platform that ships postal. libpostal is compiled twice per job, and a failed build only warns. | Build marker, copy in `build/.ci-deps`, fatal error on Linux CI, fail on skipped postal tests, postal check in `smoke_test.py` | W1 S6 + W2 S7 (done) |

### 3.2 P1 — High (42)

| Persona IDs | Area | Location | Finding | Fix | Status |
|-------------|------|----------|---------|-----|--------|
| **`CORR-03`** | Anomaly, profiling, PII | `src/anofox_metric.cpp:945,1487`; `src/anofox_outlier_tree.cpp:1074`; `src/anofox_profile.cpp:719,869`; `src/anofox_pii.cpp:4715,4938,5272` | `TEMP` and transaction guards run only at bind. A statement prepared before `BEGIN` returns stale data. | Repeat both guards at execution, before the sibling connection opens | W1 S2 (anomaly, profiling), W1 S5 (PII) |
| **`CORR-04`** | Isolation Forest | `src/anofox_isolation_forest.cpp:1195-1260,1314-1319` | A `NaN` or `+Inf` weight passes validation and makes sampling loop forever, without an interrupt check. | Require finite, non-negative weights; guard the total; check interrupts | W1 S2 |
| **`CORR-05`** | Profiling | `src/anofox_profile.cpp:930-933` | Spearman uses `RANK()`, which is wrong with ties (0.613 instead of 0.557 in the test case). | Average ranks: `RANK() + (COUNT(*) OVER (PARTITION BY x) - 1) / 2` | W1 S2 |
| **`CORR-06`** | Check suite | `src/anofox_check_suite.cpp:1645-1652` | `rolling_values_in_set` takes the reference date from unfiltered rows. The filtered window can be empty, and the check passes. | Apply the filter to the reference date too | W1 S1 |
| **`P1-01`** | PII audit | `src/anofox_pii.cpp:4940-4945,4954-4963` | A column that cannot be read is logged and skipped; the audit looks clean. | Throw with the underlying error, at start and mid-stream | W1 S5 |
| **`P1-03`** | PEG dialect | `src/anofox_peg_dialect.cpp:326-334` | Numeric bounds accept a partial parse: `1_000_000` becomes 1. The result also depends on the locale. | Strip underscores, cast strictly, require a finite number | W1 S1 |
| **`P1-06`** | Email SMTP | `src/anofox_email_smtp.cpp:578-583,792-826,830-865`; `src/anofox_email_dns.cpp:436-460` | An MX record can point at loopback, private or metadata addresses; the server replies come back in the transcript (SSRF). | Filter resolved addresses before connecting; opt in with `anofox_tab_email_allow_private_ips` | W1 S4 |
| **`P1-07`**, `P2-10`, `CI P1-3`, `UX-05`† | Postal download | `src/anofox_postal.cpp:47-49,135-142,313-325,357-366,404-412` | No digest, size cap or redirect restriction. Extraction in place can leave corrupt data that counts as complete, and processes overwrite each other's files. | HTTPS only, size cap, staging directory, completion marker, pinned v1.1.0 SHA-256 digests | W1 S4 + W2 S5 (done) |
| **`UX-10`**, `P2-04` | PEG dialect | `src/anofox_peg_dialect.cpp:599-602,1061-1078,1494-1504,1569-1624,1675-1677` | Unknown `WITH` options in `ANOMALIES` and `PROFILE`, columns in `PROFILE SUMMARY`, `COMPARE` with `USING HASH`, and some suite and `EVENTS` options are ignored without an error. | Allow-list per verb; reject incompatible clauses | W1 S1 |
| **`UX-11`** | PEG dialect | `src/anofox_peg_dialect.cpp:1197,1214,2051-2150` | Twelve dialect verbs and all functions that take a table name accept no CTE or subquery. | CTE/subquery hint on missing relations; subquery lowering across `TABULAR CHECK`, `SCAN PII`, `AUDIT PII`, `ANOMALIES`, `DIFF`; `*_query` `TABLE` overloads | W2 S1 + W2 S2 + W2 S3 (done) |
| **`UX-12`** | PEG dialect | `src/anofox_peg_dialect.cpp:1583-1628`; `src/anofox_id_column.cpp:31-33` | `TABULAR ANOMALIES ... BY id` fails without `output_mode`, also in the guide's own example. | Default to the row mode of the algorithm when `BY` is given | W1 S1 |
| **`UX-13`** | API | `src/anofox_id_column.cpp:17`; `src/anofox_metric.cpp:732,1358,1668`; `src/anofox_outlier_tree.cpp:974,1277-1290`; `src/anofox_diff.cpp:766-784` | ID parameters, column list types and row modes differ by module. Anomaly functions lack named parameters. | `output_mode := 'rows'`, named parameters, `VARCHAR[]` overloads, 2-arg `outlier_tree`; keep the old forms | W2 S1 + W2 S2 (done) |
| **`UX-14`** | Integration contract | `src/anofox_contract.cpp:23-33` | Only six producers are tagged; `check` output has no category or severity. Plots need hand-written adapters. | Tag all 21 producers (42 primary+alias names across 9 output kinds); optional `category`/`severity` with `include_metadata` | W2 S3 (done) |
| **`UX-15`** | Python | `python/src/anofox/__init__.py:40-53` | No wrappers for text models, postal, `semantic_check`, `profile_semantic_types`, `run_checks_spec` or the events functions. | `anofox.text`, `anofox.postal`, and all missing wrappers + `phonenumber_*` aliases | W2 S6 (done) |
| **`UX-16`**, `CI P2-9` | Tracing | `src/anofox_trace.cpp:35,85`; `src/anofox_money.cpp:977`; `src/anofox_pii.cpp:5742,6041`; `src/include/anofox_text_dedupe_candidates.hpp:77` | `LOAD` writes `info` lines to stderr before any `SET` can stop them; dedupe adds one per block. | Demote registration & per-block messages; `ANOFOX_TRACE_LEVEL`; default level `warn` | W1 S2/S4/S5 + W2 S1/S4 (done) |
| **`UX-17`** | PII | `src/anofox_pii.cpp:4874,4889,5329-5331` | `pii_scan_table` and `pii_audit_table` return raw PII, which then ends up in logs and tickets. | Optional `include_values` flag | W1 S5 |
| **`PERF-04`** | Text extraction | `src/anofox_text_extract.cpp:181-218,385-407`; `src/anofox_text_runtime.cpp:691-694,717-719` | Inputs are part of the compile key, so every window recompiles the ggml graph, one at a time. The prompt is tokenized repeatedly. | Prompt cache and deduplication per chunk (in-repo); dynamic `HostTensors` in external `vendor/anofox-ggml-adapter` | W1 S3 (in-repo done) · External submodule (`vendor/anofox-ggml-adapter`) |
| **`PERF-05`** | PII, NER | `src/anofox_pii.cpp:3851-3859,3942,3966-3973,3989-3995,4013-4020,4305,4361,4384` | Eight PII scalar paths run NER row by row; only `pii_detect` uses the batch path. | Shared batch helper with `MaskWithMatches`; `pii_contains` skips NER after a pattern match | W1 S5 |
| **`PERF-06`** | PII table functions | `src/anofox_pii.cpp:4932-4939,5266-5273` | One thread, and one full table scan per text column. | One-scan plan through `bind_replace` + `in_out_function` with multi-core chunk pattern parallelism | W2 S2 (done) |
| **`PERF-07`** | Embeddings | `src/anofox_text_embed_sql.cpp:225-239`; `src/anofox_text_embed.cpp:278-281`; `src/anofox_text_match.cpp:946-956` | Equal strings in a chunk are embedded again each time. | Deduplicate per batch + thread-safe bounded cross-chunk LRU embedding cache | W1 S3 + W2 S4 (done) |
| **`PERF-08`** | PII | `src/anofox_pii.cpp:973-979,3252-3281,3426-3435` | 17 default `std::regex` recognizers scan every value, although most cannot match text without digits. | One shared byte-class scan (`TextScanHints`) as prefilter + full migration of remaining recognizers to `RE2` | W1 S5 + W2 S2 (done) |
| **`PERF-09`** | Text matching | `src/anofox_text_match.cpp:514-518,545` | `FuzzyText` compiles two to four RE2 patterns per call. | Compile once | W1 S3 |
| **`PERF-10`** | Text matching | `src/anofox_text_match.cpp:255-262,283-292,598-605` | Jaro-Winkler runs a one-row DuckDB expression with boxed values per token pair. | Batched host call, flat arrays | W1 S3 |
| **`PERF-11`** | Dedupe | `src/include/anofox_text_dedupe_kernel.hpp:158-159`; `src/anofox_text_dedupe.cpp:223-237,272`; `src/anofox_text_match.cpp:1129,1185-1255` | Both directions build boxed diagnostics that `clusters` mode discards; 3 KB embeddings are copied per access. | Return embeddings by `const` reference; build diagnostics only for `pairs`; share symmetric metrics across orientations | W1 S3 |
| **`PERF-12`** | Email DNS | `src/anofox_email_dns.cpp:384-390,461-472,510-512`; `src/anofox_email.cpp:576-586,628-636` | Lookups are serial, and timeouts are not cached: 10,000 rows on one dead domain wait for hours. | Cache timeouts briefly; interrupt checks; async c-ares `ResolveBatch` per chunk + single-flight dedup | W1 S4 + W2 S5 (done) |
| **`PERF-13`** | Email SMTP | `src/anofox_email_smtp.cpp:775-946,1021-1034` | A new TCP and SMTP session per address; a dead MX host is retried for every row. | Interrupt checks; chunk-scoped MX session pooling (`VerifyBatch` via `RSET`) + bounded dead-host cache | W1 S4 + W2 S5 (done) |
| **`PERF-14`** | Postal | `src/anofox_postal.cpp:192,228-250,252-280,576-597` | One process-wide lock covers parsing and writing the result vector. | Check `initialized` before locking; release lock before writing; per-chunk `string_view` deduplication | W1 S4 + W2 S5 (done) |
| **`PERF-15`**, `CI P2-8`† | Tracing | `src/anofox_trace.cpp:74-78`; `src/anofox_outlier_tree.cpp:252-255`; `src/anofox_phonenumber.cpp:251-252,316-317,362-363,535-536`; `src/anofox_email.cpp:412,421-424` | Debug messages are built for every row before the level check discards them. | `AnofoxTraceLazy` for messages on hot paths | W1 S2 (helper, OutlierTree), W1 S4 (phone, email) |
| **`PERF-16`** | OutlierTree | `src/anofox_outlier_tree.cpp:343,363-369` | Every rare category rescans all rows. At the limit, `break` leaves only the inner loop. | Bucket rows by category; leave both loops | W1 S2 |
| **`PERF-17`** | OutlierTree | `src/anofox_outlier_tree.cpp:54-62,420-436,628,642` | Full sorts only to get quartiles; target columns run serially, without interrupt checks. | `nth_element`, interrupts, deterministic parallel targets, cached root split points | W1 S2 + W2 S1 (done) |
| **`PERF-18`** | Isolation Forest | `src/anofox_isolation_forest.cpp:1189-1193,1244-1253` | Each weighted draw shifts the prefix sums: about 1.3 × 10^10 updates at 1M rows. | Fenwick tree | W1 S2 |
| **`PERF-19`** | Isolation Forest | `src/anofox_isolation_forest.cpp:1106-1111,1467-1483`; `src/include/anofox_isolation_forest.hpp:106-131` | Scoring runs on one thread over nodes of about 230 bytes. | Compact flat node array + parallel scoring | W1 S2 + W2 S1 (done) |
| **`PERF-20`** | Profiling | `src/anofox_profile.cpp:900-939` | `profile_correlations` ranks each column once per pair: 380 sorts instead of 20 for 20 columns. | Rank clean columns once in one CTE, with the average ranks of `CORR-05` | W1 S2 |
| **`CI P1-1`** | C++ tests | `CMakeLists.txt:422-448`; `test/cpp/test_ner_lru_cache.cpp:94`; `test/cpp/test_text_match_rules.cpp`; `test/cpp/test_text_type_detection.cpp` | 25 standalone tests are built in CI but never run; two more `main()` files are not built at all. | Folded all 25 cases and both `main()` files into `unittest` (`anofox_tabular_unittest_tests`) | W1 S6 + W2 S7 (done) |
| **`CI P1-2`** | Telemetry | `src/anofox_tabular_extension.cpp:54-60,104-117` | Loading the extension in a second database turns telemetry back on, although the first opted out. | Sticky opt-out for the process | W1 S4 |
| **`CI P1-4`** | Tests | `test/sql/anofox_text_dedupe_retrieval_ann.test:5`; `test/sql/anofox_text_extract_models.test:4`; `.github/workflows/TextModelTests.yml:56,226-228` | ANN dedupe, real `text_extract` inference, four address-match tests and `text_e2e_*` run in no automatic job. | Weekly Linux job (`weekly-full-linux`) with libpostal, all models, and ANN extensions | W2 S7 (done) |
| **`CI P1-5`** | Python tests | `.github/workflows/publish_python.yml:3-26`; `.github/workflows/_extension_smoke_test.yml:130-132`; `python/tests/conftest.py:56-59` | 33 of 36 Python test files never run in CI, and a missing extension skips instead of failing. | `ANOFOX_REQUIRE_EXT`, `ANOFOX_TEST_OFFLINE`, full offline suite on Linux v2.0.1 (Python 3.11) and v1.5.6 (Python 3.10) | W1 S6 + W2 S7 (done) |
| **`CI P1-6`** | Examples, docs | `Makefile:186-187`; `.github/workflows/Next20Tests.yml:95-100`; `scripts/check_doc_snippets.py:625-645` | The 16 examples never run in CI. `check-docs` runs only on macOS 2.0.1 and ignores the query output. | `make check-examples` in CI, v1.5.6 smoke checks, and `-- expect:` output assertions in `check_doc_snippets.py` | W1 S6 + W2 S7 (done) |
| **`CI P1-7`** | Workflows | `.github/workflows/MainDistributionPipeline.yml:5-10`; `.github/workflows/NERTests.yml:3-29`; `.github/workflows/TextModelTests.yml:4-29` | Docs-only changes and `py-v*` tags start the full C++ and model matrices. | `v*` tags only; `paths-ignore` on pull requests; `paths` on model test pushes | W1 S6 |
| **`CI P1-8`** | Release | `.github/workflows/MainDistributionPipeline.yml:46,54,96,105`; `python/src/anofox/_loader.py:282-287` | Every push to `main` overwrites the public `latest` binaries before the NER, text and 2.0 suites finish. | Separate `nightly/` S3 prefix for `main`; `deploy_latest` restricted to `v*` tags | W2 S7 (done) |
| **`CI P1-9`** | Text models | `src/anofox_text_runtime.cpp:189-199`; `src/anofox_text_embed_registry.inc:4` | One attempt with a 600 s limit: the 1.11 GB default model cannot be downloaded below about 1.85 MB/s. | Low-speed timeout; retries that resume | W1 S3 |
| **`CI P1-10`** | Benchmarks | `.github/workflows/TextModelTests.yml:67-70`; `.github/workflows/NERTests.yml:206-216`; `docs/dev/testing.md:109,357-369` | No CI job checks speed, memory or scaling; the release parity checks are manual. | Weekly `bench/ci_perf_gates.py` ratio/memory gates + `check_invariance.py` in `weekly-full-linux` | W2 S7 (done) |

### 3.3 P2 — Medium (49)

| Persona IDs | Area | Location | Finding | Fix | Status |
|-------------|------|----------|---------|-----|--------|
| **`CORR-07`** | VAT | `src/anofox_vat_checksum.cpp:127-147` | Spanish IDs starting with `K`, `L` or `M` are checked with the company rule instead of modulo 23. | Use the AEAT DNI mod-23 letter (RD 1065/2007 / Orden EHA/451/2008) and reject trailing digits on `X`/`Y`/`Z` NIEs | W2 S5 (done) |
| **`CORR-08`** | Profiling | `src/anofox_profile.cpp:83-102` | An `ENUM` whose labels contain `INT` or `DATE` is classified as numeric or temporal. | Classify by `LogicalTypeId` | W1 S2 |
| **`CORR-09`** | Data quality | `src/anofox_check.cpp:1036,1045-1046,1064`; `src/anofox_check_suite.cpp:1620-1626` | `NaN` days in the baseline make the IQR bounds `NaN` and raise a false alarm. | Aggregate finite values only | W2 S3 (done) |
| **`CORR-10`**, `P2-09` | Email SMTP | `src/anofox_email_smtp.cpp:730-776,852-860` | Every connect failure returns early, so further addresses are never tried (for example IPv4 after IPv6). | Continue with the next address unless the overall deadline has passed | W1 S4 |
| **`CORR-11`** | Email SMTP | `src/anofox_email_smtp.cpp:1042-1048`; `src/anofox_email.cpp:65-78` | Only the last MX failure counts, so a temporary failure can become "invalid". | Prefer the temporary reason | W1 S4 |
| **`CORR-12`** | Email DNS | `src/anofox_email_dns.cpp:384-390,588-602` | After an MX timeout or `SERVFAIL`, the address record is used as mail host and cached. | Fall back only if the domain has no MX record | W1 S4 |
| **`CORR-13`**, `P2-01` | Email SMTP | `src/anofox_email_smtp.cpp:604` | `send()` on a reset connection raises `SIGPIPE` and can end the host process. | `MSG_NOSIGNAL`; `SO_NOSIGPIPE` on macOS | W1 S4 |
| **`CORR-14`** | Money | `src/anofox_money.cpp:117-128,601-602` | Where `long double` has 64 bits (Windows, macOS ARM), multiplication loses digits above 2^53 thousandths; `money_in_range` does so everywhere. | Portable `UInt128` exact integer arithmetic | W2 S5 (done) |
| **`CORR-15`** | Isolation Forest | `src/anofox_isolation_forest.cpp:533-543,1000-1008` | The path-length approximation is wrong for small leaves: 0.154 instead of 1.0 for two samples. | Exact values for small sizes (`n <= 64` harmonic table, `n == 2 -> 1.0`) | W2 S1 (done) |
| **`CORR-16`** | Anomaly, data quality | `src/anofox_isolation_forest.cpp:203-218`; `src/anofox_outlier_tree.cpp:287-288,360-361`; `src/anofox_check.cpp:185-187,698` | Hash order, unbroken ties and samples without `ORDER BY` make results vary between runs or platforms. | Sort before shuffling; add tie-breakers and `ORDER BY` | W1 S2 + W2 S1 + W2 S3 (done) |
| **`P2-02`** | PEG dialect | `src/anofox_peg_dialect.cpp:976-992` | `WARN` and `EXPECT` bounds are ignored with `ON VIOLATION`: rows are dropped anyway. | Reject the combination | W1 S1 |
| **`P2-03`** | PEG dialect | `src/anofox_peg_dialect.cpp:605,608,668` | Every boolean option value other than `true` means false, including `1` and typos. | Cast to `BOOLEAN`; throw on failure | W1 S1 |
| **`P2-05`**, `CORR-21` | Shared SQL helpers | `src/anofox_sql_utils.cpp:246-266`; `src/anofox_pii.cpp:4790-4798`; `src/anofox_check_suite.cpp:383-399,1525-1527`; `src/anofox_peg_dialect.cpp:445,452,1197,1214,1580` | Column lists are split at every comma, also inside quoted names. | Quote-aware splitting; keep JSON arrays as lists | W1 S1 + W2 S2 + W2 S3 (done) |
| **`P2-06`** | PEG dialect | `src/anofox_peg_dialect.cpp:465-471`; `src/anofox_check_suite.cpp:1354-1355` | `VALUES ... IN` compares text in suites but typed values per row, so `DOUBLE` columns fail in suites. | One typed predicate for both | W2 S3 (done) |
| **`P2-07`** | PEG dialect | `src/anofox_peg_dialect.cpp:2013,2036-2041,2143` | Rule keywords win over columns of the same name: `volume > 5` checks the row count. | Document quoting; ordered choice for tables named `sql` | W2 S3 (done) |
| **`P2-11`** | PII | `src/anofox_pii.cpp:3636-3651` | `HASH` masking is unsalted and 64 bits long; phone and tax numbers can be recovered by brute force. | Optional HMAC-SHA-256 key (`anofox_pii_hash_key`, redacted) | W2 S2 (done) |
| **`P2-12`** | Profiling | `src/anofox_profile.cpp:181-190` | `profile_summary` reports 0 NULLs when its query fails. | Raise the error (`bind_replace` query) | W2 S1 (done) |
| **`P2-13`**, `PERF-12`†, `PERF-13`†, `CI P1-3`† | Email, postal | `src/anofox_email_smtp.cpp:202`; `src/anofox_postal.cpp:313-393` | Cancelling a query stops neither email checks nor postal downloads. The postal lock can be held for up to 76.5 minutes. | Interrupt checks in network loops, downloads and retry waits | W1 S4 |
| **`UX-18`** | API | `src/anofox_profile.cpp:1131-1133,1177,1219-1221`; `src/anofox_text_match_records.cpp:59-64`; `src/anofox_text_dedupe.cpp:410-411` | `use_decide` defaults and the model parameter name differ between functions. | Accept `model` and `decide_model`; reject conflicts and unused options when `use_decide := false` | W2 S1 + W2 S4 (done) |
| **`UX-19`** | Diff | `src/anofox_diff.cpp:641-683,774-784`; `python/src/anofox/diff.py:79-101` | `diff_hashdiff` declares bisection parameters only to reject them and lacks `compare_columns`. | Add `compare_columns` (SQL, PEG & Python); document reserved parameters | W2 S3 + W2 S6 (done) |
| **`UX-20`**, `P3-02` | PEG dialect | `src/anofox_peg_dialect.cpp:214-216,223-225,1053-1054,1078` | `EVENTS` bounds are cut to six decimals; invalid options raise `InternalException`. | Full precision (`setprecision(17)`); `ParserException` naming verb & option | W2 S3 (done) |
| **`UX-21`** | Docs, examples | `src/anofox_peg_dialect.cpp:637-650,688-697`; `examples/11_nordwind_supplier_feed/compute.sql:22-32,103-112` | `label: rule` is barely documented; examples 11 to 14 map generated names by position. | Document labels and use them in examples `11..14` | W2 S7 (done) |
| **`UX-22`** | Skills | `plugins/anofox-tabular/skills/anofox-tabular-data-quality/SKILL.md:550`; `plugins/anofox-tabular/skills/anofox-tabular-anomaly/SKILL.md:483-485`; `plugins/anofox-tabular/.claude-plugin/plugin.json:3` | The skills mention the dialect in one paragraph, without its pitfalls. | Short reference, pitfalls, and dialect eval (`data-quality-tabular-dialect`) | W2 S7 (done) |
| **`UX-23`** | Python | `python/src/anofox/__init__.py:61-62,78-88`; `python/src/anofox/_utils.py:68`; `python/src/anofox/pii.py:239-241` | `connect()` allows unsigned extensions and downloads by default. DataFrames become permanent tables, although the docs call them temporary. | `connect(offline=True)`, refined `allow_unsigned=None`, `CREATE TEMP TABLE` staging, corrected docstrings | W2 S6 (done) |
| **`PERF-21`** | Embeddings | `src/anofox_text_embed.cpp:212,302-310`; `src/anofox_text_runtime.cpp:633-637` | One batch in flight per caller leaves most executors idle on long texts. | Bounded asynchronous batch pipelining (`SubmitBatch` / `RunBatchesPipelined`) | W2 S4 (done) |
| **`PERF-22`** | Catalogue | `src/anofox_text_catalogue.cpp:276-278,377`; `src/anofox_text_runtime.cpp:319-327` | One workspace lock serializes callers, who poll every 10 ms. | Condition-variable interruptible semaphore + memory-budgeted multi-slot workspaces | W2 S4 (done) |
| **`PERF-23`** | Text runtime | `src/include/anofox_text_runtime.hpp:115-122`; `src/anofox_text_catalogue_storage.inc:390`; `src/include/anofox_text_dedupe_kernel.hpp:51` | Worker counts are capped at 8. | Configurable `anofox_tab_text_max_workers` (`1..64`, default `8`) | W2 S4 (done) |
| **`PERF-24`** | Catalogue | `src/anofox_text_catalogue_storage.inc:287-298,306-329` | A spilled catalogue is read again per batch, value by value. | Direct `UnifiedVectorFormat` decoding + background block prefetch | W2 S4 (done) |
| **`PERF-25`** | Dedupe | `src/include/anofox_text_dedupe_rows.hpp:87-88,173-177,185-189` | Each fuzzy field stores a 3 KB vector, also for repeated values: about 12 GB at 1M rows with three fields. | Spillable actual-dim `ManagedFloatStore` + SHA-256 interned vectors | W2 S4 (done) |
| **`PERF-26`** | Text scoring | `src/include/anofox_text_catalogue_score.hpp:20-24,27-31` | The dot product widens to `double` and is scalar without AVX. | Float32 SIMD prefilter (`AVX2`/`FMA`/`NEON`/scalar) with proven `1e-4` bound + exact `CatalogueDotScore` for survivors | W2 S4 (done) |
| **`PERF-27`** | PII audit | `src/anofox_pii.cpp:3710,4980-4986,4989-5002` | Matching rows are detected twice, and the text is copied per match. | `DetectBatch` and `MaskFromMatches`; store each text once | W1 S5 |
| **`PERF-28`** | PII | `src/anofox_pii.cpp:4228-4232,4260-4266` | `pii_detect_batch` boxes every value and batches only within one row. | Direct vector access; one chunk-wide `DetectTexts` batch | W2 S2 (done) |
| **`PERF-29`** | PII | `src/anofox_pii.cpp:3316-3328` | `ValidateType` runs a pattern search whose result does not matter. | `HasStandaloneValidator()` skips redundant scan for standalone validators | W2 S2 (done) |
| **`PERF-30`** | Isolation Forest | `src/anofox_isolation_forest.cpp:1054-1060,1358-1363` | Every tree shuffles all row indices to draw 256. | Floyd $O(S)$ sampling | W2 S1 (done) |
| **`PERF-31`** | Anomaly | `src/anofox_metric.cpp:1151,1179-1208,1516,1546-1555` | One heap vector per row: about 560 MB instead of 80 MB for 10M single-column rows. | Contiguous flat matrix (`FitFlat` / `ScoreBatchFlat`) | W2 S1 (done) |
| **`PERF-32`**, `UX-07`† | Profiling | `src/anofox_profile.cpp:163-192,214-220,285` | `profile_summary` scans the table at bind, so `EXPLAIN` does too, and groups by whole rows. | Single-pass `bind_replace` query at execution (zero bind scans) | W2 S1 (done) |
| **`PERF-33`**, `UX-19`† | Diff | `src/anofox_diff.cpp:497-510,545-553,571-576,644-645` | Diffs join all payload columns, and the key check appears twice; `diff_hashdiff` uses the same plan. | One `MATERIALIZED` key guard; `diff_hashdiff` joins on `(keys, row_hash)` first | W2 S3 (done) |
| **`PERF-34`** | Phone | `src/anofox_phonenumber.cpp:547-553,620-625,1070-1073,1110-1112` | Every invalid number throws and catches an exception to return `NULL`. | Non-throwing `TryFormat` and `TryGetRegion` | W2 S5 (done) |
| **`PERF-35`** | VAT | `src/anofox_vat_country.cpp:95-102,119-137`; `src/anofox_vat.cpp:218-221` | `std::regex` for simple fixed patterns; input is normalized several times. | Table-driven ASCII predicates; single normalization | W2 S5 (done) |
| **`PERF-36`** | Email DNS | `src/anofox_email_dns.cpp:347-349,359-376` | A full DNS cache is scanned twice under a lock on every insert. | O(1) dual-queue FIFO eviction | W2 S5 (done) |
| **`CI P2-1`** | C++ tests | `test/cpp/test_ner_fp32_parity.cpp:29-34`; `test/cpp/test_text_embed.cpp:56-61,67-72`; `test/cpp/test_text_extract.cpp:95-100`; `test/cpp/test_tokenizer_unigram.cpp:64-67`; `test/cpp/test_text_dedupe_formula.cpp:349-350` | Parity tests count as passed when their fixtures are missing. | Shared `test_fixture_env.hpp` (`RequireFixtureEnv`) failing when `ANOFOX_REQUIRE_FIXTURES=1` | W2 S7 (done) |
| **`CI P2-2`** | Distribution | `Makefile:71-75`; `.github/workflows/Next20Tests.yml:89-93` | Distribution jobs do not notice when all SQL tests skip; only `Next20Tests.yml` does. | Hardened `Makefile` guard (pipefail, >=200 tests, fail on skipped `anofox_tabular`/postal) | W2 S7 (done) |
| **`CI P2-3`** | Smoke test | `scripts/smoke_test.py:38,181-185` | The smoke query passes when it prints `false`. | Exact `"true"` check + PEG dialect + Linux postal check | W2 S7 (done) |
| **`CI P2-4`** | Deploy | `scripts/extension-upload.sh:86-91,109-122`; `.github/workflows/_extension_deploy.yml:90-91` | Missing AWS credentials count as success; archive and checksum are uploaded separately; one failure cancels the other platforms. | Fail without credentials; `fail-fast: false`; post-upload S3 readback SHA-256 verification | W2 S7 (done) |
| **`CI P2-5`** | Supply chain | `scripts/install-deps-ci.sh:60,106,155,201`; `.github/workflows/_extension_deploy.yml:101`; `.github/workflows/publish_python.yml:66` | libpostal is cloned from its latest commit, and release actions use mutable tags. | SHA-pinned `libpostal` commit and GitHub Actions | W2 S7 (done) |
| **`CI P2-6`** | Python release | `.github/workflows/publish_python.yml:1-45` | Neither the tag nor the wheel is checked before an upload that cannot be undone. | Read-only permissions; tag vs version check; wheel import on Python 3.10 and 3.11 | W1 S6 + W2 S7 (done) |
| **`CI P2-7`** | Telemetry tests | `test/sql/telemetry.test:10-23` | The telemetry test only checks that `SET` works. | Strengthened `telemetry.test` + `test/cpp/test_telemetry_sink.cpp` loopback HTTP sink | W2 S7 (done) |
| **`CI P2-8`**, `P3-09` | Tracing | `src/anofox_phonenumber.cpp:611`; `src/anofox_pii.cpp:2369,2555`; `src/anofox_email.cpp:388-389` | Debug and trace messages contain raw phone numbers, email addresses and possible API keys. | Scrubbed raw PII/email/phone/secrets across PII, email, and phone logs | W2 S2 + W2 S5 (done) |
| **`CI P2-10`** | Telemetry | `posthog-telemetry/src/telemetry.cpp:338-343,383-398`; `posthog-telemetry/include/telemetry.hpp:125-141` | Process exit waits for a running telemetry request, for seconds without network. | Cancel the request and cap shutdown wait in external `posthog-telemetry` submodule | External submodule (`posthog-telemetry`) |

### 3.4 P3 — Low (23)

| Persona IDs | Area | Location | Finding | Fix | Status |
|-------------|------|----------|---------|-----|--------|
| **`CORR-18`** | OutlierTree | `src/anofox_outlier_tree.cpp:234,343,988-996` | `NaN` passes the parameter checks; one case is undefined behavior. | Require finite values | W1 S2 |
| **`CORR-19`** | Isolation Forest | `src/anofox_isolation_forest.cpp:134,366,482` | Split ranges above the largest `double` give infinite splits. | Interpolate from a unit sample | W1 S2 |
| **`CORR-20`** | Options | `src/anofox_check.cpp:1336,1397,1567`; `src/anofox_metric.cpp:844,856` | `::tolower` on signed `char` is undefined for non-ASCII input. | `StringUtil::Lower` / `LowerOption` | W1 S1 (`anofox_check`), W1 S2 (`anofox_metric`) |
| **`CORR-22`** | PII | `src/anofox_pii.cpp:1572-1583` | German tax IDs with a digit repeated four or more times are accepted. | Reject leading `'0'` and digit counts above three | W2 S2 (done) |
| **`P3-01`** | PEG dialect | `src/anofox_peg_dialect.cpp:297-306` | `EXTRACT` option names are spliced unquoted. | Allow-list (`threshold`, `model`) and quote | W2 S3 (done) |
| **`P3-03`** | PEG dialect | `src/anofox_peg_dialect.cpp:684-686,769,777` | Values are cut at an embedded NUL byte in the JSON spec. | Length-based `yyjson_mut_*_strncpy` / `yyjson_get_len` | W2 S3 (done) |
| **`P3-04`** | PEG dialect | `src/anofox_peg_dialect.cpp:2211-2217,2227-2233`; `src/include/anofox_peg_dialect.hpp:18` | Dialect support is reported even if registration failed; header and source probe different files. | Record the result; one feature macro | W1 S1 |
| **`P3-05`** | PEG dialect | `src/anofox_peg_dialect.cpp:1001-1002` | `TAG` evaluates each predicate twice, so volatile ones can contradict themselves. | Compute `_failed_checks` once and derive `_check_passed` | W2 S3 (done) |
| **`P3-06`** | Text runtime | `src/anofox_text_runtime.cpp:163,374-375,379` | The external-access check depends on a thread-local scope. All current callers set it. | Pass `ClientContext *` explicitly; fail closed without authorizing context | W2 S4 (done) |
| **`P3-07`** | Text runtime | `src/anofox_text_runtime.cpp:493-497`; `src/anofox_text_embed_sql.cpp:207` | Weights are verified by path and then opened again, so a local process could swap the file. | Verify SHA-256 directly on the `MappedFile` memory buffer | W2 S4 (done) |
| **`P3-08`** | PII | `src/anofox_pii.cpp:2642-2646,3644-3645` | `SHA256()` failures are not checked. | Check and throw on all OpenSSL `SHA256()` / `HMAC()` failures | W2 S2 (done) |
| **`P3-10`** | Email | `src/anofox_email.cpp:903,909,926,932` | Functions that use the network are declared `CONSISTENT` and may run during planning. | `CONSISTENT_WITHIN_QUERY` | W1 S4 |
| **`P3-11`** | Profiling | `src/anofox_profile.cpp:134,179,215,219,685,726,899` | Profiling bypasses `BuildQueryTableRef`, so names with embedded quotes fail on v1.5.6. | Use `RequireRelationColumns` + `BuildQueryTableRef` | W2 S1 (done) |
| **`P3-12`** | Postal | `src/anofox_postal.cpp:107-116` | `tar` inherits `PATH` and `TAR_OPTIONS`. | Minimal sanitized environment + `--no-same-owner` | W2 S5 (done) |
| **`UX-24`** | Docs | `docs/guides/tabular-sql-dialect.md:31-33,618-620`; `docs/api/11-integration-contract.md:136-140`; `docs/reference/configuration.md:161` | Three passages contradict the code: `TABULAR DEDUPE`, the list of check types, and `spdlog` tracing. | Correct them | W2 S7 (done) |
| **`UX-25`** | Examples | `examples/11_nordwind_supplier_feed/compute.sql:164,406`; `src/anofox_diff.cpp:717`; `examples/11_nordwind_supplier_feed/decide_plot.sql:8` | Example 11 sorts on `type_changed`, but the function returns `retyped`; three files contain a developer's path. | Use `retyped` and `$DECIDE_DUCKDB` | W2 S7 (done) |
| **`UX-26`** | NER | `src/anofox_pii.cpp:4551` | `anofox_ner_status()` still calls its column `onnx_available`. | Add `ner_available`; deprecate `onnx_available` | W2 S2 (done) |
| **`PERF-37`** | NER | `src/anofox_ner.cpp:878-884,1140-1141`; `src/include/anofox_statement_settings.hpp:29-35` | Settings are copied under a lock several times per text. | `shared_ptr<const T>` snapshot once per call | W2 S2 (done) |
| **`PERF-38`** | Text matching | `src/anofox_text_match.cpp:932-935`; `src/anofox_text_embed.cpp:278-281` | `text_match_score` tokenizes both inputs twice. | `EmbedTokens` / cached lookup reuses tokens | W2 S4 (done) |
| **`PERF-39`** | Money | `src/anofox_money.cpp:166-170,207-209,241-245`; `src/anofox_money_currency.cpp:75-87` | `money()` looks up a constant currency for every row. | `CONSTANT_VECTOR` fast path + last-seen cache | W2 S5 (done) |
| **`CI P3-1`** | Workflows, docs | `.github/workflows/MainDistributionPipeline.yml:60-63,74-76`; `.github/workflows/Next20Tests.yml:2-4`; `docs/dev/updating-duckdb.md:132-134` | Comments say the 2.0 distribution jobs skip the SQL tests; they run 324 test cases. | Correct the comments in workflows and `docs/dev/updating-duckdb.md` | W1 S6 + W2 S7 (done) |
| **`CI P3-2`**, `UX-24`† | Build | `CMakeLists.txt:24,284-297`; `src/anofox_trace.cpp:85` | `spdlog` is fetched, linked and documented, but `src/` does not use it. | Removed from `CMakeLists.txt`, `vcpkg.json`, `CLAUDE.md`, and docs | W2 S7 (done) |
| **`CI P3-3`** | Tests | `test/sql/anofox_postal.test.disabled:7`; `test/sql/anofox_postal.test_disabled:7` | Two identical disabled tests call functions that no longer exist. | Deleted both | W2 S7 (done) |

---

## 4. Remediation roadmap

### 4.1 Wave 1: six parallel slices

| Slice | Outcome | Canonical findings |
|-------|---------|--------------------|
| **S1** `fix-peg-dq` | Dialect and suite gates quote names, fail closed and compose with other grammars | `P0-01`, `P0-02`, `P0-05`, `P1-03`, `P2-02`, `P2-03`, `P2-05` (core), `P3-04`, `UX-01`, `UX-02`, `UX-03`, `UX-04`, `UX-10`, `UX-12`, `CORR-06`, `CORR-20` (`anofox_check`), `CI P0-1` (PEG) |
| **S2** `fix-anomaly-prof` | Anomaly detection and profiling are bounded, interruptible and correct with ties and `NaN` | `PERF-01`, `PERF-02`, `PERF-15` to `PERF-20`, `CORR-03` (anomaly, profiling), `CORR-04`, `CORR-05`, `CORR-08`, `CORR-16` (OutlierTree), `CORR-18`, `CORR-19`, `CORR-20` (`anofox_metric`), `UX-16` (variable) |
| **S3** `fix-text-ml` | Matching no longer crashes; embedding and dedupe skip repeated work; downloads resume | `CORR-01` (matching), `PERF-03`, `PERF-04`, `PERF-07`, `PERF-09`, `PERF-10`, `PERF-11`, `CI P0-1` (dedupe), `CI P1-9` |
| **S4** `fix-net-master` | Network access follows DuckDB's settings and can be cancelled in email checks and postal downloads | `P0-03`, `P0-04`, `P1-06`, `P1-07`, `P2-13` (email + postal), `P3-10`, `CORR-10`, `CORR-11`, `CORR-12`, `CORR-13`, `PERF-12` to `PERF-14`, `PERF-15` (phone, email, postal), `UX-16` (money), `CI P1-2` (`CORR-07` deferred to W2) |
| **S5** `fix-pii-ner-2` | PII functions fail closed and batch NER | `CORR-01` (PII), `CORR-03` (PII), `P0-06`, `P1-01`, `UX-06`, `UX-08`, `UX-16` (PII), `UX-17`, `PERF-05`, `PERF-08`, `PERF-27` |
| **S6** `fix-ci-tests` | Existing tests run in CI; docs changes no longer start the C++ matrix | `CI P0-2`, `CI P1-1`, `CI P1-5`, `CI P1-6`, `CI P1-7`, `CI P2-6`, `CI P3-1` |

**For the integrator**

- **CI changes prove themselves in CI.** Slice 6 changes the build and the workflows; its first pipeline run is the test.
- **First-time test runs.** The six postal SQL tests, 25 standalone C++ tests, 45 renamed C++ tests and the Python wrapper tests have not run in CI before. They may reveal existing failures.
- **Same code, two findings.** `CORR-05` and `PERF-20` change the same query: the fast path must use average ranks. `CORR-04` and `PERF-18` both change weighted sampling.
- **Required checks.** `CI P1-7` uses `paths-ignore`. If branch protection requires a skipped workflow, docs-only pull requests stay pending.
- **Behavior changes for the release notes:** rejected rules without a bound (`UX-02`), strict bounds (`UX-03`), unknown options as errors (`UX-10`), opt-in for remote models (`UX-04`), blocked private SMTP targets (`P1-06`), errors instead of incomplete PII results (`P0-06`, `P1-01`), and new Spearman values with ties (`CORR-05`).

### 4.2 Wave 2: engineering themes in priority order

1. **`TABLE` inputs and `bind_replace`** (`UX-07`, `UX-11`, `PERF-06`, `PERF-32`, `PERF-33`). Removes the sibling connection: `TEMP` tables, CTEs and transactions work, and DuckDB parallelizes the scan. This is the only P0 fully in Wave 2, so it comes first.
2. **Remaining correctness and fail-open cases** (`CORR-09`, `CORR-11`, `CORR-12`, `CORR-14` to `CORR-16`, `CORR-19`, `CORR-20`, `CORR-22`, `P2-02`, `P2-03`, `P2-05` to `P2-07`, `P2-12`, `UX-20`). Mostly small and local.
3. **Release gates and CI scaling** (`CI P1-4`, `CI P1-8`, `CI P1-10`, `CI P2-1` to `CI P2-5`, `CI P2-7`). Separate `nightly` from `latest`, add weekly model, ANN and scaling jobs, and finish the rest of `CI P0-1`, `CI P0-2`, `CI P1-1`, `CI P1-5`, `CI P1-6` and `CI P2-6`.
4. **Security, privacy and cryptography** (`P2-11`, `P3-01`, `P3-03` to `P3-08`, `P3-11`, `P3-12`, `CI P2-8`, `CI P2-10`, and the libpostal digests of `P1-07`).
5. **Text runtime and `anofox-ggml-adapter`** (`PERF-04` adapter part, `PERF-03` ANN prefilter, `PERF-10`, `PERF-21` to `PERF-26`, `PERF-38`, and the rest of `PERF-07` and `PERF-11`). Dynamic tensor binding lets `text_extract` reuse its compiled graph.
6. **Network concurrency** (rest of `PERF-12`, `PERF-13`, `PERF-14` and `P2-13`; `PERF-36`). Async c-ares, SMTP pooling, interruptible postal downloads.
7. **API, Python SDK and contract parity** (`UX-13` to `UX-15`, `UX-18`, `UX-19`, `UX-23`, `UX-26`, the composition test of `UX-01` and the default trace level of `UX-16`).
8. **Remaining hot paths** (`PERF-27` to `PERF-31`, `PERF-34`, `PERF-35`, `PERF-37`, `PERF-39`, the RE2 part of `PERF-08`, and the parallel parts of `PERF-02`, `PERF-17` and `PERF-19`).
9. **Docs, examples and cleanup** (`UX-21`, `UX-22`, `UX-24`, `UX-25`, `CI P3-1` docs part, `CI P3-2`, `CI P3-3`).

**Decisions for the maintainers**

- Default trace level `warn` instead of `info` (`UX-16`)
- `anofox_ner_required = true` as default when NER types are requested (`UX-06`)
- `include_values := false` as default (`UX-17`)
- What `latest` means for downloads (`CI P1-8`)
- New Isolation Forest results for a given seed (`PERF-30`; `PERF-18` in Wave 1 may also change them)

---

## 5. Verified clean and strong foundations

The personas checked these areas and found them sound. Exceptions refer to section 3.

**SQL generation**
- `EscapeSqlStringLiteral`, `QuoteSqlIdentifier`, `QuoteLiteral`, `QuoteIdent` and `ParseSubquery` are correct. Checks, diff, catalogue, dedupe and record matching use them consistently.
- Generated dialect SQL must parse to exactly one `SELECT`, which rules out stacked statements.
- Every dialect verb has a `SQL` audit mode, built from the same statement as execution.
- `ON VIOLATION` predicates fail closed on `NULL`.

**Isolation and concurrency**
- `opus-correct` found no data races. Dedupe shares state without a lock, but DuckDB runs it on one thread.
- Settings are snapshotted per statement.
- Sibling connections copy `search_path`, time zone and calendar. They reject uncommitted changes at bind (exception: `CORR-03`).
- Data quality checks, diffs, text functions and `profile_semantic_types` work with `TEMP` tables.
- Trace settings are atomic, and output is serialized under a mutex.

**Downloads and model files**
- Text and NER downloads use protocol allow-lists, a size cap, SHA-256 checks before an atomic rename, and interrupt checks. Only the timeout and retries need work (`CI P1-9`).
- The safetensors reader checks header size, overflow, byte ranges, overlap and alignment. Model names cannot escape the cache directory.

**Network code**
- SMTP uses `poll()`, closes sockets through RAII, limits line and response size, and enforces an overall deadline.
- Email and check patterns use linear-time RE2.
- Postal starts `tar` without a shell and keeps TLS verification on.

**Performance**
- Sibling queries stream their results. NER batches are deduplicated and grouped by length in `pii_detect`, and catalogue mapping deduplicates its input.
- Overlap resolution takes O(n log n).
- Money uses `DECIMAL(18,3)`. The precision limits are in `CORR-14`.

**Tests and release**
- The SQL suite runs 324 test cases with 25,421 assertions in the checked Linux v2.0.1 distribution job, before deployment.
- The NER and text SQL runners fail on skipped files. NER tests cover three platforms on two DuckDB lines.
- Pull requests and `py-v*` tags cannot overwrite the published binaries.
- `audit.yml` checks headers, the plugin and the snippet checker on every pull request.

**Usability**
- Most binder errors suggest a concrete fix.
- The dialect uses the default tokenizer, reserves no keywords and replaces no DuckDB rules, so the move to `GrammarExtension` is mostly mechanical.
