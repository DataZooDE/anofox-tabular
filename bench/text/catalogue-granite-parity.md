# Granite catalogue development parity

**PASS: 1,920 / 1,920 identical first-hit keys. Zero differences inside the near-tie rule; zero outside it.**

One end-to-end run on the frozen r4b **v2-confirm development** data, using eight threads.
Base commit: `5277a28` (`feat/text-embed`) plus the uncommitted catalogue implementation.
DuckDB: `v2.0.1`. Default model: `granite-embedding-278m-multilingual`, revision
`a9cb5338491faf32b73dd17b714a31821c021bbf`, format `granite-f32-v1`.
Granite uses CLS pooling and L2 normalization without prefixes; `kind` is validated but has no effect.
No model override, reranker, cosine shortlist, rejection threshold, tuning, commits or uploads.
No held-out files were opened.

## First-hit agreement and recall@1

Each group has 960 requests: 240 in each of four cohorts. The catalogue has 300 keys,
including 100 bilingual entries. Recall percentages below are extension / saved spike
Granite + numbers results, not dense-only results.

| Group | Cohort | Compared | Identical first hits | Near-tie differences | Outside-rule differences | Extension correct | Spike correct | Extension R@1 | Spike R@1 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| original | EN_to_DE | 240 | 240 | 0 | 0 | 224 | 224 | 93.33% | 93.33% |
| original | DE_to_EN | 240 | 240 | 0 | 0 | 239 | 239 | 99.58% | 99.58% |
| original | same_EN | 240 | 240 | 0 | 0 | 239 | 239 | 99.58% | 99.58% |
| original | same_DE | 240 | 240 | 0 | 0 | 236 | 236 | 98.33% | 98.33% |
| original | all | 960 | 960 | 0 | 0 | 938 | 938 | 97.71% | 97.71% |
| messy | EN_to_DE | 240 | 240 | 0 | 0 | 222 | 222 | 92.50% | 92.50% |
| messy | DE_to_EN | 240 | 240 | 0 | 0 | 237 | 237 | 98.75% | 98.75% |
| messy | same_EN | 240 | 240 | 0 | 0 | 236 | 236 | 98.33% | 98.33% |
| messy | same_DE | 240 | 240 | 0 | 0 | 233 | 233 | 97.08% | 97.08% |
| messy | all | 960 | 960 | 0 | 0 | 928 | 928 | 96.67% | 96.67% |

Original cohort R@1 matches **93.33 / 99.58 / 99.58 / 98.33%**; messy matches
**92.50 / 98.75 / 98.33 / 97.08%**, in EN→DE, DE→EN, same-EN, same-DE order.
Overall both implementations select the labelled key for **1,866 / 1,920 requests (97.1875%)**.
The 54 shared errors are matching errors in both implementations, not parity differences.

## Differences and numerical accounting

There are **no differing first hits**, hence no near-tie or outside-rule examples to explain.
No precision exception was needed, and no scoring-method change was made after observing this result.
The fixed allowance remains: a differing first hit is acceptable only if the saved spike top1−top2
gap is ≤ 0.002; the returned key must additionally be within 0.002 of the spike winner's score.

The maximum absolute difference in reported winning scores was **3.25218934449e-07**.
The scores need not be bit-identical: the spike takes float64 dot products of normalized float32
vectors; the C++ mapper computes double-precision cosine with explicit norm division, and the
backend may differ in the final embedding bits. This score delta is an end-to-end observation,
not an attribution to one arithmetic operation. It changed no first-hit key. Float precision
would not excuse any outside-rule first-hit difference.

## Representation and reference checks

Input strings and roles exactly matched `dev-confirm.json` feed records. Each catalogue key
was supplied once, with nonempty English then German canonical text joined by ` | `.
The entire joined string receives one embedding and one numeric-token set. Separate language
rows with a shared key would instead use a per-description maximum; that supported SQL layout
is not the evaluated layout and was not used here.

The checker validated the frozen fixture and normalizer hashes, exact saved request order,
full 1,920 × 300 score shape, stable key-order tie breaking, and saved first-hit indices.
It also reconstructed every saved score as Granite dense score + 0.5 × Jaccard using the
frozen Python normalizer and joined canonical token sets. The independent C++ number test
passed exact token-set parity over all 5,400 selection/confirmation feed records.
All eligible keys were scored by the final formula; empty query sets add zero.

## Reproduction and artifacts

The following command was executed **once** for this comparison:

```bash
OMP_NUM_THREADS=8 taskset -c 0-7 uv run tools/check_text_catalogue_parity.py \
  --spike ../anofox-tabular-text-spike \
  --output bench/text/catalogue-granite-parity.json \
  --threads 8
```

Saved pipeline: `r4b/finalists/granite-True-None--retrieval/dev-confirm/`.
The script uses an explicit development-source allowlist and disables model downloads/external access.
The NumPy reporting dependency runs with single-threaded BLAS; extension inference uses eight threads.

[Per-request results and source hashes](catalogue-granite-parity.json) retain expected/returned keys,
gold labels, groups/cohorts, scores, spike gaps, agreement classifications and summary counts.
[Source audit and SQL layout](../../docs/dev/text-catalogue-parity.md) describe the implementation contract.

Extension SHA-256:
`5c8c6c901c43dc9da7abcb6ce468c8e036820ff9a9bcbd8980371ab6a1ffd353`.

This is development implementation parity, not a held-out evaluation, calibrated rejection policy,
or a new model-quality acceptance floor.


## Verification on the Granite build

- Ninja release rebuild: passed, at most eight build jobs.
- Catalogue offline/model/full-ranking SQL and C++ numeric tests: **5,585 assertions,
  seven cases passed**, with the verified Granite default. Numeric parity covers all
  5,400 development feed texts exactly.
- `make test`: **20,489 assertions in 251 cases passed**, 30 gated skips; both additional
  fresh-process postal tests passed (18 and 17 assertions). The model-backed catalogue
  cases were explicitly enabled in the focused run above.
- `make check-docs`: **348 PASS, 0 FAIL, 59 EXPECTED-ERROR, 8 environment skips, 0 STALE**.
- `make check-plugin`: **7 skills, 0 problems**.
- `git diff --check`: passed. Benchmark artifacts contain no home-directory paths.
