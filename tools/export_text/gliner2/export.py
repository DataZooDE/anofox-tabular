"""Deterministic local export. No upload API or credentials are used."""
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
from reference import Graph, batch, load, sha, write, REVISION, LABELS
from download import verify
from normalize import normalize, topology_digest

# Shared quantizer and layout rules; no second q8 implementation.
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'export_ner'))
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
            quant = mode == 'q8' and layout is not None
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
    onnx.save(proto,target/'graph.onnx')

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--source',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--export-only', action='store_true', help='Write raw graph for architecture audit; does not accept or normalize it')
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=True)
    verify(a.source)
    m=load(a.source);g=Graph(m).eval()
    _,_,feed=batch(m,'Send 12 steel screws to London.',LABELS)
    axes={n:{0:'batch',1:'sequence'} for n in ('input_ids','attention_mask')}
    axes.update(word_indices={0:'batch',1:'words'},schema_indices={0:'batch',1:'schema'},span_indices={0:'batch',1:'spans'},logits={0:'batch',1:'labels',2:'words'},counts={0:'batch'})
    with torch.inference_mode():
        torch.onnx.export(g,tuple(feed.values()),str(a.output/'full.onnx'),input_names=list(feed),output_names=['logits','counts'],dynamic_axes=axes,opset_version=17,dynamo=False,external_data=False)
    del g,m
    proto=onnx.load(a.output/'full.onnx')
    print('topology_sha256',topology_digest(proto),flush=True)
    if a.export_only: return
    pack(normalize(proto),a.output)
    for name in ('tokenizer.json','config.json'):
        shutil.copyfile(a.source/name,a.output/name)
    for name in ('LICENSE','NOTICE','MODEL_CARD.md'):
        shutil.copyfile(Path(__file__).with_name(name),a.output/name)
    files=['graph.onnx','f32.safetensors','q8.safetensors','f32.map.json','q8.map.json','tokenizer.json','config.json','LICENSE','NOTICE','MODEL_CARD.md']
    write(a.output/'manifest.json',dict(format_version=1,source_repo='fastino/gliner2-multi-v1',source_revision=REVISION,license='Apache-2.0',optional_download=True,bundled=False,q8_status='candidate_requires_heldout_gates',max_width=8,max_labels=32,max_tokens=512,files={n:dict(bytes=(a.output/n).stat().st_size,sha256=sha(a.output/n)) for n in files}))

if __name__ == '__main__':main()
