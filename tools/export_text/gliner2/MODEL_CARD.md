---
license: apache-2.0
language: [en, de]
---
# GLiNER2 multilingual entity extraction, local ggml candidate

Source: fastino/gliner2-multi-v1, revision
ce747d79a8e362d3dee0b0b26d1201f7f1a8615a. Optional explicit download; never
bundled in the extension. No SQL function is registered by this phase.

This export retains the complete mDeBERTa encoder, span representation, count
prediction head, and first count-GRU state used by upstream entity extraction.
It specializes equal-length self-attention and batch-only Tile operations with
fail-closed topology and architecture assertions. All other architectures are
rejected. safetensors weights are separate from the ONNX graph.

fp32 is the numerical reference candidate. q8_0 uses the shared packer on
compatible matrices, including the word embedding table; other tensors remain
fp32. q8 is a candidate only until the independently frozen validation and
held-out gates pass. See the repository's bench/text results before distribution.

512 total subword tokens, maximum width eight words, adapter budget 32 unique
labels (schema token budget may be exhausted sooner). Scores are sigmoid span
logits, not calibrated correctness probabilities. A zero predicted entity count
abstains. Other counts do not cap entity predictions. Greedy selection runs per
label, so different labels may overlap. Long notes use whole-word windows with
at least 64 subwords and seven words of overlap, merged by confidence globally
per label. Offsets always refer to original UTF-8 bytes.

Synthetic EN/DE order-note fixtures test integration, not real-world accuracy.
Known boundary risks include German Stk./St. units and DN diameters. No domain
correction rules or fine-tuning are included. Other languages and platforms have
not been quality-gated by this local export.
