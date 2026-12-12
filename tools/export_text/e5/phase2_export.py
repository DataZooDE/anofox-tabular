"""Pinned e5-base export; reuses the audited vocabulary-only packer."""
import argparse
import json
import shutil
from pathlib import Path
import onnx
import torch
from transformers import AutoModel,AutoTokenizer
from export import Graph,pack
from e5_common import sha,write

def load_base(source):
    pins=json.loads(Path(__file__).with_name('source-base.json').read_text())
    for name,digest in pins['files'].items():
        if sha(source/name)!=digest:raise ValueError('source checksum '+name)
    torch.set_num_threads(4)
    model=AutoModel.from_pretrained(source,local_files_only=True,attn_implementation='eager').eval().float()
    tokenizer=AutoTokenizer.from_pretrained(source,local_files_only=True)
    assert model.config.model_type=='xlm-roberta' and model.config.hidden_size==768
    return model,tokenizer,pins

def main():
    p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    a.output.mkdir(parents=True,exist_ok=True)
    model,t,pins=load_base(a.source)
    feed=t(['query: steel screw','passage: Edelstahlschraube'],padding=True,return_tensors='pt')
    feed['token_type_ids']=torch.zeros_like(feed['input_ids'])
    names=['input_ids','attention_mask','token_type_ids']
    with torch.inference_mode():
        torch.onnx.export(Graph(model),tuple(feed[n] for n in names),str(a.output/'full.onnx'),input_names=names,output_names=['hidden'],dynamic_axes={n:{0:'batch',1:'sequence'} for n in names+['hidden']},opset_version=17,dynamo=False,external_data=False)
    del model
    proto=onnx.load(a.output/'full.onnx');onnx.checker.check_model(proto);pack(proto,a.output)
    for n in ('tokenizer.json','config.json'):shutil.copyfile(a.source/n,a.output/n)
    shutil.copyfile(a.source/'README.md',a.output/'UPSTREAM_CARD.md')
    shutil.copyfile(Path(__file__).with_name('LICENSE'),a.output/'LICENSE')
    notice=Path(__file__).with_name('NOTICE').read_text().replace('multilingual-e5-small','multilingual-e5-base').replace('614241f622f53c4eeff9890bdc4f31cfecc418b3',pins['revision'])
    (a.output/'NOTICE').write_text(notice)
    (a.output/'MODEL_CARD.md').write_text('# multilingual-e5-base\n\nOptional fp32 XLM-R embedder, 768 dimensions, 512-token window.\nSource: intfloat/multilingual-e5-base at '+pins['revision']+'.\nMIT per pinned upstream card. Unigram, query/passage prefixes, mask mean and host L2.\nq8 vocabulary-only is an unapproved candidate until all frozen gates pass.\nLocal staging only; no uploaded mirror.\n')
    files=['graph.onnx','f32.safetensors','q8.safetensors','f32.map.json','q8.map.json','tokenizer.json','config.json','UPSTREAM_CARD.md','LICENSE','NOTICE','MODEL_CARD.md']
    write(a.output/'manifest.json',dict(source_repo=pins['repository'],source_revision=pins['revision'],dimension=768,max_tokens=512,default='f32',q8_status='candidate; vocabulary only; no held-out approval',files={n:dict(bytes=(a.output/n).stat().st_size,sha256=sha(a.output/n)) for n in files}))
if __name__=='__main__':main()
