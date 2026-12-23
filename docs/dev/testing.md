# Testing

> Run the SQL tests, the NER tests and the Python tests.

**Use this page to:**
- Run the whole SQL suite or one file
- Run the tests that need the NER model or libpostal
- Run the Python package tests

## SQL tests

The tests are [sqllogictest](https://duckdb.org/docs/stable/dev/sqllogictest/intro) files in
[`test/sql/`](../../test/sql). Each starts with `require anofox_tabular`.

```bash
make test           # release build, all of test/
make test_debug     # debug build
```

`make test` sets `DATAZOO_DISABLE_TELEMETRY=1`, so test runs send no telemetry. To run one file:

```bash
DATAZOO_DISABLE_TELEMETRY=1 ./build/release/test/unittest test/sql/anofox_vat.test
```

The test runner changes its working directory to the checkout it was built from. When you run a
`unittest` built in another checkout (for example a git worktree), pass the directory:

```bash
DATAZOO_DISABLE_TELEMETRY=1 /path/to/build/release/test/unittest --test-dir "$PWD" test/sql/docs_coverage.test
```

## C++ tests

All Catch2 tests in [`test/cpp/`](../../test/cpp) belong to the CMake target
`anofox_tabular_unittest_tests`, which is linked into the same `unittest` binary, so `make test`
and the CI suites (`unittest "test/*"`) run them on Linux, macOS and Windows. This includes the
NER LRU cache, NER input bounding and RAII handle tests, which used to be a separate program. To
run only the C++ tests (`unittest "test/cpp/*"`):

```bash
make test_cpp                          # release build
make test_cpp CPP_TEST_CONFIG=debug    # debug build
```

Start every test name with `test/`: the `test/*` filter silently leaves out any other name.
`python3 scripts/check_cpp_test_names.py` checks this without a build, also in the Static audits
workflow.

`make test` also fails when the extension did not load into `unittest` (every SQL test would be
skipped), when fewer than 200 test cases ran, or when a build with libpostal skipped its postal
tests.

## Tests that need extra data

| Tests | Guard | How to run |
|-------|-------|------------|
| NER: every test with `require-env NER_AVAILABLE` (`anofox_pii_ner*.test`, `anofox_ner_*.test`, ...) | `require-env NER_AVAILABLE` | `make test_ner`. Needs the ggml adapter build and downloads the default NER model `bert-multi` (~161 MiB) on first run. |
| Non-default NER models: `anofox_ner_model_distilbert_en.test`, `anofox_ner_model_distilbert_multi.test` | `require-env NER_AVAILABLE` and `require-env ANOFOX_TEST_NER_MODELS` | `make test_ner_models`. Downloads ~63 MiB and ~118 MiB on first run. The NER model is chosen once per process, so each file runs in a process of its own; do not set `ANOFOX_TEST_NER_MODELS` for a whole-suite run. |
| NER offline: `anofox_pii_ner_offline.test` | `require-env ANOFOX_TEST_NER_OFFLINE` | Needs a home directory without the model: `uv run --no-project python scripts/run_ner_sql_test.py --offline test/sql/anofox_pii_ner_offline.test` (isolates both HOME and USERPROFILE) |
| Text model tests: `anofox_text_embed_models.test`, `anofox_text_catalogue_*models.test`, `anofox_text_match_*models.test`, ... | `require-env ANOFOX_TEXT_EMBED_MODELS_READY` | `make test_text` (or `make test_text_debug`). Needs cached Granite and E5 embedding models under `~/.duckdb/extensions/anofox/text/` (auto-downloaded from pinned `datazoo/anofox-text-models` commit `d542e9144765b043531a603882f4ed58d31379ba` when `anofox_tab_text_model_base_url` is empty). |
| Text match decide contract: `anofox_text_match_decide.test` | `require-env ANOFOX_TEXT_MATCH_DECIDE_READY` | Run with `anofox_decide` installed and `ANOFOX_TEXT_MATCH_DECIDE_READY=1` (uses `stub`). |
| Text E2E workflows: `test/sql/text_e2e_*.test` | `require-env TEXT_MODELS_AVAILABLE` | `make test_text_e2e`. Runs catalogue mapping, category imputation and semantic profiling with local Granite and local `anofox_decide` (`laya-multilingual`). |
| Postal: `anofox_postal_null.test` | `require-env POSTAL_AVAILABLE` | `make test` sets `POSTAL_AVAILABLE=1` when libpostal is installed |
| Postal data path: `anofox_postal_data_path.test` | `require-env POSTAL_AVAILABLE` and `require-env ANOFOX_TEST_POSTAL_FRESH_PROCESS` | libpostal is initialised once per process and its data path cannot change afterwards, so `make test` runs this file in a process of its own with `ANOFOX_TEST_POSTAL_FRESH_PROCESS=1`; it is skipped in a whole-suite run |
| ANN retrieval: `anofox_text_dedupe_retrieval_ann.test` | `require-env ANOFOX_TEXT_RETRIEVAL_EXTENSIONS_READY` | Checks `retrieval := 'duckir'`, `'vss'` and `'auto'` on a block of more than 2,048 rows. Needs DuckDB 2.0, the `duckir` and `vss` extensions installed, and the cached embedding models: `ANOFOX_TEXT_RETRIEVAL_EXTENSIONS_READY=1 ./build/release/test/unittest --keep-home test/sql/anofox_text_dedupe_retrieval_ann.test` |
| Text extraction: `anofox_text_extract_models.test` | `require-env ANOFOX_TEXT_EXTRACT_MODELS_READY` | Real inference of `text_extract`. Needs the cached `gliner2-multi-v1` model (`text_download_model('gliner2-multi-v1')`; the test itself downloads nothing): `ANOFOX_TEXT_EXTRACT_MODELS_READY=1 ./build/release/test/unittest --keep-home test/sql/anofox_text_extract_models.test` |

`--keep-home` lets the DuckDB 2.0 runner see the models and extensions installed in your home
directory; the v1.5.6 runner has no such flag and always does.

### Fixtures of the C++ model tests

The C++ parity and golden tests read staged model files from the directories in
`ANOFOX_TEST_NER_MODEL_DIR`, `ANOFOX_TEXT_EMBED_FIXTURES`, `ANOFOX_TEXT_EXTRACT_FIXTURES` and
similar variables. Without them a test prints a warning and returns, which Catch counts as
passed. Set `ANOFOX_REQUIRE_FIXTURES=1` (also `true`, `yes` or `on`) in a job that stages the
fixtures: a missing fixture then fails the test. The shared helper is
[`test/cpp/test_fixture_env.hpp`](../../test/cpp/test_fixture_env.hpp).

### Weekly Linux job

The job `weekly-full-linux-v2` in `.github/workflows/TextModelTests.yml` covers what the pull
request jobs leave out. It runs once a week and on `workflow_dispatch`, on Linux with DuckDB
v2.0.1. It builds the extension with libpostal, provisions the Granite, E5 and GLiNER2 models, the
postal data and the `duckir` and `vss` extensions, sets the variables above, and runs:

- `anofox_text_dedupe_retrieval_ann.test` and `anofox_text_extract_models.test`;
- the four text matching tests that need postal data: `anofox_text_match_address_v2.test`,
  `anofox_text_match_models.test`, `anofox_text_match_parity_regression.test` and
  `anofox_text_match_phase_x.test`;
- `bench/text/dedupe/check_invariance.py --one`;
- the performance gates below, with `--require-peg`.

A skipped test fails the job. The last two write reports, which the job uploads as an artifact.

## Performance gates

`bench/ci_perf_gates.py` checks a release build on Linux or macOS, offline and without a model:

| Gate | Checks |
|------|--------|
| `dedupe-scaling` | `text_dedupe_clusters` on 2N rows with `retrieval := 'exact'` takes at most 3.2 times as long as on N rows (linear work doubles the time, quadratic work quadruples it) |
| `peg-overhead` | A batch of `EXPLAIN` statements of standard SQL with `active_grammar_extensions = ['tabular']` takes at most 3 times as long as with the default grammar (DuckDB 2.0; skipped on v1.5.6 unless `--require-peg` is set) |
| `peak-rss` | Peak memory of `text_dedupe_clusters` and `text_match_records` on wide tables is at most 768 MiB with `memory_limit = '256MB'` |

```bash
python3 bench/ci_perf_gates.py               # after GEN=ninja make release
python3 bench/ci_perf_gates.py --self-test   # tests the script itself, needs no build
```

The two time gates compare times measured in the same process, so the speed of the runner does not
matter. `--help` lists the options that change the limits; `--out FILE` writes all measurements.

## Unigram tokenizer parity

See [tokenizers](tokenizers.md) for the pinned HF golden generator, the offline C++
contract test, the four model parity tests and the single-thread throughput benchmark.

## NER model benchmark

### NER CI matrix

`.github/workflows/NERTests.yml` builds with Ninja on `ubuntu-24.04` (linux_amd64),
`macos-15` (osx_arm64) and `windows-2022` (windows_amd64), each against DuckDB
v2.0.1 / extension-ci-tools v2.0-cyanoptera and v1.5.6 / v1.5-variegata.
It runs on NER-related pull requests, main pushes, weekly and on workflow dispatch.
macOS uses native arm64 Homebrew tools and the runner's selected SDK. Windows uses
MSVC, the `x64-windows-static-release` vcpkg triplet, and Git Bash (`make SHELL=bash`)
for the Makefile's shell loops and uv helpers. libpostal is disabled in this matrix.

Each job runs `make test_ner`, `make test_ner_models` (including fp32 golden checks
for all three models), the offline test, and `bench/ner/ci_correctness.py` for each
model. The offline helper creates a temporary empty HOME and USERPROFILE only for
the test child and sets `ANOFOX_TEST_NER_OFFLINE=1`. The helper probes for DuckDB 2.0's
`--keep-home` flag to preserve that home (and the model cache for normal tests);
both lines run a temporary SQL file because v1.5.6 has no `--stdin`. The SQL test disables model
downloads and checks dictionary fallback. The NER runner fails on skipped tests.
The correctness collector requires a loaded ggml model and a detected PERSON
(`NAME` in public SQL, confidence above the dictionary fallback), then compares
overall F1 with the committed Linux fp32 reference through `gates.py` cross mode.
See the [CI protocol and tolerance](../../bench/ner/README.md#portable-ci-correctness).
Results and gate reports are uploaded per platform and DuckDB line, including on failure.

The model cache is `~/.duckdb/extensions/anofox/ner` (`USERPROFILE` on Windows),
keyed by OS and the SHA-256 of `tools/export_ner/manifest.json`. Both DuckDB lines
share it; there is no prefix fallback to an older manifest. Downloads verify the
registered file hashes and sizes. Corpus files have a separate cache keyed by OS
and `bench/ner/corpus.py`; vcpkg and compiler caches are separate from model data.

By default the extension downloads from
`https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/`,
an immutable mirror commit rather than `main`. For an alternate mirror, set the
repository Actions variable `ANOFOX_TEST_NER_MODEL_BASE_URL` to the same manifest payload.
The helpers inject it as `anofox_tab_text_model_base_url` (replacing the deprecated
`anofox_ner_model_base_url` alias) without changing production
defaults. Locally it may be a `file://` mirror. An unset override uses Hugging Face;
missing assets fail the job rather than skip inference. The benchmark disables
downloads and uses the models provisioned by the SQL tests.

Distribution is independent of Hugging Face: `_extension_smoke_test.yml` calls
`scripts/smoke_test.py` on each shipped artifact and both DuckDB lines, checking
`SELECT backend FROM anofox_ner_status()` returns exactly `ggml` with automatic
downloads disabled and an empty home. It does not run model inference.

### Full benchmark

[`bench/ner/`](../../bench/ner/README.md) contains the historical OpenVINO baseline, Linux fp32 references and
ggml comparison gates: pinned WikiANN/CoNLL test corpora, exact and overlap entity F1,
one/all-thread throughput and latency, cold load, a 10,000-row PII scan, RSS and deployment
sizes. It is an independent uv project; full results for each model live in
`bench/ner/results/`. Run its synthetic gate tests with
`uv run --project bench/ner pytest bench/ner`. The README also documents the independent
PyTorch fp32 golden generator in `tools/ner_goldens/` and `test/data/ner_goldens/` outputs.
Full performance measurements are manual; NER CI runs the portable correctness pass described below.

`test/ner_eval/` holds a manual benchmark of the NER models (precision and recall for person,
organization and location names on 42 hand-annotated German, English, French, Spanish, Italian
and Dutch texts, and the time per row). It is not run by any test target; see
[`test/ner_eval/README.md`](../../test/ner_eval/README.md) for how to run it and the last
results.

## Docs coverage test

`test/sql/docs_coverage.test` fails when a registered function or setting is missing from the
docs:

- every function named `anofox%` and every short alias must appear as `` `name` `` or
  `` `name(`` in `docs/api/*.md`;
- every setting named `anofox%` and `datazoo_banner` must appear as `` `name` `` in
  `docs/reference/configuration.md`.

The test prints the missing names. When you add a function or a setting, document it on the
module page and in the configuration reference, and the test passes again.

## Docs snippet checker

`make check-docs` runs `scripts/check_doc_snippets.py` (after `GEN=ninja make release`). It
executes every ```` ```sql ```` fence of `README.md`, `docs/**/*.md` (except `docs/reviews/`) and
the Claude Code skills in `plugins/anofox-tabular/skills/`, each in a fresh in-memory database of
`build/release/duckdb` with the extension loaded from its file, and checks the function names
they mention:

- A block runs after the earlier blocks of the same page that create the tables it uses, so write
  each page's examples in order and create the sample data in the page.
- A block followed by a ```` ```text ```` block whose first line is an error
  (`Binder Error: ...`) must raise that error.
- `` `anofox_*` `` code spans and calls such as `email_validate(` must name a registered function
  or setting. Names that are none (the extension itself, source files) are listed in
  `scripts/doc_snippets/allowed_names.txt`.
- The check runs offline: the NER model is not downloaded
  (`anofox_tab_text_auto_download = false`), and HOME is a temporary directory. These blocks are
  skipped unless you set the variable: postal calls (`POSTAL_AVAILABLE=1`, downloads the
  libpostal data), email validation in the `dns` or `smtp` mode (`ANOFOX_DOCS_NETWORK=1`), and
  blocks keyed in `scripts/doc_snippets/requires.txt` (`postal`, `ner` with
  `ANOFOX_NER_AVAILABLE=1`, `network`).
- ```` ```sql no-run ```` fences (install commands, paths on your machine) are not run.
  Signatures belong in ```` ```text ```` fences.

`scripts/doc_snippets/` also holds `fixtures.sql` (run before every block), `synopsis.txt` and
`expected_errors.txt` (blocks keyed by `file<TAB>first SQL line` that are not run, or must fail
without showing the error). The script writes every block's status to
`build/doc-snippets.tsv`; pass file names to check only those files, or
`--changed-since origin/main`. The DuckDB 2.0 workflow (`Next20Tests.yml`) runs it after the SQL
tests.

`make check-plugin` (`scripts/check_plugin.py`) needs no build and runs in the Static audits
workflow: it checks that the plugin manifests parse, that each skill's frontmatter has its
directory name, a description with a "Use when" sentence and the plugin version, that the plugin
version matches `python/pyproject.toml`, that README.md and CLAUDE.md list every skill, and
that the plugin eval workflow runs on demand only (`workflow_dispatch`).

## Plugin eval suite

`make eval-plugin` (`scripts/run_plugin_evals.py`) tests whether Claude Code loads the right
skill of the plugin for a request and writes SQL that runs. It needs the
[`claude plugin eval`](https://code.claude.com/docs/en/plugin-evals) command (Claude Code
2.1.269 or later), your Claude credentials and a build. Every run is a real model call on your
account: a full run costs about 2 USD (list price) and takes about 3 minutes.

The cases live in `plugins/anofox-tabular/evals/`, one directory per case:

- `prompt.md`: the request (frontmatter: tags, `max_turns`, `allowed_tools`). A request names the
  tables and the task, never a function name, and asks for the SQL in `answer.sql`.
- `graders/skill-invoked.md`: a `tool_used` grader on the `Skill` tool that passes when the
  expected skill was invoked.
- `graders/sql-*.md`: `regex` graders on `answer.sql` for the functions the task needs.

Most cases cover one skill each. `data-quality-tabular-dialect` asks for a suite gate in the DuckDB
2.0 TABULAR dialect, so its SQL check needs a 2.0 build. The five `boundary-*` cases check requests
that sit between two skills (a daily volume drop is data quality, unusual rows per customer is
anomaly detection, email validation is master data, email masking is PII, a schema drift gate is
data quality or diff). No grader calls a judge model.

`claude plugin eval` has no custom-code graders, so the script adds the SQL check. It runs the
suite with one run per case and no no-plugin baseline (`--ablation none`), keeps the run
workspaces (`--keep-temp`), and then runs `evals/fixtures/fixture.sql` followed by each run's
`answer.sql` with the loader of the docs snippet checker. A run passes when the script exits
without an error and returns at least one row. The kept workspaces are deleted afterwards.

```bash
make eval-plugin                                    # all cases, build/release
make eval-plugin PLUGIN_EVAL_ARGS="--case 'boundary-*' --runs 3"
python3 scripts/run_plugin_evals.py --check-sql my.sql   # one SQL file against the fixture
```

`ANOFOX_DUCKDB` and `ANOFOX_EXTENSION` select another shell and extension file. The results
(`aggregate-result.json`, `report.html` and `sql-results.tsv`) go to
`plugins/anofox-tabular/evals/results/<timestamp>/`, which git ignores. To see why a case failed,
open `report.html`, or pass `--keep` and read the run's transcript. When the `skill-invoked`
grader fails, the skill's `description` does not match the request; fix the description, not
the case.

The Plugin eval workflow (`.github/workflows/plugin-eval.yml`) runs the suite on demand only
(Actions → Plugin eval → Run workflow), with the `ANTHROPIC_API_KEY` repository secret, the
released v2.0.1 linux_amd64 extension and the DuckDB 2.0.1 CLI. Every run costs tokens (about
2 USD), so it never runs on a schedule or on pull requests; `make check-plugin` fails when the
workflow gets another trigger. Without the secret it prints a notice and succeeds.

## Python tests

Use uv. Build the extension first, then:

```bash
cd python
uv sync --extra dev
ANOFOX_EXT_PATH=../build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension \
  uv run pytest tests/ -v

# tests that do not need the extension
uv run pytest tests/test_loader.py tests/test_utils.py -v
```

## Next steps

- [Building](building.md)
- [Architecture](architecture.md)


## Text embeddings

IBM Granite Embedding 278M multilingual is the default (`FLOAT[768]`, prefix-free CLS pooling).
Follow the [Granite workflow](../../tools/export_text/granite/README.md) for two identical
exports, official-tokenizer parity, goldens across all buckets through 512 tokens,
and the validation-only metrics (no floors). The Granite model harness uses
`[embed-phase2-evaluate]` with explicit fixture, golden, model and output paths;
`test/cpp/text_embed_shared_pool_invariance` checks composition, row order and
thread count. Do not point the E5-specific `[text-embed-parity]` cases at Granite assets.
Floors require owner approval; never run any held-out fixture during validation.

Build with `CMAKE_BUILD_PARALLEL_LEVEL=8 GEN=ninja make release` and run
`build/release/test/unittest '[text-embed]'`. Pure host contracts and a tiny
synthetic Unigram tokenizer always run. Set `ANOFOX_TEXT_EMBED_FIXTURES` to the
local E5 artifact directory for fp32/q8-vocabulary ggml parity, actual token IDs,
bucket/singleton cosine parity and exact row-order/thread-count independence.
Without it, model cases issue a WARN skip, or fail with `ANOFOX_REQUIRE_FIXTURES=1`. Missing/corrupt configured files fail.

The 18 committed HF fp32 goldens in `test/data/text_embed/e5.json` are below 1 MB.
They cover query/passage prefixes, empty strings, Unicode and truncation at 512.
The [E5 workflow](../../tools/export_text/e5/README.md) describes source pins,
deterministic exports, q6_K's 384-column incompatibility and the q8 fallback.
[Quality gates](../../bench/text/gates.json) use a separate `text_embed` key.
Validation freezes the gates; an exclusive marker guards the single held-out
run. Throughput is measured only after correctness/quality, with host load and
RSS recorded only when the host is quiet. The `text_embed` SQL function, registered
small model and default Granite model use the shared runtime through `anofox_tab_text_embed_model`.
The heldout2 run is complete and must not be repeated: small fails two DE→EN floors,
including in HF. Historical evidence is retained in `bench/text/embed-heldout2.json`.
Run the model SQL suite with `ANOFOX_TEXT_EMBED_MODELS_READY=1` and `--keep-home`
after provisioning both models; it checks UTF-8 boundaries, named arguments,
Granite kind equivalence, bind-time dimensions and determinism.
The Python review test checks one process load across expressions/statements
and truncation logging for each model.

Default CI also runs `test/sql/text_catalogue_deterministic` (Catch), which uses
DuckDB's SQLLogicTestRunner to execute `test/sql/anofox_text_catalogue_deterministic.slt`.
It checks the actual resident/spill mapper at 1 MB/64 MB and threads 1/4/8,
including NULL-only input chunks forced to wait for catalogue publication, rejection, disabled numbers and two independent
catalogue handles. Both directions of EXCEPT ALL and raw DOUBLE bit patterns must agree.
The 64-dimensional deterministic unit-vector callback is defined only in
`test/cpp/test_text_catalogue_sql.cpp`. The C++ runner injects it into its own
connection's `CatalogueTestEmbedder` state; no SQL function, setting, environment
variable or model registry entry enables it. A normal release connection rejects
its model name. The `.slt` suffix prevents automatic execution without that runner;
the Catch case runs by default on both DuckDB lines, including Windows and macOS.

The `WorkspaceGuard` regression checks actual concurrent holders, including
exceptional release. Removing its lock must make `peak_holders == 1` fail.
`__anofox_text_catalogue_metrics()` exposes active/peak holders as well as block
load/decode and allocation counters. Read diagnostics in a statement after mapping completes. These counters describe the
**last initialized mapper** in a query with several mappers; they are not totals
across executions. `peak_reserved_bytes` describes configured allowances;
`peak_holders` independently checks that only one local uses them at a time.

Model-backed inference parity needs fresh processes: the first model load fixes
its executor pool, so changing `SET threads` later tests scoring workers only.
`tools/check_text_catalogue_matrix.py` launches each thread/budget cell separately
and compares best/runner-up keys and score bits across builds. With `--model-mirror`,
each cell starts with an empty HOME and provisions verified assets from a local
file mirror. See [the recorded matrix](../../bench/text/catalogue-fresh-process-parity.md).

Shared text runtime SQL contracts are in `test/sql/anofox_text_*.test`. Run the
explicit-download test in an empty home with a verified local mirror:

```bash
ANOFOX_TEST_NER_MODEL_BASE_URL=file://$HOME/.cache/anofox-ner-models/ \
NER_AVAILABLE=1 DATAZOO_DISABLE_TELEMETRY=1 uv run --no-project \
  scripts/run_ner_sql_test.py --offline test/sql/anofox_text_download.test
```

`[text-runtime]` tests the registry, output shapes and concurrent calls with temporary
output specifications (`[text-spec-lifetime]` isolates that lifetime regression).
`[text-pool]` uses the real
NER weights with a renamed graph output to exercise generalized executor leasing.
Set `ANOFOX_TEST_NER_MODEL_DIR` to the verified mirror for that test.
The docs checker accepts the `text` requires-key (`ANOFOX_TEXT_AVAILABLE=1`) for
explicit provisioning examples; ordinary status examples run without model assets.

### Shared text runtime review regressions

`python/tests/test_text_runtime_review.py`, `python/tests/test_text_transport_review.py`
and `test/sql/anofox_text_review.test` cover caller-scoped settings, external-access
restrictions, bounded transfers, repair and size-only status. TLS transport tests
use a local HTTPS server and require permission to bind a loopback socket; a skip
means those redirect/cancellation cases were not verified in that environment.
`test/cpp/test_text_runtime.cpp` covers segment IDs, fixed executor budgets, registry
invariants and concurrent alias writes. Run the pool cases under AddressSanitizer
as well as the release test runner.

The authoritative runtime throughput comparison is
`bench/ner/results/text_runtime_lane_r_quiet_ab.json`: interleaved baseline/candidate
runs at 4 and 16 threads on an idle host. Its verdict records every failed gate;
contention-affected historical results are superseded, not waivers.

`anofox_postal_parallel.test` checks concurrent parsing and expansion against a
single-thread baseline. Run it in its own process with `POSTAL_AVAILABLE=1` and
`POSTAL_DATA_PATH` pointing to an installed libpostal bundle; it never downloads data.

### Typed deduplication (G2)

Run the model-free SQL and injected C++ contracts with the release runner:

```bash
./build/release/test/unittest 'test/sql/anofox_text_dedupe*'
./build/release/test/unittest '[text-dedupe]'
uv run --no-project python -m unittest discover -s bench/text/dedupe -p 'test_*.py'
```

With pinned text models already provisioned, use
`ANOFOX_TEXT_EMBED_MODELS_READY=1 ./build/release/test/unittest --keep-home 'test/sql/anofox_text_dedupe*'`
and the equivalent `test/sql/anofox_text_match*` filter. `--keep-home` lets the
runner use installed assets instead of its isolated test home. The dedupe model
file uses the same environment gate as text matching. Strict-only tests use
explicit provisional thresholds and never need a model download.
`uv run --no-project python bench/text/dedupe/check_invariance.py` compares full
pair/cluster JSON and raw FP32 vector hashes for 5,001 rows, three blocks and
eight fuzzy fields across twelve fresh-process executor/cache/order combinations.
The small cache must report eviction; auto-download is disabled. Phase-synchronised
subprocess cancellation and one-block scale commands are documented in
[the dedupe benchmark README](../../bench/text/dedupe/README.md). The Python metric tests cover undefined denominators,
false merges, splits, language projections and filtering bridge rows before
clustering. Threshold selection and heldout evaluation are separate work.

Before a local release, the model-gated dedupe and record-matching checks are
mandatory. Provision the pinned models, set `ANOFOX_TEXT_EMBED_MODELS_READY=1`,
and run `test/sql/anofox_text_dedupe_models.test`,
`test/sql/anofox_text_dedupe_review_guard.test` and
`test/sql/anofox_text_match_records_golden.test` with the release unittest
runner and `--keep-home`. Note that `anofox_text_match_records_golden.test`
hashes formatted JSON doubles and is scoped to `linux_amd64` on DuckDB 2.0.1
(case 8 also asserts a readable plain-text row). Run `uv run --no-project python
bench/text/dedupe/check_invariance.py --one` (or `--one-plus-ample` to include
ample-cache and `truncate=false` cache-hit assertions) as well. The existing
`check_dev_parity.py` and `check_company_w_records.py` spent-data parity scripts
are mandatory local release gates with their documented fixtures. Record their
outputs with the release evidence. The two parity scripts have no CI job;
`check_invariance.py --one` also runs in the [weekly Linux job](#weekly-linux-job).
