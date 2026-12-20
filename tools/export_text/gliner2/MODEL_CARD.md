---
license: apache-2.0
language: [en, de]
---
# GLiNER2 multilingual entity extraction, local ggml candidate

Source: fastino/gliner2-multi-v1, revision
ce747d79a8e362d3dee0b0b26d1201f7f1a8615a. Optional explicit download; never
bundled in the extension. Served through `text_extract` (canonical
`anofox_tab_text_extract`), registered as `gliner2-multi-v1` with default
`gliner2-q8-v1` (`q8_0`) weights.

This export retains the complete mDeBERTa encoder, span representation, count
prediction head, and first count-GRU state used by upstream entity extraction.
It specializes equal-length self-attention and batch-only Tile operations with
fail-closed topology and architecture assertions. All other architectures are
rejected. safetensors weights are separate from the ONNX graph.

fp32 is the numerical reference (`f32.safetensors`, 1.22 GB). `q8_0` uses the
shared packer on compatible matrices, including the word embedding table
(`q8.safetensors`, 368 MB); other tensors remain fp32. Both `f32` and `q8`
passed all heldout2 gates with Duden D2 unit-period attachment ON
(`bench/text/verdict.json`: `q8` EN exact F1 0.9062, DE 0.8643, 99.58% agreement
vs `f32`).

512 total subword tokens, maximum width eight words, adapter budget 32 unique
labels (schema token budget may be exhausted sooner). Scores are sigmoid span
logits, not calibrated correctness probabilities. A zero predicted entity count
abstains. Other counts do not cap entity predictions. Greedy selection runs per
label, so different labels may overlap. Long notes use whole-word windows with
at least 64 subwords and seven words of overlap, merged by confidence globally
per label. Offsets always refer to original UTF-8 bytes.

`text_extract` applies the gated Duden D2 written-unit-abbreviation period rule
for listed EN/DE `unit` abbreviations after window merging. Known diagnostic
limits include `ctns.` (outside the frozen 17-entry list) and DN diameter
boundaries. Other languages and platforms have not been quality-gated by this
local export.
