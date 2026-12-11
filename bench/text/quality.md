# Fresh heldout2: single rule2 gate

**PASS: fp32 and q8 satisfy the unchanged frozen gates.** Exact F1 floors are
EN 0.90 and DE 0.78. q8 agreement is 99.5812%; F1 drops are −0.000541 EN and
0.000168 DE. fp32 matches all 302 oracle windows, with maximum span/count sigmoid
errors 0.0000274846 / 0.00000408842. See [verdict.json](verdict.json).

One upstream oracle traversal and one ggml inference run per variant. Rule off
uses the same run’s raw merged spans; no second inference was performed.
PyTorch on means upstream raw spans followed by the frozen C++ rule.
Only rule-on overall exact F1, fp32 parity and q8 relative checks are gated.
All other measurements below are diagnostics. No tuning or rerun followed.

## Overall F1 and rule effect

| Backend | Language | Exact off | Exact on | Relaxed off | Relaxed on |
|---|---|---:|---:|---:|---:|
| pytorch | EN | 0.851852 | 0.905615 | 0.930108 | 0.930108 |
| pytorch | DE | 0.772714 | 0.864421 | 0.908576 | 0.908576 |
| ggml-f32 | EN | 0.851852 | 0.905615 | 0.930108 | 0.930108 |
| ggml-f32 | DE | 0.772714 | 0.864421 | 0.908576 | 0.908576 |
| ggml-q8 | EN | 0.852361 | 0.906157 | 0.930663 | 0.930663 |
| ggml-q8 | DE | 0.772624 | 0.864253 | 0.908371 | 0.908371 |

## pytorch, rule off

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.851852 | 0.930108 | 0.772714 | 0.908576 |
| quantity | 0.774059 | 0.824268 | 0.801382 | 0.829016 |
| unit | 0.387543 | 0.792388 | 0.321767 | 0.832808 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.989339 | 0.989339 | 0.900542 | 0.915009 |
| dimension | 0.974468 | 0.974468 | 0.734082 | 0.891386 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Unseen surfaces (diagnostic)

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.879185 | 0.900291 | 0.754392 | 0.914227 |
| quantity | 0.000000 | 0.000000 | 0.000000 | 0.000000 |
| unit | 0.459016 | 0.569672 | 0.321767 | 0.832808 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.989339 | 0.989339 | 0.900542 | 0.915009 |
| dimension | 0.970297 | 0.970297 | 0.689956 | 0.873362 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Recall slices (diagnostic)

| Language | Slice | Gold | Exact hits | Exact recall | Relaxed recall |
|---|---|---:|---:|---:|---:|
| EN | DN | 57 | 54 | 0.947368 | 0.947368 |
| EN | unit_abbreviation | 117 | 0 | 0.000000 | 1.000000 |
| EN | listed_unit_abbreviation | 90 | 0 | 0.000000 | 1.000000 |
| DE | DN | 73 | 59 | 0.808219 | 0.808219 |
| DE | unit_abbreviation | 164 | 2 | 0.012195 | 1.000000 |
| DE | listed_unit_abbreviation | 164 | 2 | 0.012195 | 1.000000 |

### Written unit abbreviations by form (diagnostic)

| Language | Form | Gold | Exact hits | Exact recall |
|---|---|---:|---:|---:|
| EN | ctns. | 27 | 0 | 0.000000 |
| EN | pcs. | 90 | 0 | 0.000000 |
| DE | ktn. | 19 | 0 | 0.000000 |
| DE | pkt. | 34 | 2 | 0.058824 |
| DE | stck. | 111 | 0 | 0.000000 |

## pytorch, rule on

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.905615 | 0.930108 | 0.864421 | 0.908576 |
| quantity | 0.774059 | 0.824268 | 0.801382 | 0.829016 |
| unit | 0.698962 | 0.792388 | 0.832808 | 0.832808 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.989339 | 0.989339 | 0.900542 | 0.915009 |
| dimension | 0.974468 | 0.974468 | 0.734082 | 0.891386 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Unseen surfaces (diagnostic)

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.914729 | 0.935166 | 0.866001 | 0.914227 |
| quantity | 0.000000 | 0.000000 | 0.000000 | 0.000000 |
| unit | 0.698962 | 0.792388 | 0.832808 | 0.832808 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.989339 | 0.989339 | 0.900542 | 0.915009 |
| dimension | 0.970297 | 0.970297 | 0.689956 | 0.873362 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Recall slices (diagnostic)

| Language | Slice | Gold | Exact hits | Exact recall | Relaxed recall |
|---|---|---:|---:|---:|---:|
| EN | DN | 57 | 54 | 0.947368 | 0.947368 |
| EN | unit_abbreviation | 117 | 90 | 0.769231 | 1.000000 |
| EN | listed_unit_abbreviation | 90 | 90 | 1.000000 | 1.000000 |
| DE | DN | 73 | 59 | 0.808219 | 0.808219 |
| DE | unit_abbreviation | 164 | 164 | 1.000000 | 1.000000 |
| DE | listed_unit_abbreviation | 164 | 164 | 1.000000 | 1.000000 |

### Written unit abbreviations by form (diagnostic)

| Language | Form | Gold | Exact hits | Exact recall |
|---|---|---:|---:|---:|
| EN | ctns. | 27 | 0 | 0.000000 |
| EN | pcs. | 90 | 90 | 1.000000 |
| DE | ktn. | 19 | 19 | 1.000000 |
| DE | pkt. | 34 | 34 | 1.000000 |
| DE | stck. | 111 | 111 | 1.000000 |

## ggml-f32, rule off

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.851852 | 0.930108 | 0.772714 | 0.908576 |
| quantity | 0.774059 | 0.824268 | 0.801382 | 0.829016 |
| unit | 0.387543 | 0.792388 | 0.321767 | 0.832808 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.989339 | 0.989339 | 0.900542 | 0.915009 |
| dimension | 0.974468 | 0.974468 | 0.734082 | 0.891386 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Unseen surfaces (diagnostic)

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.879185 | 0.900291 | 0.754392 | 0.914227 |
| quantity | 0.000000 | 0.000000 | 0.000000 | 0.000000 |
| unit | 0.459016 | 0.569672 | 0.321767 | 0.832808 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.989339 | 0.989339 | 0.900542 | 0.915009 |
| dimension | 0.970297 | 0.970297 | 0.689956 | 0.873362 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Recall slices (diagnostic)

| Language | Slice | Gold | Exact hits | Exact recall | Relaxed recall |
|---|---|---:|---:|---:|---:|
| EN | DN | 57 | 54 | 0.947368 | 0.947368 |
| EN | unit_abbreviation | 117 | 0 | 0.000000 | 1.000000 |
| EN | listed_unit_abbreviation | 90 | 0 | 0.000000 | 1.000000 |
| DE | DN | 73 | 59 | 0.808219 | 0.808219 |
| DE | unit_abbreviation | 164 | 2 | 0.012195 | 1.000000 |
| DE | listed_unit_abbreviation | 164 | 2 | 0.012195 | 1.000000 |

### Written unit abbreviations by form (diagnostic)

| Language | Form | Gold | Exact hits | Exact recall |
|---|---|---:|---:|---:|
| EN | ctns. | 27 | 0 | 0.000000 |
| EN | pcs. | 90 | 0 | 0.000000 |
| DE | ktn. | 19 | 0 | 0.000000 |
| DE | pkt. | 34 | 2 | 0.058824 |
| DE | stck. | 111 | 0 | 0.000000 |

## ggml-f32, rule on

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.905615 | 0.930108 | 0.864421 | 0.908576 |
| quantity | 0.774059 | 0.824268 | 0.801382 | 0.829016 |
| unit | 0.698962 | 0.792388 | 0.832808 | 0.832808 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.989339 | 0.989339 | 0.900542 | 0.915009 |
| dimension | 0.974468 | 0.974468 | 0.734082 | 0.891386 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Unseen surfaces (diagnostic)

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.914729 | 0.935166 | 0.866001 | 0.914227 |
| quantity | 0.000000 | 0.000000 | 0.000000 | 0.000000 |
| unit | 0.698962 | 0.792388 | 0.832808 | 0.832808 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.989339 | 0.989339 | 0.900542 | 0.915009 |
| dimension | 0.970297 | 0.970297 | 0.689956 | 0.873362 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Recall slices (diagnostic)

| Language | Slice | Gold | Exact hits | Exact recall | Relaxed recall |
|---|---|---:|---:|---:|---:|
| EN | DN | 57 | 54 | 0.947368 | 0.947368 |
| EN | unit_abbreviation | 117 | 90 | 0.769231 | 1.000000 |
| EN | listed_unit_abbreviation | 90 | 90 | 1.000000 | 1.000000 |
| DE | DN | 73 | 59 | 0.808219 | 0.808219 |
| DE | unit_abbreviation | 164 | 164 | 1.000000 | 1.000000 |
| DE | listed_unit_abbreviation | 164 | 164 | 1.000000 | 1.000000 |

### Written unit abbreviations by form (diagnostic)

| Language | Form | Gold | Exact hits | Exact recall |
|---|---|---:|---:|---:|
| EN | ctns. | 27 | 0 | 0.000000 |
| EN | pcs. | 90 | 90 | 1.000000 |
| DE | ktn. | 19 | 19 | 1.000000 |
| DE | pkt. | 34 | 34 | 1.000000 |
| DE | stck. | 111 | 111 | 1.000000 |

## ggml-q8, rule off

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.852361 | 0.930663 | 0.772624 | 0.908371 |
| quantity | 0.771488 | 0.821803 | 0.795181 | 0.822719 |
| unit | 0.388215 | 0.793761 | 0.321260 | 0.831496 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.991453 | 0.991453 | 0.900542 | 0.918626 |
| dimension | 0.976645 | 0.976645 | 0.741573 | 0.895131 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Unseen surfaces (diagnostic)

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.880233 | 0.901347 | 0.755510 | 0.915289 |
| quantity | 0.000000 | 0.000000 | 0.000000 | 0.000000 |
| unit | 0.459959 | 0.570842 | 0.321260 | 0.831496 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.991453 | 0.991453 | 0.900542 | 0.918626 |
| dimension | 0.972840 | 0.972840 | 0.698690 | 0.877729 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Recall slices (diagnostic)

| Language | Slice | Gold | Exact hits | Exact recall | Relaxed recall |
|---|---|---:|---:|---:|---:|
| EN | DN | 57 | 55 | 0.964912 | 0.964912 |
| EN | unit_abbreviation | 117 | 0 | 0.000000 | 1.000000 |
| EN | listed_unit_abbreviation | 90 | 0 | 0.000000 | 1.000000 |
| DE | DN | 73 | 59 | 0.808219 | 0.808219 |
| DE | unit_abbreviation | 164 | 2 | 0.012195 | 1.000000 |
| DE | listed_unit_abbreviation | 164 | 2 | 0.012195 | 1.000000 |

### Written unit abbreviations by form (diagnostic)

| Language | Form | Gold | Exact hits | Exact recall |
|---|---|---:|---:|---:|
| EN | ctns. | 27 | 0 | 0.000000 |
| EN | pcs. | 90 | 0 | 0.000000 |
| DE | ktn. | 19 | 0 | 0.000000 |
| DE | pkt. | 34 | 2 | 0.058824 |
| DE | stck. | 111 | 0 | 0.000000 |

## ggml-q8, rule on

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.906157 | 0.930663 | 0.864253 | 0.908371 |
| quantity | 0.771488 | 0.821803 | 0.795181 | 0.822719 |
| unit | 0.700173 | 0.793761 | 0.831496 | 0.831496 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.991453 | 0.991453 | 0.900542 | 0.918626 |
| dimension | 0.976645 | 0.976645 | 0.741573 | 0.895131 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Unseen surfaces (diagnostic)

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.915756 | 0.936200 | 0.867080 | 0.915289 |
| quantity | 0.000000 | 0.000000 | 0.000000 | 0.000000 |
| unit | 0.700173 | 0.793761 | 0.831496 | 0.831496 |
| product | 0.984881 | 0.989201 | 0.884688 | 0.975425 |
| material | 0.991453 | 0.991453 | 0.900542 | 0.918626 |
| dimension | 0.972840 | 0.972840 | 0.698690 | 0.877729 |
| street | 0.977376 | 0.986425 | 1.000000 | 1.000000 |
| postal_code | 0.991071 | 0.991071 | 1.000000 | 1.000000 |
| city | 0.986425 | 0.986425 | 1.000000 | 1.000000 |
| delivery_date | 1.000000 | 1.000000 | 1.000000 | 1.000000 |

### Recall slices (diagnostic)

| Language | Slice | Gold | Exact hits | Exact recall | Relaxed recall |
|---|---|---:|---:|---:|---:|
| EN | DN | 57 | 55 | 0.964912 | 0.964912 |
| EN | unit_abbreviation | 117 | 90 | 0.769231 | 1.000000 |
| EN | listed_unit_abbreviation | 90 | 90 | 1.000000 | 1.000000 |
| DE | DN | 73 | 59 | 0.808219 | 0.808219 |
| DE | unit_abbreviation | 164 | 164 | 1.000000 | 1.000000 |
| DE | listed_unit_abbreviation | 164 | 164 | 1.000000 | 1.000000 |

### Written unit abbreviations by form (diagnostic)

| Language | Form | Gold | Exact hits | Exact recall |
|---|---|---:|---:|---:|
| EN | ctns. | 27 | 0 | 0.000000 |
| EN | pcs. | 90 | 90 | 1.000000 |
| DE | ktn. | 19 | 19 | 1.000000 |
| DE | pkt. | 34 | 34 | 1.000000 |
| DE | stck. | 111 | 111 | 1.000000 |

## Provenance and history

Both fixture hashes were verified before any inference and are recorded in [rule2-run.json](rule2-run.json).
Fixtures were read at their frozen external paths; neither fixture file was copied into this worktree.
The rule, model, protocol and gates are unchanged. The ledger records the observation-only runner amendment
needed to save raw spans alongside rule-on output, with original and instrumented hashes.
The original fixture SQL exact scorer was cross-checked against the independent scorer for both cohorts
and all six backend/rule combinations, using the actual heldout2 split name and validation-only lexicon.
Complete counts and metrics: [heldout2-metrics.json](heldout2-metrics.json), [heldout2-f1.csv](heldout2-f1.csv).
Earlier results remain in Git and [before-rule/quality.md](before-rule/quality.md); they are not fresh gate evidence.
