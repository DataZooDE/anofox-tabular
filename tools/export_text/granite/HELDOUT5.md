# Heldout5 preparation and gate contract

`heldout5.py` reuses the immutable heldout4 runner's vector, SQL, locking and
checkpoint helpers. Its loader, scoring, gate contract and report state are
separate. Neither `heldout4.py` nor any heldout4 result is modified.

The owner-approved number rule is cosine + 0.75 × Tversky(Q,C), where
Tversky = |Q∩C| / (|Q∩C| + |Q\C| + 0.25 × |C\Q|), zero for empty Q.
The catalogue layout and stable key order are unchanged. The portable
`scoring_rules.py` and its two test files are unchanged copies from the spike's
`spike/text/round6/` (Round 7 appended Tversky). All 36 portable tests run locally.
Module SHA-256: `7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511`.
Evidence: spike `round4/REPORT.md`, sections Round 6 and Round 7. These describe
reused development evidence and post-hoc diagnostics, not a new successful exam.

## Floors owned by the separate floor lane

The runner reads only `text_embed_granite_h5` and `text_map_to_catalogue_h5` in
`bench/text/gates.json`. It never falls back to the H4 entries and never writes
floors. Both entries must identify the pinned Granite model and revision.
Each entry requires the eight `materials.{original,messy}.{EN_to_DE,DE_to_EN,same_EN,same_DE}.recall_at_1`
floors. The embedding entry also requires `vendors.all.auc` and
**`gleif.visible_link.auc`**. These are the exact metric keys for the floor lane.
Floors must be finite numbers in [0,1]; missing/null values are placeholders.
Unexpected keys are rejected, including a gate on no-visible-link or all aliases.

Only alias positives with `alias_link(a,b) == 'visible_link'` enter the gated
alias positive pool. **Every negative** remains in both alias strata. Both pair
orientations are collapsed by maximum score before AUC. `gleif.no_visible_link.auc`
and `gleif.alias.auc` are descriptive only, as are rename/all-pair AUC. An empty
positive pool yields a null AUC and cannot pass a gate. This is a population split,
not a claim that lexical visibility improves the embedding model.

Missing floors refuse the reserved invocation **before creating a marker or reading
fixtures**. Development mode can still compute its metrics and parity: its report
verdict is BLOCKED while floors are missing, with all missing floors listed. A zero
development exit code means its development reproduction and parity passed; it is
not an exam PASS. The comparison is deferred while floors are missing.

## Data and execution

Nine CSVs (eight heldout5 payloads and the shared catalogue) are staged from commit
`840f39b` using `git show 840f39b:test/data/text/<name>` in
`.cache/text-heldout5-840f39b/`. Staging copies bytes only; it does not parse, display,
classify, hash or score the payloads. The reserved loader is implemented from that
commit's fixture README, including the messy cohort key counts 77 / 75 / 92 / 94
and GLEIF counts 60 aliases / 154 renames / 214 negatives. The payloads are not
opened by any development test. A later owner-authorized exam requires explicit
`--split heldout5 --go`; no such invocation is part of preparation.

Development command (eight threads, with process affinity restricted to eight CPUs):

```sh
OMP_NUM_THREADS=8 OPENBLAS_NUM_THREADS=1 MKL_NUM_THREADS=1 uv run --frozen --project tools/export_text/granite python tools/export_text/granite/heldout5.py --split dev
```

Optional `--dev-vectors bench/text/granite-exam-dev.cache` reuses only HF checkpoints
with matching feed/source hashes. The changed extension always generates fresh
vectors and SQL mapping outputs. Results go to `bench/text/granite-h5-exam-dev.json`
and `.md`, leaving prior development and exam results intact. The reserved output
is `bench/text/granite-heldout5.json`; its independent marker and once-only scoring
claims have the same fail-closed recovery semantics documented in `EXAM.md`.

Parity keeps the exam's per-text cosine >=0.999 and first-hit exception for HF gaps
<=0.002, including the returned-key deficit check. The development reproduction
additionally demands 1,920 identical Tversky first hits and score error <=1e-6,
and checks the eight Round-7 confirmation recalls. No H5 scores enter development.
