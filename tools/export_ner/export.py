#!/usr/bin/env python3
"""Export pinned original NER models; no upload or extension changes."""
import argparse
import shutil
from pathlib import Path
from common import CACHE, MODELS, load_source, write_json


def export(name, out):
    import torch
    import onnx
    from weight_free import tensor_map, externalize

    model, tokenizer, source = load_source(name)
    uses_types = model.config.model_type == "bert"
    names = ["input_ids", "attention_mask"] + (["token_type_ids"] if uses_types else [])

    class Logits(torch.nn.Module):
        def __init__(self):
            super().__init__()
            self.model = model

        def forward(self, input_ids, attention_mask, token_type_ids=None):
            args = dict(input_ids=input_ids, attention_mask=attention_mask)
            if uses_types:
                args["token_type_ids"] = token_type_ids
            return self.model(**args).logits

    encoded = tokenizer(["John Smith works in London.", "Angela Merkel visited Berlin."], padding=True, return_tensors="pt")
    target = out / name
    target.mkdir(parents=True, exist_ok=True)
    full = CACHE / name / "fp32.onnx"
    full.parent.mkdir(parents=True, exist_ok=True)
    # Opset 17 emits LayerNormalization, Erf GELU and ordinary eager attention,
    # all in the adapter's ggml_ops.hpp table. No SDPA/custom Torch operators.
    torch.onnx.export(Logits().eval(), tuple(encoded[n] for n in names), str(full),
        input_names=names, output_names=["logits"], opset_version=17, dynamo=False,
        dynamic_axes={n: {0: "B", 1: "T"} for n in names + ["logits"]},
        do_constant_folding=True, external_data=False)
    proto = onnx.load(full)
    onnx.checker.check_model(proto)
    mapping = tensor_map(proto, {k: v.detach().numpy() for k, v in model.state_dict().items()})
    write_json(target / "tensor_map.json", dict(format_version=1, initializers=mapping))
    onnx.save(externalize(proto), target / "graph.onnx")
    shutil.copyfile(source / "vocab.txt", target / "vocab.txt")
    config = model.config.to_dict()
    config.pop("_name_or_path", None)  # Do not publish a machine-local snapshot path.
    config.update(uses_token_type_ids=uses_types, do_lower_case=False, source_repo=MODELS[name][0], source_revision=MODELS[name][1])
    write_json(target / "config.json", config)
    shutil.copyfile(Path(__file__).parent / "licenses" / f"{MODELS[name][2]}.txt", target / "LICENSE")
    repo, revision, license_id = MODELS[name]
    (target / "README.md").write_text(f"""---
license: {license_id.lower()}
base_model: {repo}
tags:
- token-classification
- named-entity-recognition
- ggml
- anofox-tabular
---
# {name}

Converted for anofox-tabular from [{repo}](https://huggingface.co/{repo}/tree/{revision}).
Original model authors: {'Elastic; fine-tuned from the DistilBERT model by Hugging Face' if name == 'distilbert-en' else 'David Adelani (Davlan) and collaborators; fine-tuned from multilingual BERT/DistilBERT'}.
Source revision: `{revision}`. The original model license applies; see LICENSE.

This model is converted for anofox-tabular. The weight-free opset-17 ONNX graph uses
external weights. Linear matrices use ggml block_q8_0 and word embeddings use block_q6_K;
biases, LayerNorm and position/type embeddings remain float32. This lossy conversion
is intended for the anofox-ggml-adapter CPU backend. See the export tool's results
for measured agreement; this is not an accuracy or performance guarantee.
""")
    (out / "README.md").write_text("---\nlicense: other\nlicense_name: per-model-license\nlicense_link: https://huggingface.co/datazoo/anofox-ner-models/blob/main/README.md\ntags:\n- token-classification\n- ggml\n---\n# Anofox NER models\n\nModels converted for anofox-tabular. Original authors retain credit and licenses.\n\n| Model | Source | License |\n| --- | --- | --- |\n" + "".join(f"| [{n}]({n}/README.md) | {r} | {lic} |\n" for n, (r, _, lic) in MODELS.items()))
    print(f"Exported {name}: {len(mapping)} external initializers; fp32 reference {full}", flush=True)
    return target, full


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", choices=MODELS, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    from quantize import pack, manifest
    target, full = export(args.model, args.out.expanduser())
    pack(full, target)
    manifest(target.parent)


if __name__ == "__main__":
    main()
