"""Unregistered q8 candidate for every adapter-supported matrix layout."""
import argparse
import json
import shutil
from pathlib import Path
import numpy as np
import onnx
from onnx import numpy_helper
from export import packer
from gte_reference import sha, write


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    proto = onnx.load(args.assets / 'full.onnx')
    tensors, mapping = {}, dict(format_version=2, initializers={})
    metadata = {'format': 'anofox-ner-weights-v2'}
    for init in proto.graph.initializer:
        value = numpy_helper.to_array(init)
        if value.dtype != np.float32:
            continue
        layout = packer.packed_layout(proto, init, init.name)
        quant = layout is not None
        entry = dict(key=init.name, logical_shape=list(value.shape), ggml_type='q8_0' if quant else 'f32',
                     transposed=bool(layout) if quant else False)
        mapping['initializers'][init.name] = entry
        metadata['tensor:' + init.name] = json.dumps({k: entry[k] for k in ('logical_shape', 'ggml_type', 'transposed')}, sort_keys=True)
        if quant:
            matrix = np.ascontiguousarray(value.T if layout else value)
            tensors[init.name] = np.frombuffer(b''.join(packer.quantize_q8_0(matrix[i:i+1024])
                                             for i in range(0, len(matrix), 1024)), dtype=np.uint8)
        else:
            tensors[init.name] = np.ascontiguousarray(value)
    packer.save_deterministic(tensors, args.output / 'q8.safetensors', metadata)
    write(args.output / 'q8.map.json', mapping)
    for name in ('graph.onnx', 'tokenizer.json', 'config.json'):
        shutil.copyfile(args.assets / name, args.output / name)
    write(args.output / 'experiment.json', dict(status='unregistered experiment',
          source_manifest_sha256=sha(args.assets / 'manifest.json'),
          quantized_matrices=sum(v['ggml_type'] == 'q8_0' for v in mapping['initializers'].values()),
          files={n: dict(bytes=(args.output/n).stat().st_size, sha256=sha(args.output/n))
                 for n in ('q8.safetensors', 'q8.map.json', 'graph.onnx')}))


if __name__ == '__main__':
    main()
