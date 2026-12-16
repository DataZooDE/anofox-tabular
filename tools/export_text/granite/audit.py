"""Audit two exports and vocabulary-only quantization without model inference."""
import argparse
import json
from pathlib import Path
import numpy as np
from safetensors import safe_open
from granite_reference import PINS, sha, write


def audit(first, second):
    manifest = json.loads((first / 'manifest.json').read_text())
    assert manifest['source_revision'] == PINS['revision']
    assert manifest['implementation'] == PINS['implementation']
    report = {}
    for name in list(manifest['files']) + ['manifest.json', 'full.onnx']:
        digest, other = sha(first / name), sha(second / name)
        size = (first / name).stat().st_size
        if digest != other:
            raise ValueError('exports differ: ' + name)
        if name in manifest['files'] and manifest['files'][name] != dict(bytes=size, sha256=digest):
            raise ValueError('manifest mismatch: ' + name)
        report[name] = dict(sha256=digest, identical=True, bytes=size)
    mapping = json.loads((first / 'q8.map.json').read_text())['initializers']
    quantized = [(n, v) for n, v in mapping.items() if v['ggml_type'] != 'f32']
    assert len(quantized) == 1
    name, entry = quantized[0]
    assert name.endswith('word_embeddings.weight')
    assert entry['logical_shape'] == [250002, 768]
    assert not any('pooler' in key for key in mapping)
    assert any(v['logical_shape'] == [514, 768] for v in mapping.values())
    assert not entry['transposed'] and entry['ggml_type'] == 'q8_0'
    with safe_open(first/'f32.safetensors', framework='np') as f, safe_open(first/'q8.safetensors', framework='np') as q:
        assert set(f.keys()) == set(q.keys()) == set(mapping)
        for key in mapping:
            if key != name:
                assert np.array_equal(f.get_tensor(key), q.get_tensor(key)), key
    return report


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('first', type=Path)
    parser.add_argument('second', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    write(args.output, audit(args.first, args.second))


if __name__ == '__main__':
    main()
