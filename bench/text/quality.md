# GLiNER2 quality results

Threshold 0.5. Exact means identical label and UTF-8 byte bounds. Relaxed means
maximum one-to-one matching of the same label at byte IoU ≥ 0.5. Unseen surfaces
are label-specific, compared only with validation notes. Detailed counts, precision
and recall are in `f1.csv`. These are synthetic integration fixtures.

Results below apply the frozen optional unit-period rule. PyTorch rows mean
upstream raw oracle spans followed by the same C++ post-processing pass.
Raw graph logits/decoded spans remain independently parity-checked.
See [the protocol](rule-protocol.md) and [before-rule tables](before-rule/quality.md).

## Before rule / after rule

| Backend | Split/cohort | Language | Exact before | Exact after | Relaxed before | Relaxed after |
|---|---|---|---:|---:|---:|---:|
| pytorch | validation/all | EN | 0.954784 | 0.954784 | 0.959371 | 0.959371 |
| pytorch | validation/all | DE | 0.836204 | 0.836204 | 0.940223 | 0.940223 |
| pytorch | heldout/all | EN | 0.892610 | 0.892610 | 0.954388 | 0.954388 |
| pytorch | heldout/all | DE | 0.869738 | 0.869738 | 0.934016 | 0.934016 |
| pytorch | heldout/unseen_surface | EN | 0.876111 | 0.876111 | 0.967067 | 0.967067 |
| pytorch | heldout/unseen_surface | DE | 0.861538 | 0.861538 | 0.968205 | 0.968205 |
| ggml-f32 | validation/all | EN | 0.954784 | 0.954784 | 0.959371 | 0.959371 |
| ggml-f32 | validation/all | DE | 0.836204 | 0.836204 | 0.940223 | 0.940223 |
| ggml-f32 | heldout/all | EN | 0.892610 | 0.892610 | 0.954388 | 0.954388 |
| ggml-f32 | heldout/all | DE | 0.869738 | 0.869738 | 0.934016 | 0.934016 |
| ggml-f32 | heldout/unseen_surface | EN | 0.876111 | 0.876111 | 0.967067 | 0.967067 |
| ggml-f32 | heldout/unseen_surface | DE | 0.861538 | 0.861538 | 0.968205 | 0.968205 |
| ggml-q8 | validation/all | EN | 0.954754 | 0.954754 | 0.959344 | 0.959344 |
| ggml-q8 | validation/all | DE | 0.838230 | 0.838230 | 0.940898 | 0.940898 |
| ggml-q8 | heldout/all | EN | 0.891837 | 0.891837 | 0.953562 | 0.953562 |
| ggml-q8 | heldout/all | DE | 0.868848 | 0.868848 | 0.933713 | 0.933713 |
| ggml-q8 | heldout/unseen_surface | EN | 0.875196 | 0.875196 | 0.966057 | 0.966057 |
| ggml-q8 | heldout/unseen_surface | DE | 0.860954 | 0.860954 | 0.967676 | 0.967676 |

## pytorch

### validation / all

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.9548 | 0.9594 | 0.8362 | 0.9402 |
| quantity | 0.9831 | 0.9831 | 0.9619 | 0.9619 |
| unit | 1.0000 | 1.0000 | 0.4204 | 0.9956 |
| product | 0.9503 | 0.9806 | 0.8923 | 0.9978 |
| material | 0.9764 | 0.9764 | 0.9805 | 0.9805 |
| dimension | 0.8193 | 0.8193 | 0.6859 | 0.6859 |
| street | 0.9637 | 0.9637 | 1.0000 | 1.0000 |
| postal_code | 0.9151 | 0.9151 | 0.8288 | 0.8288 |
| city | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### heldout / all

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.8926 | 0.9544 | 0.8697 | 0.9340 |
| quantity | 0.9526 | 0.9526 | 0.9556 | 0.9556 |
| unit | 0.6628 | 0.9865 | 0.6477 | 0.9964 |
| product | 0.9084 | 0.9924 | 0.9464 | 1.0000 |
| material | 0.9775 | 0.9775 | 0.9947 | 0.9947 |
| dimension | 0.7917 | 0.7917 | 0.6207 | 0.6207 |
| street | 0.9910 | 1.0000 | 0.9848 | 0.9848 |
| postal_code | 0.9212 | 0.9212 | 0.8230 | 0.8230 |
| city | 1.0000 | 1.0000 | 0.9950 | 0.9950 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### heldout / unseen_surface

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.8761 | 0.9671 | 0.8615 | 0.9682 |
| quantity | 0.0000 | 0.0000 | 0.0000 | 0.0000 |
| unit | 0.6628 | 0.9865 | 0.6477 | 0.9964 |
| product | 0.4400 | 0.5200 | 0.7123 | 0.8767 |
| material | 0.9775 | 0.9775 | 0.9947 | 0.9947 |
| dimension | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| street | 0.9910 | 1.0000 | 0.9848 | 0.9848 |
| postal_code | 0.9212 | 0.9212 | 0.8230 | 0.8230 |
| city | 1.0000 | 1.0000 | 0.9950 | 0.9950 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### Known boundary weaknesses (held-out)

| Slice | Gold | Exact hits | Relaxed hits | Exact recall |
|---|---:|---:|---:|---:|
| DN_dimensions_DE | 165 | 11 | 11 | 0.0667 |
| DN_dimensions_EN | 140 | 50 | 50 | 0.3571 |
| german_St | 0 | 0 | 0 | not represented |
| german_Stck | 99 | 1 | 99 | 0.0101 |
| german_Stk | 45 | 45 | 45 | 1.0000 |
| german_Stk_St | 45 | 45 | 45 | 1.0000 |

## ggml-f32

### validation / all

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.9548 | 0.9594 | 0.8362 | 0.9402 |
| quantity | 0.9831 | 0.9831 | 0.9619 | 0.9619 |
| unit | 1.0000 | 1.0000 | 0.4204 | 0.9956 |
| product | 0.9503 | 0.9806 | 0.8923 | 0.9978 |
| material | 0.9764 | 0.9764 | 0.9805 | 0.9805 |
| dimension | 0.8193 | 0.8193 | 0.6859 | 0.6859 |
| street | 0.9637 | 0.9637 | 1.0000 | 1.0000 |
| postal_code | 0.9151 | 0.9151 | 0.8288 | 0.8288 |
| city | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### heldout / all

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.8926 | 0.9544 | 0.8697 | 0.9340 |
| quantity | 0.9526 | 0.9526 | 0.9556 | 0.9556 |
| unit | 0.6628 | 0.9865 | 0.6477 | 0.9964 |
| product | 0.9084 | 0.9924 | 0.9464 | 1.0000 |
| material | 0.9775 | 0.9775 | 0.9947 | 0.9947 |
| dimension | 0.7917 | 0.7917 | 0.6207 | 0.6207 |
| street | 0.9910 | 1.0000 | 0.9848 | 0.9848 |
| postal_code | 0.9212 | 0.9212 | 0.8230 | 0.8230 |
| city | 1.0000 | 1.0000 | 0.9950 | 0.9950 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### heldout / unseen_surface

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.8761 | 0.9671 | 0.8615 | 0.9682 |
| quantity | 0.0000 | 0.0000 | 0.0000 | 0.0000 |
| unit | 0.6628 | 0.9865 | 0.6477 | 0.9964 |
| product | 0.4400 | 0.5200 | 0.7123 | 0.8767 |
| material | 0.9775 | 0.9775 | 0.9947 | 0.9947 |
| dimension | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| street | 0.9910 | 1.0000 | 0.9848 | 0.9848 |
| postal_code | 0.9212 | 0.9212 | 0.8230 | 0.8230 |
| city | 1.0000 | 1.0000 | 0.9950 | 0.9950 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### Known boundary weaknesses (held-out)

| Slice | Gold | Exact hits | Relaxed hits | Exact recall |
|---|---:|---:|---:|---:|
| DN_dimensions_DE | 165 | 11 | 11 | 0.0667 |
| DN_dimensions_EN | 140 | 50 | 50 | 0.3571 |
| german_St | 0 | 0 | 0 | not represented |
| german_Stck | 99 | 1 | 99 | 0.0101 |
| german_Stk | 45 | 45 | 45 | 1.0000 |
| german_Stk_St | 45 | 45 | 45 | 1.0000 |

## ggml-q8

### validation / all

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.9548 | 0.9593 | 0.8382 | 0.9409 |
| quantity | 0.9831 | 0.9831 | 0.9619 | 0.9619 |
| unit | 1.0000 | 1.0000 | 0.4204 | 0.9956 |
| product | 0.9524 | 0.9827 | 0.9011 | 0.9978 |
| material | 0.9764 | 0.9764 | 0.9826 | 0.9826 |
| dimension | 0.8193 | 0.8193 | 0.6897 | 0.6897 |
| street | 0.9583 | 0.9583 | 1.0000 | 1.0000 |
| postal_code | 0.9151 | 0.9151 | 0.8288 | 0.8288 |
| city | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### heldout / all

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.8918 | 0.9536 | 0.8688 | 0.9337 |
| quantity | 0.9508 | 0.9508 | 0.9556 | 0.9556 |
| unit | 0.6628 | 0.9865 | 0.6441 | 0.9964 |
| product | 0.9084 | 0.9924 | 0.9445 | 0.9982 |
| material | 0.9757 | 0.9757 | 0.9947 | 0.9947 |
| dimension | 0.7917 | 0.7917 | 0.6207 | 0.6207 |
| street | 0.9910 | 1.0000 | 0.9848 | 0.9848 |
| postal_code | 0.9174 | 0.9174 | 0.8230 | 0.8230 |
| city | 1.0000 | 1.0000 | 0.9950 | 0.9950 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### heldout / unseen_surface

| Label | EN exact | EN relaxed | DE exact | DE relaxed |
|---|---:|---:|---:|---:|
| all | 0.8752 | 0.9661 | 0.8610 | 0.9677 |
| quantity | 0.0000 | 0.0000 | 0.0000 | 0.0000 |
| unit | 0.6628 | 0.9865 | 0.6453 | 0.9947 |
| product | 0.4400 | 0.5200 | 0.7123 | 0.8767 |
| material | 0.9757 | 0.9757 | 0.9947 | 0.9947 |
| dimension | 1.0000 | 1.0000 | 1.0000 | 1.0000 |
| street | 0.9910 | 1.0000 | 0.9848 | 0.9848 |
| postal_code | 0.9174 | 0.9174 | 0.8230 | 0.8230 |
| city | 1.0000 | 1.0000 | 0.9950 | 0.9950 |
| delivery_date | 1.0000 | 1.0000 | 1.0000 | 1.0000 |

### Known boundary weaknesses (held-out)

| Slice | Gold | Exact hits | Relaxed hits | Exact recall |
|---|---:|---:|---:|---:|
| DN_dimensions_DE | 165 | 11 | 11 | 0.0667 |
| DN_dimensions_EN | 140 | 50 | 50 | 0.3571 |
| german_St | 0 | 0 | 0 | not represented |
| german_Stck | 99 | 1 | 99 | 0.0101 |
| german_Stk | 45 | 44 | 45 | 0.9778 |
| german_Stk_St | 45 | 44 | 45 | 0.9778 |

## Boundary policy and possible future changes

Validation annotates German `Stk.` (76) and `St.` (70), including the period.
Held-out instead annotates `Stk` (99; 45 followed by a sentence period) and
`Stck.` (99). The Stk slice selects those 45 visible `Stk.` contexts but scores the
original gold bounds; there are no held-out `St.` spans to measure. This boundary
difference makes unconditional period extension particularly inappropriate.

Only the frozen, flag-controlled unit-period rule was applied; see rule-protocol.md.
No DN correction was applied. A future dimension parser or training/schema change
would require separate owner approval and validation. Existing boundary errors
are retained honestly; no rule was tuned on the new held-out results.
