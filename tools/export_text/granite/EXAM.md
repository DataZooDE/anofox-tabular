# Granite single-use exam runner

`heldout4.py` implements the owner-frozen `text_embed_granite` and
`text_map_to_catalogue` entries of `bench/text/gates.json`. It does not derive or
adjust floors. Development uses only the v2-confirm snapshot and round-3
validation projection in the sibling spike. The reserved loader is implemented
from the fixture README at commit `13cefe5`; this worktree's older README does not
contain that section. Point `--fixtures` at the directory containing the documented
fixtures when the owner authorizes the exam. No fixture generation is performed.

Use the locked `tools/export_text/granite` uv project. The default split is `dev`.
The built CLI and extension must already have the Granite default and its cached
assets. HF files must already exist in the Granite export cache and pass
`granite_reference`'s immutable source pins. Network model downloads are disabled.
Eight CPUs/threads are used; NumPy BLAS and inter-op pools are capped at one.

Development command:

```sh
uv run --frozen --project tools/export_text/granite python tools/export_text/granite/heldout4.py --split dev
uv run --frozen --project tools/export_text/granite pytest tools/export_text/granite/tests/test_exam.py -q
```

The future reserved invocation requires both `--split heldout4` and `--go`.
Neither flag is used by the tests. Output names are fixed:
`bench/text/granite-exam-dev.json` for development and
`bench/text/granite-heldout4.json` for the exam, each with a Markdown companion.
The reserved fixtures must not be accessed merely to check installation readiness.

## Guard and recovery

The runner exclusively creates a sibling `.exclusive` marker before reading any
fixture. The marker is permanent, including on failure. A nonblocking process lock
also excludes concurrent resumes. An existing verdict always refuses execution.
Do not delete the marker to retry the exam.

After a preparation crash, use the same arguments with `--resume`. This requires
an existing marker, no verdict, and identical inputs, gates, program and extension.
Completed HF and extension vector batches are reused. The mapping call and final
scoring each create a durable started claim before execution and save their result
atomically. Resume reuses completed results. If either operation started but no
result was durably saved, the runner refuses: whether it completed cannot be known,
so automatically retrying would violate the single-scoring requirement. A crash
before a vector checkpoint can repeat that vector batch, but never a completed
mapping or verdict calculation. Local `.cache` directories hold vectors and
checkpoint state; they are not review artifacts.

The Granite verdict is written before launching the comparison subprocess. A
comparison failure is reported as incomplete and cannot change that verdict.
Once the verdict exists the exam cannot be resumed, including to retry comparison.
A crash during comparison leaves the durable Granite verdict with comparison
marked pending. No second exam is permitted to fill that diagnostic.

## Evaluation contract

Material catalogue entries are sorted by string key, with exactly one row per key
and `canonical_en | canonical_de`, skipping empty parts. Both groups rank the
entire catalogue. No-match requests remain in inference and parity checks but are
excluded from recall. Original and messy denominators are never pooled. The messy
truth sidecar determines membership; case/specification labels are never inputs.

HF uses `granite_reference.load/encode`: pinned stock XLM-R, eager fp32, CLS, L2,
512-token limit, no prefix. Extension vectors come from SQL `text_embed` with the
Granite default; `kind` has no effect for Granite. SQL mapping uses the default
Granite model with numbers enabled, yielding cosine + 0.5 × Jaccard. Its returned
first hits are evaluated directly. Dense first hits are computed from extension
vectors in float64, as in the spike. Stable key order resolves exact score ties.

The frozen round-3 pair builder is reused with in-memory fixture rows. Vendor
pairs use **space-joined** name/street/house number/postcode/city, all positive
combinations, the three nearest nonmatching records per source (char-wb trigram
TF-IDF fitted to candidates), and every authored hard-negative combination.
There is no country block for this pair pool. Vendor retrieval uses pipe-joined
fields and a country block; it has no frozen exam floor. Pair AUC collapses both
orientations by maximum score. GLEIF alias and rename strata each reuse every
negative. Reported identity key counts follow the floor derivation: vendor
source-query entities and connected LEI components. Material keys are distinct
gold catalogue IDs, not request counts.

Each required metric must exist, be finite and meet its unrounded frozen floor.
Per-text HF/extension cosine must be at least 0.999. Dense and mapping first hits
must agree with HF, except when the HF best/runner-up gap is at most 0.002 and the
returned key is itself within 0.002 of the HF best. A close top-two tie cannot excuse
returning a distant third key. All floors and both parity checks must pass.
GLEIF rename/all AUC are reported, without floors.

EmbeddingGemma 2 is comparison-only. Its frozen setting is prompt A, 768 dimensions,
HF fp32, text-only, and coverage × 0.5 for numbers. The runner uses the spike's
existing `.venv`, `runtime.py` formatting/encoding and exact formatted-text vector
cache, with Google download-ledger hash verification. Dense and numbers results
use prompt A as required by the gates' comparison block; the separately selected
historical prompt-B dense experiment is not substituted. No comparison result
can change Granite's verdict.

For development-only regression after changing the runner, `--dev-vectors PATH`
can import HF/extension vector checkpoints from an earlier development run. Their
input hashes, feed order and extension hash must match. It never imports mapping
outputs or scores, and the option is rejected for the reserved split. A fresh
output/marker is still required; completed development runs can be archived
locally before a new development test. This is separate from unchanged-program
crash recovery with `--resume`.
