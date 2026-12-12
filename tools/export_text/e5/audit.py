"""Verify staged artifact checksums and vocabulary-only quantization invariants."""
import argparse
import json
from pathlib import Path
import numpy as np
from safetensors import safe_open
from e5_common import sha,write

def audit(directory):
    manifest=json.loads((directory/'manifest.json').read_text())
    for name,pin in manifest['files'].items():
        if (directory/name).stat().st_size!=pin['bytes'] or sha(directory/name)!=pin['sha256']:
            raise ValueError('artifact checksum mismatch: '+name)
    mapping=json.loads((directory/'q8.map.json').read_text())['initializers']
    quant=[(n,v) for n,v in mapping.items() if v['ggml_type']!='f32']
    if len(quant)!=1: raise ValueError('expected exactly one quantized table')
    name,entry=quant[0]
    if not name.endswith('word_embeddings.weight') or entry['logical_shape']!=[250037,384] or entry['transposed'] or entry['ggml_type']!='q8_0':
        raise ValueError('unexpected quantization layout')
    with safe_open(directory/'f32.safetensors',framework='np') as f, safe_open(directory/'q8.safetensors',framework='np') as q:
        if set(f.keys())!=set(q.keys()) or set(f.keys())!=set(mapping):raise ValueError('tensor key mismatch')
        for key in f.keys():
            if key!=name and not np.array_equal(f.get_tensor(key),q.get_tensor(key)):
                raise ValueError('non-vocabulary tensor changed: '+key)
        n=len(f.keys())
    return dict(manifest_sha256=sha(directory/'manifest.json'),quantized_table=name,logical_shape=entry['logical_shape'],
        quantized_tensors=1,bit_identical_fp32_tensors=n-1,files=manifest['files'])

def main():
    p=argparse.ArgumentParser();p.add_argument('directory',type=Path);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    write(a.output,audit(a.directory))
if __name__=='__main__':main()
