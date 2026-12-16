# Catalogue ranking review and Granite parity gate

The mapper now ranks **all eligible keys by cosine + 0.75 × Tversky**, or cosine alone
with `numbers := false`. The earlier cosine top-five shortlist was not the evaluated
method and has been removed. There is no `top_k` parameter. Catalogue token sets are
precomputed once, query token sets once per row, and an empty query set skips Tversky.
A single pass retains only the best two distinct keys; tied keys use the smaller key.

## Historical Jaccard red/green regression (superseded)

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

## Historical Jaccard source audit (superseded scoring)

The following audit describes the former cosine + 0.5 × Jaccard method, not the current Tversky score.
Granite was integrated from `feat/text-embed` commit `5277a28`; the v2-confirm feed
uses nonempty English then German canonical text joined by ` | `.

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
[API example](../api/12-text.md#bilingual-catalogues) shows
how to build that view from a canonical table with one record per key. No layout choice
is unresolved for the parity gate: it uses the spike's exact feed.

## Current Tversky parity check

Owner approval on 2026-12-15 replaces Jaccard 0.5 with Tversky beta 0.25,
weight 0.75. The pinned portable `round6/scoring_rules.py` (with the Round-7
append-only Tversky API) defines the reference. The numeric extractor and joined
catalogue layout are unchanged. The source audit above describes the historical
Jaccard pipeline; its saved report remains immutable.

```bash
uv run tools/check_text_catalogue_parity.py \
  --spike ../anofox-tabular-text-spike \
  --output bench/text/catalogue-tversky-parity.json \
  --threads 8
```

The script reads only the allowlisted v2-confirm feed and saved Granite dense
scores, plus the hash-pinned portable scoring module. It computes the whole
reference matrix through `scoring_rules.tversky_score(..., .25, .75)` and invokes
the built mapper on one joined row per key. Every first hit must be identical;
no near-tie exception applies to this development check. Winning and runner-up
score absolute errors must both be <=1e-6. Per-request results and source hashes
are saved in the JSON report. Granite is the default; `kind` has no effect.
Add `--catalogue-memory 1MB` with a separate output path to exercise the spill path.
The partition report records both default and forced-small runs and compares best
and runner-up keys plus the binary double scores between them.

The original Jaccard integration run (1,920 identical first hits) remains recorded
in [the historical report](../../bench/text/catalogue-granite-parity.md). Do not
compare the new weighted scores against those old saved scores. The H4 program
and exam results are also frozen. [Heldout5 preparation](../../tools/export_text/granite/HELDOUT5.md)
uses separate state and new floors; development checks are not a fresh exam.

## Number-token implementation checks

The development golden fixture compares all 5,400 v2-select and v2-confirm request
and catalogue texts with the frozen Python normalizer. This establishes normalization
parity, not mapping quality. Inputs now have a 64 KiB UTF-8-boundary cap, consistent
with the embedding byte cap; the development texts fit within it.

## Fresh-process thread and budget matrix

The first inference-pool load fixes executor concurrency for that process. The
in-process SQL matrix validates catalogue scoring; it cannot change that initial
inference pool. The [fresh-process development matrix](../../bench/text/catalogue-fresh-process-parity.md)
uses threads 1/4/8 × budgets 1MB/64MB on Linux DuckDB 2.0.1 and v1.5.6, with a
separate CLI per cell. It compares all best and runner-up keys and DOUBLE score
bits, in addition to the 1e-6 reference-score tolerance and 1,920 first hits.
No held-out files are used. Windows/macOS inference parity is not claimed by this
Linux run; their default CI exercises both mapper paths via the C++ test hook.
