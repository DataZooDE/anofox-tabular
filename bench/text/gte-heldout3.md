# GTE heldout3: single frozen evaluation

GTE fp32 verdict: **FAIL**. Vocabulary-only q8: **FAIL**; not registered.

| Metric | n | Frozen floor | ggml fp32 | HF | Verdict | q8 | q8 verdict |
|---|---:|---:|---:|---:|---|---:|---|
| gleif.all.auc | 154 | 0.69395338326446276 | 0.915668747 | 0.915668747 | PASS | 0.915500084 | PASS |
| gleif.other_alias.auc | 109 | 0.95909090909090899 | 0.960227273 | 0.960227273 | PASS | 0.960227273 | PASS |
| gleif.rename.auc | 122 | 0.65748470279720272 | 0.883982684 | 0.883982684 | PASS | 0.883694084 | PASS |
| materials.DE.recall_at_1 | 280 | 0.38702904809919947 | 0.546428571 | 0.546428571 | PASS | 0.546428571 | PASS |
| materials.DE.recall_at_10 | 280 | 0.70428719564577646 | 0.867857143 | 0.867857143 | PASS | 0.867857143 | PASS |
| materials.DE.recall_at_50 | 280 | 0.97655380482849485 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| materials.DE_to_EN.recall_at_1 | 91 | 0.097701926702341776 | 0.296703297 | 0.296703297 | PASS | 0.296703297 | PASS |
| materials.DE_to_EN.recall_at_10 | 91 | 0.44233441768578236 | 0.736263736 | 0.736263736 | PASS | 0.736263736 | PASS |
| materials.DE_to_EN.recall_at_50 | 91 | 0.92865240086664136 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| materials.EN.recall_at_1 | 260 | 0.44845888861933086 | 0.519230769 | 0.519230769 | PASS | 0.519230769 | PASS |
| materials.EN.recall_at_10 | 260 | 0.76405002330119565 | 0.815384615 | 0.815384615 | PASS | 0.815384615 | PASS |
| materials.EN.recall_at_50 | 260 | 0.96872831975806062 | 0.992307692 | 0.992307692 | PASS | 0.992307692 | PASS |
| materials.EN_to_DE.recall_at_1 | 71 | 0.1418266331959632 | 0.098591549 | 0.098591549 | FAIL | 0.098591549 | FAIL |
| materials.EN_to_DE.recall_at_10 | 71 | 0.2737748557646652 | 0.492957746 | 0.492957746 | PASS | 0.492957746 | PASS |
| materials.EN_to_DE.recall_at_50 | 71 | 0.8864866068260312 | 0.971830986 | 0.971830986 | PASS | 0.971830986 | PASS |
| materials.all.recall_at_1 | 540 | 0.43642979156207889 | 0.533333333 | 0.533333333 | PASS | 0.533333333 | PASS |
| materials.all.recall_at_10 | 540 | 0.75220816237059929 | 0.842592593 | 0.842592593 | PASS | 0.842592593 | PASS |
| materials.all.recall_at_50 | 540 | 0.98641833189267558 | 0.996296296 | 0.996296296 | PASS | 0.996296296 | PASS |
| materials.cross_language.recall_at_1 | 162 | 0.13712386717696146 | 0.209876543 | 0.209876543 | PASS | 0.209876543 | PASS |
| materials.cross_language.recall_at_10 | 162 | 0.41695642649729947 | 0.629629630 | 0.629629630 | PASS | 0.629629630 | PASS |
| materials.cross_language.recall_at_50 | 162 | 0.95418187046447267 | 0.987654321 | 0.987654321 | PASS | 0.987654321 | PASS |
| vendors.DE.recall_at_1 | 121 | 0.93775527601439213 | 0.975206612 | 0.975206612 | PASS | 0.975206612 | PASS |
| vendors.DE.recall_at_10 | 121 | 0.96712246783404798 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.DE.recall_at_50 | 121 | 0.96712246783404798 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.EN.recall_at_1 | 12 | 0.78468919726236419 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.EN.recall_at_10 | 12 | 0.78468919726236419 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.EN.recall_at_50 | 12 | 0.78468919726236419 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.all.recall_at_1 | 171 | 0.95044303591917134 | 0.982456140 | 0.982456140 | PASS | 0.982456140 | PASS |
| vendors.all.recall_at_10 | 171 | 0.97383941257771844 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.all.recall_at_50 | 171 | 0.97383941257771844 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.other.recall_at_1 | 38 | 0.80639231946556356 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.other.recall_at_10 | 38 | 0.80639231946556356 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |
| vendors.other.recall_at_50 | 38 | 0.80639231946556356 | 1.000000000 | 1.000000000 | PASS | 1.000000000 | PASS |

Paired DE→EN recall@10 (strict improvement; p-value is information only):

| Backend | n | GTE | e5-small | GTE only | e5 only | Both | Neither | Exact McNemar p | Verdict |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| f32 | 91 | 0.736263736 | 0.329670330 | 37 | 0 | 30 | 24 | 1.45519152284e-11 | PASS |
| q8 | 91 | 0.736263736 | 0.329670330 | 37 | 0 | 30 | 24 | 1.45519152284e-11 | PASS |

f32: minimum cosine vs HF 0.999999999994; exact tokenizer IDs: True.

q8: minimum cosine vs HF 0.999976562590; exact tokenizer IDs: True.

q8 maximum per-cohort R@10 drop: 0.000000000 (limit 0.005).
All q8 cohort drops, raw-vector hashes, input/model/tool hashes and frozen gates hash are in the JSON report.
No tuning, repeated scoring/inference run, or throughput claim. Completed shards are retained locally.
heldout and heldout2 fixtures were not accessed. Frozen floors and rules are unchanged.
