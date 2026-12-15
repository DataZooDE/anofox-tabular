# Tversky development parity: PASS

1920 / 1920 identical first hits; no near-tie exceptions. Maximum winning/runner-up absolute score error: 3.245457245171224e-07 (limit 1e-6).

Granite cosine + 0.75 × Tversky, request-only penalty 1, catalogue-only penalty 0.25. Whole joined bilingual catalogue, 300 keys. Reference: pinned Round-6/7 scoring_rules.tversky_score. Development only; no heldout5 scoring.

Cosine uses a clamped double-precision dot product of pre-normalized vectors; non-finite dots contribute zero.

| Group | Cohort | n | Reference correct | Extension correct | Recall@1 |
|---|---|---:|---:|---:|---:|
| original | EN_to_DE | 240 | 224 | 224 | 0.933333333 |
| original | DE_to_EN | 240 | 239 | 239 | 0.995833333 |
| original | same_EN | 240 | 239 | 239 | 0.995833333 |
| original | same_DE | 240 | 236 | 236 | 0.983333333 |
| original | all | 960 | 938 | 938 | 0.977083333 |
| messy | EN_to_DE | 240 | 223 | 223 | 0.929166667 |
| messy | DE_to_EN | 240 | 237 | 237 | 0.987500000 |
| messy | same_EN | 240 | 238 | 238 | 0.991666667 |
| messy | same_DE | 240 | 233 | 233 | 0.970833333 |
| messy | all | 960 | 931 | 931 | 0.969791667 |
