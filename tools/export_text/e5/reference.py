"""HF fp32 oracle. Mean pooling follows the pinned E5 model card."""
import argparse
import csv
import json
from pathlib import Path
import torch
from transformers import AutoModel, AutoTokenizer
from e5_common import ROOT, REVISION, write
from download import verify

def load(source):
    verify(source)
    torch.set_num_threads(4)
    torch.set_num_interop_threads(1)
    model=AutoModel.from_pretrained(source,local_files_only=True,attn_implementation='eager').eval().float()
    tokenizer=AutoTokenizer.from_pretrained(source,local_files_only=True)
    assert model.config.hidden_size==384 and model.config.max_position_embeddings==512
    assert tokenizer.pad_token_id==1
    return model,tokenizer

class Graph(torch.nn.Module):
    def __init__(self,model):
        super().__init__();self.model=model
    def forward(self,input_ids,attention_mask,token_type_ids):
        return self.model(input_ids=input_ids,attention_mask=attention_mask,token_type_ids=token_type_ids).last_hidden_state

def encode(model,tokenizer,records):
    out=[]
    with torch.inference_mode():
        for i,r in enumerate(records):
            assert r['kind'] in ('query','passage')
            feed=tokenizer(r['kind']+': '+r['text'],max_length=512,truncation=True,return_tensors='pt')
            feed['token_type_ids']=torch.zeros_like(feed['input_ids'])
            hidden=Graph(model)(**feed)
            mask=feed['attention_mask'].unsqueeze(-1)
            pooled=(hidden*mask).sum(1)/mask.sum(1)
            normalized=torch.nn.functional.normalize(pooled,p=2,dim=1)
            out.append(dict(r,ids=feed['input_ids'][0].tolist(),pooled=pooled[0].tolist(),normalized=normalized[0].tolist()))
            if (i+1)%100==0: print('HF',i+1,'/',len(records),flush=True)
    return out

def golden_inputs():
    fixtures=ROOT/'test/data/text'
    def first(name,column):
        with (fixtures/name).open() as f:
            return next(r[column] for r in csv.DictReader(f) if r.get('split')=='validation')
    texts=[first('vendors.csv','name'),first('materials_messy.csv','description'),
           'Bitte 12 Edelstahlschrauben nach München liefern.',
           'Send twelve stainless steel screws to London.', '', ' \t\n',
           'Müller Mu\u0308ller Straße STRASSE ẞ İ ı 📦\u00a0ﬁ Ａ\u200b',
           'a\x00b\r\n東京 <s> </s> <unk>',
           'Werkstoff Edelstahl Schraube DN50. '*200]
    return [dict(record_id=f'gold-{i}-{kind}',text=text,kind=kind) for i,text in enumerate(texts) for kind in ('query','passage')]

def main():
    p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--input',type=Path)
    a=p.parse_args();m,t=load(a.source)
    records=json.loads(a.input.read_text())['records'] if a.input else golden_inputs()
    write(a.output,dict(model_revision=REVISION,oracle='HF eager fp32; mask mean; torch L2',records=encode(m,t,records)))
if __name__=='__main__':main()
