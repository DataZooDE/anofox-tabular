# Granite dense validation

round-3 validation only; dense cosine; no floors or release acceptance.

| Task / cohort | Metric | n | Spike HF | HF fp32 | ggml fp32 | Vocabulary q8 |
|---|---|---:|---:|---:|---:|---:|
| materials.all | recall_at_1 | 279 | 0.677419355 | 0.677419355 | 0.677419355 | 0.677419355 |
| materials.all | recall_at_10 | 279 | 0.978494624 | 0.978494624 | 0.978494624 | 0.978494624 |
| materials.EN | recall_at_1 | 119 | 0.697478992 | 0.697478992 | 0.697478992 | 0.697478992 |
| materials.EN | recall_at_10 | 119 | 0.966386555 | 0.966386555 | 0.966386555 | 0.966386555 |
| materials.DE | recall_at_1 | 160 | 0.662500000 | 0.662500000 | 0.662500000 | 0.662500000 |
| materials.DE | recall_at_10 | 160 | 0.987500000 | 0.987500000 | 0.987500000 | 0.987500000 |
| materials.cross_language | recall_at_1 | 80 | 0.425000000 | 0.425000000 | 0.425000000 | 0.425000000 |
| materials.cross_language | recall_at_10 | 80 | 0.925000000 | 0.925000000 | 0.925000000 | 0.925000000 |
| materials.DE_to_EN | recall_at_1 | 50 | 0.460000000 | 0.460000000 | 0.460000000 | 0.460000000 |
| materials.DE_to_EN | recall_at_10 | 50 | 0.960000000 | 0.960000000 | 0.960000000 | 0.960000000 |
| materials.EN_to_DE | recall_at_1 | 30 | 0.366666667 | 0.366666667 | 0.366666667 | 0.366666667 |
| materials.EN_to_DE | recall_at_10 | 30 | 0.866666667 | 0.866666667 | 0.866666667 | 0.866666667 |
| materials.same_EN | recall_at_1 | 89 | 0.808988764 | 0.808988764 | 0.808988764 | 0.808988764 |
| materials.same_EN | recall_at_10 | 89 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| materials.same_DE | recall_at_1 | 110 | 0.754545455 | 0.754545455 | 0.754545455 | 0.754545455 |
| materials.same_DE | recall_at_10 | 110 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| vendors.all | recall_at_1 | 143 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| vendors.all | recall_at_10 | 143 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| vendors.EN | recall_at_1 | 14 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| vendors.EN | recall_at_10 | 14 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| vendors.DE | recall_at_1 | 113 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| vendors.DE | recall_at_10 | 113 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| vendors.other | recall_at_1 | 16 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| vendors.other | recall_at_10 | 16 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| gleif.all | auc | 176 | 0.830061983 | 0.830061983 | 0.830061983 | 0.830061983 |
| gleif.rename | auc | 166 | 0.812500000 | 0.812500000 | 0.812500000 | 0.812645688 |
| gleif.other_alias | auc | 98 | 0.967045455 | 0.967045455 | 0.967045455 | 0.965909091 |

All tokenizer IDs are checked against the official tokenizer by the C++ runner.
f32: minimum validation cosine 0.999999999995; golden cosine 0.999999999997.
q8: minimum validation cosine 0.999995402741; golden cosine 0.999998269139.

f32: batch invariance passes 240 assertions, exact across row order and threads 1/4/8, and cosine >=0.99999 across compositions.
q8: batch invariance passes 240 assertions, exact across row order and threads 1/4/8, and cosine >=0.99999 across compositions.

Vocabulary q8: PASS; not registered.
No broader quantization, acceptance run, throughput measurement, floor proposal, or gate edit.
