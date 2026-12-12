"""Sentence-transformers fp32 oracle; only explicit validation snapshots are accepted."""
import argparse
import csv
import json
from pathlib import Path
import numpy as np
import torch
from sentence_transformers import SentenceTransformer
from e5_common import sha,write

def inputs(directory):
    def read(name,split=True):
        with (directory/(name+'.csv')).open() as f: values=list(csv.DictReader(f))
        if split and any(r.get('split')!='validation' for r in values):raise ValueError('validation-only snapshot required')
        return values
    cat=read('materials_catalogue',False);mat=read('materials_messy');vendors=read('vendors');pairs=read('gleif_de_pairs');truth=read('vendors_truth',False)
    if {r['record_id'] for r in truth}!={r['record_id'] for r in vendors}:raise ValueError('vendor truth must be validation-only')
    return records_from_rows(cat,mat,vendors,pairs,truth)

def records_from_rows(cat,mat,vendors,pairs,truth):
    records=[]
    def add(key,text,kind='passage'):records.append(dict(record_id=key,text=text,kind=kind))
    for r in cat:add('cat:'+r['material_no'],' | '.join(r[k] for k in ('canonical_en','canonical_de') if r[k]))
    for r in mat:add('mat:'+r['record_id'],r['description'],'query')
    for r in vendors:add('vendor:'+r['record_id'],' | '.join(r[k] for k in ('name','street','house_no','postal_code','city') if r[k]))
    for r in pairs:
        for side in ('legal_name','variant_name'):add(r['pair_id']+':'+side,r[side])
    return records,dict(catalogue=cat,materials=mat,vendors=vendors,pairs=pairs,vendor_truth=truth)

def main():
    p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--model',choices=['small'],required=True);p.add_argument('--validation',type=Path);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    pins=json.loads(Path(__file__).with_name('source.json').read_text())
    for n,d in pins['files'].items():
        if sha(a.source/n)!=d:raise ValueError('source checksum mismatch '+n)
    torch.set_num_threads(4);torch.set_num_interop_threads(1)
    st=SentenceTransformer(str(a.source),device='cpu',local_files_only=True,model_kwargs={'attn_implementation':'eager'})
    st.max_seq_length=512
    if a.validation: records,truth=inputs(a.validation)
    else:
        texts=['Müller GmbH — steel screws M10','', 'Mu\u0308ller Straße İ 📦\u00a0東京', 'Werkstoff Edelstahl Schraube DN50. '*200]
        records=[dict(record_id=f'synthetic-{i}-{kind}',text=t,kind=kind) for i,t in enumerate(texts) for kind in ('query','passage')];truth=None
    strings=[r['kind']+': '+r['text'] for r in records]
    vectors=st.encode(strings,batch_size=32,normalize_embeddings=False,show_progress_bar=True,convert_to_numpy=True)
    normalized=vectors/np.linalg.norm(vectors,axis=1,keepdims=True)
    for i,r in enumerate(records):
        r.update(ids=st.tokenizer(strings[i],max_length=512,truncation=True)['input_ids'],pooled=vectors[i].tolist(),normalized=normalized[i].tolist())
    write(a.output,dict(model_revision=pins['revision'],oracle='sentence-transformers 5.1.2 fp32 eager; mask mean; L2',records=records,truth=truth))
if __name__=='__main__':main()
