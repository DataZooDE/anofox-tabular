# Catalogue ranking review and Granite parity gate

The mapper now ranks **all eligible keys by cosine + 0.5 × Jaccard**, or cosine alone
with `numbers := false`. The earlier cosine top-five shortlist was not the evaluated
method and has been removed. There is no `top_k` parameter. Catalogue token sets are
precomputed once, query token sets once per row, and an empty query set skips Jaccard.
A single pass retains only the best two distinct keys; tied keys use the smaller key.

## Original red/green regression (before Granite integration)

`test/sql/anofox_text_catalogue_full_ranking.test` supplies five distinct keys with
`Induction motor 2.6 kW 400 V` and a sixth key with
`Drehstrommotor 2500 W 0.4 kV`. The request is `Induction motor 2.5 kW 400 V`.
The test verifies the sixth key's cosine rank and independently computes the full-score
winner, then checks the mapper. With the historical pre-Granite build, distractor cosine was
about 0.95427 versus 0.80966 for key 6. Their Jaccards are 1/3 and 1, so the final scores
are about 1.12094 and 1.30966. Before the fix, the mapper returned `(1, 2)` instead of
`(6, 1)`. After the fix the test returns `(6, 1)`; the existing model-backed suite and this
regression pass together (60 assertions). Offline catalogue and numeric tests also
pass (5,525 assertions). These are development regressions, not Granite parity or
quality results.

## Source audit: exactly what the spike embeds and scores

Read from the sibling spike's `spike/text/round4/r4b/` development sources only:

- `generate_v2.py`: `feed.records` contains one `cat:<material_no>` passage per key,
  with nonempty `canonical_en`, then `canonical_de`, joined using exactly ` | `.
  Request entries are `mat:<record_id>`, with their original description and `kind=query`.
- `embed_v2.py`: embeds each complete feed text, maps the vector back to its record ID,
  and computes scores in `truth.materials` order against catalogue keys sorted by
  `material_no`. It does not embed each language independently and combine vectors.
- `../evaluate.py`, `texts_for`/`encode`: Granite native text receives no prompt/prefix;
  its first hidden (CLS) vector is L2-normalized. Scores are dot products of those
  normalized float32 vectors promoted to float64. Token limit is 512.
- `common.py`, `numeric_matrix`: extracts one token set from that same joined canonical
  string. Repeated bilingual numeric fields count once. `numeric-selection.json`
  freezes Granite to Jaccard, weight 0.5.
- `rerank.py`, `retrieval`: final retrieval score is cosine + selected numeric weight.
  `pipelines.py`, `apply`: with no reranker, returns that full score matrix directly.
  `all_points` and `common.rank_stats` rank every catalogue column, stably, so sorted
  key order breaks ties. The reranker candidate list does not constrain this pipeline.
  `render_v2.py` explicitly states “Non-reranked pipelines retain full-catalogue ranking”.
- `confirm_v2.py`: saves complete scores and predicted winner indices under
  `finalists/granite-True-None--retrieval/dev-confirm/`, with `record-ids.json` preserving
  the request order and `metrics.json` containing `winners`.

The confirmation fixture has 1,920 requests and 300 catalogue keys, including 100
bilingual keys. The normalizer's broader golden includes both selection and confirmation
feeds, totaling 5,400 records; that is a different check from this end-to-end gate.

## SQL representation retained

The mapper still treats each supplied catalogue row as a description. Distinct rows
sharing a key get separate embeddings and token sets; the maximum **final** score wins
for that key. Tokens are not unioned across rows. This is not equivalent to embedding
a joined bilingual canonical text once: both the embedding and token denominator can
change. There is no averaging of language vectors in either implementation.

This review does **not** change that per-row model or silently concatenate duplicate
keys. To reproduce the spike, supply one row per key whose text is the exact nonempty
English-then-German join. When one language is absent, use only the other. The
[API example](../api/12-text.md#bilingual-catalogue-layout-and-spike-comparability) shows
how to build that view from a canonical table with one record per key. No layout choice
is unresolved for the parity gate: it uses the spike's exact feed.

## Granite integration and parity check

The single eight-thread v2-confirm run passed with **1,920 / 1,920 identical first hits**,
zero near-tie differences and zero outside-rule differences. Every group/cohort recall@1
matches the saved spike result. The current Granite build also passes the catalogue
SQL and number tests (5,585 assertions across seven cases).

`feat/text-embed` commit `5277a28` is now integrated, and Granite 278M is the default.
Its `kind` parameter is validated but has no effect. The rebuilt extension is checked
by `tools/check_text_catalogue_parity.py`, which checks the built default model
before opening the fixture or performing inference. It never sets an embedding-model
override. Verified local artifacts must already be cached; auto-download and external
access are disabled. The script uses the matching built CLI, not a Python DuckDB wheel.

The single development comparison uses:

```bash
uv run tools/check_text_catalogue_parity.py \
  --spike ../anofox-tabular-text-spike \
  --output bench/text/catalogue-granite-parity.json \
  --threads 8
```

It opens only explicitly allowlisted development files, checks the frozen fixture and
normalizer hashes, validates exact feed strings and roles, and verifies saved request
order and the full score formula against saved Granite dense scores and numeric.py.
It loads **one joined catalogue row per key**, calls the built `text_map_to_catalogue`
with its Granite default, and compares all 1,920 first-hit keys to the saved predictions.
No sampling, tuning or held-out files are involved.

A differing first hit is allowed only when the spike's top1−top2 gap is ≤ 0.002.
Additionally, the returned key itself must be within 0.002 of the spike winner's score;
a near tie between other keys cannot excuse an unrelated low-scoring result. Every
other mismatch causes a nonzero exit. The JSON report records every request, expected
and returned keys, gaps, permitted ties, failures, source/extension hashes and model
identity, group/cohort counts and recall@1 beside the saved spike results.
See [the recorded comparison](../../bench/text/catalogue-granite-parity.md) and its
[per-request JSON](../../bench/text/catalogue-granite-parity.json).
