"""Deterministic E5 export; only the vocabulary table is quantized."""
import argparse
import json
import shutil
import struct
import sys
from pathlib import Path
import numpy as np
import onnx
from onnx import numpy_helper
import torch
from e5_common import sha, write, REVISION, REPO
from reference import Graph, load
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'export_ner'))
from q8_0 import quantize_q8_0
from quantize import packed_layout
sys.path.pop(0)

def save_deterministic(tensors, path, metadata):
    """safetensors serialization with sorted header keys (Rust metadata HashMap is random)."""
    header = {'__metadata__': metadata}
    offset = 0
    for name in sorted(tensors):
        a = tensors[name]
        header[name] = dict(dtype='F32' if a.dtype == np.float32 else 'U8', shape=list(a.shape), data_offsets=[offset, offset+a.nbytes])
        offset += a.nbytes
    raw = json.dumps(header,sort_keys=True,separators=(',',':'),ensure_ascii=False).encode()
    raw += b' ' * (-len(raw) % 8)
    with path.open('wb') as out:
        out.write(struct.pack('<Q', len(raw))); out.write(raw)
        for name in sorted(tensors): out.write(tensors[name].tobytes())

def pack(proto, target):
    # Keep shape constants in ONNX. Externalize every fp32 initializer.
    for mode in ('f32','q8'):
        tensors, mapping = {}, {'format_version':2,'initializers':{}}
        metadata = {'format':'anofox-ner-weights-v2'}
        for init in proto.graph.initializer:
            a = numpy_helper.to_array(init)
            if a.dtype != np.float32: continue
            layout = packed_layout(proto,init,init.name)
            quant = mode == 'q8' and init.name.endswith('word_embeddings.weight')
            if quant and layout is not False:
                raise ValueError('word table must be a supported, untransposed Gather')
            entry = dict(key=init.name,logical_shape=list(a.shape),ggml_type='q8_0' if quant else 'f32',transposed=bool(layout) if quant else False)
            mapping['initializers'][init.name] = entry
            metadata['tensor:'+init.name] = json.dumps({k:entry[k] for k in ('logical_shape','ggml_type','transposed')},sort_keys=True)
            if quant:
                matrix=np.ascontiguousarray(a.T if layout else a)
                tensors[init.name]=np.frombuffer(b''.join(quantize_q8_0(matrix[i:i+1024]) for i in range(0,len(matrix),1024)),dtype=np.uint8)
            else: tensors[init.name]=np.ascontiguousarray(a)
        save_deterministic(tensors,target/(mode+'.safetensors'),metadata)
        write(target/(mode+'.map.json'),mapping)
        del tensors
    for init in proto.graph.initializer:
        if init.data_type != onnx.TensorProto.FLOAT: continue
        for field in ('raw_data','float_data','int32_data','int64_data','double_data'): init.ClearField(field)
        init.data_location=onnx.TensorProto.EXTERNAL
        del init.external_data[:]
        loc=init.external_data.add();loc.key='location';loc.value='f32.safetensors'
    proto.doc_string = ''; proto.graph.doc_string = ''
    for node in proto.graph.node: node.doc_string = ''
    onnx.save(proto,target/'graph.onnx')

def main():
    p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=True)
    m,t=load(a.source)
    feed=t(['query: steel screw','passage: Edelstahlschraube'],padding=True,return_tensors='pt')
    feed['token_type_ids']=torch.zeros_like(feed['input_ids'])
    names=['input_ids','attention_mask','token_type_ids']
    axes={n:{0:'batch',1:'sequence'} for n in names+['hidden']}
    with torch.inference_mode():
        torch.onnx.export(Graph(m),tuple(feed[n] for n in names),str(a.output/'full.onnx'),input_names=names,output_names=['hidden'],dynamic_axes=axes,opset_version=17,dynamo=False,external_data=False)
    del m
    proto=onnx.load(a.output/'full.onnx');onnx.checker.check_model(proto)
    pack(proto,a.output)
    for n in ('tokenizer.json','config.json'):
        shutil.copyfile(a.source/n,a.output/n)
    shutil.copyfile(a.source/'README.md',a.output/'UPSTREAM_CARD.md')
    for n in ('LICENSE','NOTICE','MODEL_CARD.md'):
        shutil.copyfile(Path(__file__).with_name(n),a.output/n)
    files=['graph.onnx','f32.safetensors','q8.safetensors','f32.map.json','q8.map.json','tokenizer.json','config.json','UPSTREAM_CARD.md','LICENSE','NOTICE','MODEL_CARD.md']
    write(a.output/'manifest.json',dict(format_version=1,source_repo=REPO,source_revision=REVISION,license='MIT',dimension=384,max_tokens=512,pooling='attention-mask mean; host L2',default='f32',q6_status='unsupported: 384 columns not divisible by 256',q8_status='candidate; vocabulary only; requires frozen quality gates',files={n:dict(bytes=(a.output/n).stat().st_size,sha256=sha(a.output/n)) for n in files}))
if __name__=='__main__':main()
