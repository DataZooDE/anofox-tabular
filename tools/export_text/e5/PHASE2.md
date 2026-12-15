# E5 embedding development and frozen evidence

`multilingual-e5-small` remains registered as the small option; IBM Granite 278M multilingual is now the default. Its revision is
`614241f622f53c4eeff9890bdc4f31cfecc418b3`, with source hashes in `source.json`.
The fp32 export is reproducible and the optional q8 vocabulary candidate remains
unapproved because absolute heldout2 gates fail. No public model mirror is configured.
Use `download.py`, `export.py` and `registry.py --small <export> --granite <granite-export>` with the locked uv
project; large artifacts stay under `$HOME/.cache/anofox-text-embed/`.

The shared process cache keys resources by model, revision and format. The first
successful load verifies artifacts once; waiting is interruptible. The first loader
fixes the executor budget. Caller kind, truncation policy and model setting remain
per expression/connection. Byte truncation preserves UTF-8 boundaries, and a single
Info message per chunk counts truncated rows. SQL uses unified input vectors and
flat array-child output buffers. See the [API](../../../docs/api/12-text.md#text_embed)
and [implementation bounds](../../../docs/dev/text-models-design.md#embedding-implementation-and-current-quality-decision).

Checks (after `CMAKE_BUILD_PARALLEL_LEVEL=8 GEN=ninja make release`):

```sh
export E5_STAGE="$HOME/.cache/anofox-text-embed"
ANOFOX_TEXT_EMBED_FIXTURES="$E5_STAGE/run1" build/release/test/unittest '[embed-phase2]'
ANOFOX_TEXT_EMBED_MODELS_READY=1 build/release/test/unittest --keep-home test/sql/anofox_text_embed_models.test
uv run --frozen --project tools/export_text/e5 pytest tools/export_text/e5/tests/test_phase2.py tools/export_text/e5/tests/test_heldout2.py
```

The regular SQL review tests exercise errors with isolated model caches. The Python
review test counts actual process-load traces across two expressions and statements.
The C++ cold-load test checks cancellation while another caller owns initialization.
The 1.5.6 syntax check uses that version's full source headers, not ambient system
DuckDB headers. Mixed-case kinds and missing/misplaced named arguments are covered
by the SQL binder tests.

## Completed heldout2 evaluation — do not rerun

Floors were committed in `9ad716c` before the single authorized evaluation using
origin/main `64c3a0b`. `bench/text/embed-heldout2.json` contains the unmodified predictions'
aggregate metrics, every floor verdict, model/runner/tool hashes and SHA-256 values
for all heldout2 payloads plus the shared catalogue. The retired optional model is
retained only as historical benchmark evidence; it cannot be selected or exported.
No heldout2 inference or metric scoring is part of review fixes.

Small fails DE→EN R@1 (0.087912 < 0.12) and R@10 (0.263736 < 0.28), including HF.
The other 21 floors pass. Q8 matches fp32 retrieval cutoffs but fails the same absolute
floors. Keep these verdicts; do not tune thresholds. `heldout2.py --render` renders
saved evidence only and has no inference path.

The post-evaluation benchmark was skipped at load 4.305664. The synthetic
`phase2_benchmark.py --model small --assets <export> --runner <unittest> --stage <stage>
--output <json>` checks load <4 and absence of builds before each configuration. It
compares singleton/buckets at 4/16 requested threads with per-process peak RSS; all
measurements are indicative. Use host-visible process listings, not sandbox-only
process visibility.
