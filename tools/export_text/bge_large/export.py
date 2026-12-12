"""Deterministic fp32 ONNX + safetensors export; no upload; Linear-and-vocabulary q8 candidate."""
import argparse
import json
import shutil
import struct
import sys
from pathlib import Path
import numpy as np
import onnx
from onnx import numpy_helper
import onnxruntime as ort
import torch
from reference import Graph, load, feed, write, sha, PINS


sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'export_ner'))
from q8_0 import quantize_q8_0
from quantize import packed_layout

def save_deterministic(tensors,path,mapping=None):
    header={'__metadata__':{'format':'anofox-ner-weights-v2'}}
    if mapping:
        for name,entry in mapping['initializers'].items():
            header['__metadata__']['tensor:'+name]=json.dumps({k:entry[k] for k in ('logical_shape','ggml_type','transposed')},sort_keys=True)
    offset=0
    for name in sorted(tensors):
        a=tensors[name]
        header[name]=dict(dtype='U8' if a.dtype==np.uint8 else 'F32',shape=list(a.shape),data_offsets=[offset,offset+a.nbytes])
        offset+=a.nbytes
    raw=json.dumps(header,sort_keys=True,separators=(',',':'),ensure_ascii=False).encode()
    raw+=b' '*(-len(raw)%8)
    with path.open('wb') as out:
        out.write(struct.pack('<Q',len(raw)));out.write(raw)
        for name in sorted(tensors): out.write(tensors[name].tobytes())
    return header,len(raw)+8


def pack(proto,target):
    tensors={i.name:np.ascontiguousarray(numpy_helper.to_array(i,base_dir=str(target))) for i in proto.graph.initializer if i.data_type==onnx.TensorProto.FLOAT}
    assert len(tensors)==len(proto.graph.initializer), 'Audit non-float initializer before export'
    mapping={'format_version':2,'initializers':{}}
    for init in proto.graph.initializer:
        mapping['initializers'][init.name]=dict(key=init.name,logical_shape=list(init.dims),ggml_type='f32',transposed=False)
    header,base=save_deterministic(tensors,target/'f32.safetensors',mapping)
    write(target/'f32.map.json',mapping)
    packed={};qmap={'format_version':2,'initializers':{}}
    for init in proto.graph.initializer:
        array=tensors[init.name];layout=packed_layout(proto,init,init.name)
        entry=dict(mapping['initializers'][init.name]);qmap['initializers'][init.name]=entry
        if layout is not None:
            entry.update(ggml_type='q8_0',transposed=bool(layout))
            matrix=np.ascontiguousarray(array.T if layout else array)
            packed[init.name]=np.frombuffer(b''.join(quantize_q8_0(matrix[i:i+256]) for i in range(0,len(matrix),256)),dtype=np.uint8)
        else: packed[init.name]=array
    save_deterministic(packed,target/'q8.safetensors',qmap)
    write(target/'q8.map.json',qmap)
    for init in proto.graph.initializer:
        begin,end=header[init.name]['data_offsets']
        for field in ('raw_data','float_data','int32_data','int64_data','double_data'): init.ClearField(field)
        init.data_location=onnx.TensorProto.EXTERNAL
        del init.external_data[:]
        for k,v in [('location','f32.safetensors'),('offset',str(base+begin)),('length',str(end-begin))]:
            entry=init.external_data.add();entry.key=k;entry.value=v
    onnx.save(proto,target/'graph.onnx')
    onnx.checker.check_model(str(target/'graph.onnx'))


def main():
    p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    a.output.mkdir(parents=True,exist_ok=True)
    model=load(a.source);graph=Graph(model.model).eval()
    inputs,_=feed(model.tokenizer,[dict(a='Müller GmbH',b='Mueller GmbH'),dict(a='steel bolt',b='Stahlschraube M8')])
    names=['input_ids','attention_mask','token_type_ids']
    with torch.inference_mode():
        torch.onnx.export(graph,tuple(inputs[n] for n in names),str(a.output/'full.onnx'),
            input_names=names,output_names=['logits'],dynamic_axes={**{n:{0:'batch',1:'sequence'} for n in names},'logits':{0:'batch'}},
            opset_version=17,dynamo=False,external_data=True)
    onnx.checker.check_model(str(a.output/'full.onnx'));proto=onnx.load(a.output/'full.onnx',load_external_data=False);pack(proto,a.output)
    options=ort.SessionOptions();options.intra_op_num_threads=4
    session=ort.InferenceSession(str(a.output/'graph.onnx'),sess_options=options,providers=['CPUExecutionProvider'])
    errors=[]
    for rows in [[dict(a='',b='')],[dict(a='Müller GmbH',b='Mueller GmbH'),dict(a='',b='a'),dict(a='steel '*400,b='Schraube '*300)]]:
        inp,_=feed(model.tokenizer,rows)
        with torch.inference_mode(): ref=graph(*(inp[n] for n in names)).numpy()
        actual=session.run(None,{n:inp[n].numpy() for n in names})[0]
        error=float(np.max(np.abs(ref-actual)));assert error<=1e-3,error;errors.append(error)
    for name in ('tokenizer.json','config.json','source.json'):
        source=Path(__file__).with_name(name) if name=='source.json' else a.source/name
        shutil.copyfile(source,a.output/name)
    for name in ('LICENSE','NOTICE','MODEL_CARD.md'): shutil.copyfile(Path(__file__).with_name(name),a.output/name)
    shutil.copyfile(a.source/'README.md',a.output/'UPSTREAM_MODEL_CARD.md')
    files=['graph.onnx','f32.safetensors','f32.map.json','q8.safetensors','q8.map.json','tokenizer.json','config.json','source.json','LICENSE','NOTICE','MODEL_CARD.md','UPSTREAM_MODEL_CARD.md']
    write(a.output/'manifest.json',dict(format_version=1,source_repo=PINS['repository'],source_revision=PINS['revision'],license='MIT',
        precision='fp32',max_tokens=512,content_tokens_per_side=254,score='sigmoid(raw_logit)',segment_ids='all zero; type_vocab_size=1',
        upstream_activation='single raw classification logit',q8_status='candidate_requires_same_gates',
        ort_raw_logit_max_error=max(errors),files={n:dict(bytes=(a.output/n).stat().st_size,sha256=sha(a.output/n)) for n in files}))
    print('exported',a.output,'ORT error',max(errors),flush=True)

if __name__=='__main__':main()
