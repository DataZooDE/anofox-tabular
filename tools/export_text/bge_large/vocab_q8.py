"""Quantize only BGE's word-embedding Gather; preserve every other tensor bytewise."""
import argparse
import copy
import json
from pathlib import Path
import numpy as np
import onnx
from safetensors.numpy import load_file
from export import save_deterministic, quantize_q8_0
from reference import sha, write

WORD_TABLE='model.roberta.embeddings.word_embeddings.weight'

def quantize_vocabulary(tensors,mapping,name=WORD_TABLE):
    out=copy.deepcopy(mapping)
    packed=dict(tensors)
    table=tensors[name]
    assert table.dtype==np.float32 and table.ndim==2 and table.shape[1]%32==0
    assert all(v['ggml_type']=='f32' for v in mapping['initializers'].values())
    packed[name]=np.frombuffer(b''.join(quantize_q8_0(table[i:i+256]) for i in range(0,len(table),256)),dtype=np.uint8)
    out['initializers'][name].update(ggml_type='q8_0',transposed=False)
    return packed,out

def main():
    p=argparse.ArgumentParser();p.add_argument('--assets',type=Path,required=True);a=p.parse_args()
    graph=onnx.load(a.assets/'graph.onnx',load_external_data=False)
    consumers=[n for n in graph.graph.node if WORD_TABLE in n.input]
    assert consumers and all(n.op_type=='Gather' and n.input[0]==WORD_TABLE for n in consumers)
    tensors=load_file(a.assets/'f32.safetensors')
    mapping=json.loads((a.assets/'f32.map.json').read_text())
    packed,out=quantize_vocabulary(tensors,mapping)
    for name in tensors:
        if name!=WORD_TABLE:assert packed[name].tobytes()==tensors[name].tobytes()
    save_deterministic(packed,a.assets/'q8_vocab.safetensors',out)
    write(a.assets/'q8_vocab.map.json',out)
    write(a.assets/'q8_vocab.manifest.json',dict(precision='q8_vocab',quantized_tensor=WORD_TABLE,
        linear_precision='fp32',parent_fp32_sha256=sha(a.assets/'f32.safetensors'),
        files={n:dict(bytes=(a.assets/n).stat().st_size,sha256=sha(a.assets/n)) for n in ('q8_vocab.safetensors','q8_vocab.map.json')}))
    print('Vocabulary-only q8 exported',flush=True)
if __name__=='__main__':main()
