"""Deterministic Granite artifacts; reuse the existing safetensors/q8 packer."""
import argparse
import json
import shutil
import sys
from pathlib import Path
import onnx
import torch
from granite_reference import Graph, PINS, HERE, load, sha, write

# Import the established E5 packer under a distinct module name.
import importlib.util
sys.path.insert(0, str(HERE.parent / 'e5'))
spec = importlib.util.spec_from_file_location('e5_export', HERE.parent / 'e5/export.py')
packer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(packer)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    torch.set_num_threads(4)
    torch.set_num_interop_threads(1)
    model, tokenizer = load(args.source)
    graph = Graph(model).eval()
    feed = tokenizer(['steel screw', 'Edelstahlschraube'], padding=True, return_tensors='pt')
    feed['token_type_ids'] = torch.zeros_like(feed['input_ids'])
    names = ['input_ids', 'attention_mask', 'token_type_ids']
    with torch.inference_mode():
        expected = model(**feed).last_hidden_state
        assert torch.equal(expected, graph(**feed)), 'export wrapper differs from HF'
        torch.onnx.export(graph, tuple(feed[n] for n in names), str(args.output / 'full.onnx'),
                          input_names=names, output_names=['hidden'], opset_version=17, dynamo=False,
                          dynamic_axes={n: {0: 'batch', 1: 'sequence'} for n in names + ['hidden']},
                          external_data=False)
    del graph, model
    proto = onnx.load(args.output / 'full.onnx')
    onnx.checker.check_model(proto)
    packer.pack(proto, args.output)
    for name in ('tokenizer.json', 'config.json'):
        shutil.copyfile(args.source / name, args.output / name)
    shutil.copyfile(args.source / 'README.md', args.output / 'UPSTREAM_CARD.md')
    for name in ('LICENSE', 'NOTICE', 'MODEL_CARD.md', 'source.json'):
        shutil.copyfile(HERE / name, args.output / name)
    files = ['graph.onnx', 'f32.safetensors', 'q8.safetensors', 'f32.map.json', 'q8.map.json',
             'tokenizer.json', 'config.json', 'UPSTREAM_CARD.md', 'LICENSE', 'NOTICE', 'MODEL_CARD.md', 'source.json']
    write(args.output / 'manifest.json', dict(format_version=1, source_repo=PINS['repository'],
          source_revision=PINS['revision'], implementation=PINS['implementation'], license='Apache-2.0',
          dimension=768, max_tokens=512, pooling='CLS; host L2', prefix=None, default='f32',
          q8_status='candidate; vocabulary only; unregistered',
          files={n: dict(bytes=(args.output/n).stat().st_size, sha256=sha(args.output/n)) for n in files}))


if __name__ == '__main__':
    main()
