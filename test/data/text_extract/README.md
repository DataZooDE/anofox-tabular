# Small GLiNER2 oracle goldens

`gliner2.json`: eight short EN/DE validation notes from the PR #157 fixture source.
The original fixture SHA-256, pinned model revision, schema slots, original byte
word boundaries, input tensors, raw span/count logits and decoded spans are stored
inside the JSON. Size: 395,027 bytes. Synthetic note text is MIT (DataZoo fixtures);
model inference outputs are generated locally. No model weights are included.

`dynamic.json`: three independently generated oracle cases with one label, three
labels and empty text (8,343 bytes). Together the checked-in goldens are 403,370
bytes, below the 1 MB budget.

Reproduce with `reference.py --small --split validation`; see
[the exporter instructions](../../../tools/export_text/gliner2/README.md).
Large validation/held-out goldens are generated into local staging and must not be
committed. The full model remains an optional external download.
