"""One-shot HF candidate and score workers. Input preparation is separate.
Exclusive markers prevent accidental re-scoring. This tool never changes gates.
"""
import argparse
import json
from pathlib import Path
import numpy as np
import torch
from transformers import AutoModel,AutoTokenizer
from reference import write,sha,load,feed,sigmoid
from checkpoint import Checkpoints
from assessment import frozen_floors

def candidates(source,directory,expected_split='heldout2'):
    if (directory/'e5.complete.json').exists():raise FileExistsError('Candidates already complete; use the saved results')
    pins=json.loads(Path(__file__).with_name('e5_reference_source.json').read_text())
    assert pins['revision']==frozen_floors()['material']['embedder_revision']
    for name,meta in pins['files'].items():
        assert (source/name).stat().st_size==meta['bytes'] and sha(source/name)==meta['sha256'],name
    store=Checkpoints(directory,'e5',dict(inputs_sha256=sha(directory/'inputs.json'),source=pins,batch_size=16))
    torch.set_num_threads(4);torch.set_num_interop_threads(1)
    data=json.loads((directory/'inputs.json').read_text())
    assert data['split']==expected_split
    feed=data['embedding_feed'];model=None
    tokenizer=AutoTokenizer.from_pretrained(source,local_files_only=True)
    vectors=[]
    with torch.inference_mode():
        for i in range(0,len(feed),16):
            saved=store.read(i)
            ids=[r['record_id'] for r in feed[i:i+16]]
            if saved is not None:
                assert saved['ids']==ids
                vectors.extend(np.asarray(saved['vectors'],dtype=np.float32));continue
            if model is None:model=AutoModel.from_pretrained(source,local_files_only=True,attn_implementation='eager').float().cpu().eval()
            texts=[r['kind']+': '+r['text'] for r in feed[i:i+16]]
            inputs=tokenizer(texts,padding=True,truncation=True,max_length=512,return_tensors='pt')
            hidden=model(**inputs).last_hidden_state;mask=inputs['attention_mask'].unsqueeze(-1).bool()
            pooled=hidden.masked_fill(~mask,0).sum(1)/mask.sum(1)
            batch=torch.nn.functional.normalize(pooled,p=2,dim=1).numpy()
            store.write(i,dict(ids=ids,vectors=batch.tolist()))
            vectors.extend(batch)
    store.close()
    np.save(directory/'e5-vectors.npy',np.asarray(vectors))
    vv={r['record_id']:np.asarray(v,dtype=np.float64) for r,v in zip(feed,vectors)}
    catalogue=sorted(data['catalogue'],key=lambda r:r['material_no']);ids=[r['material_no'] for r in catalogue]
    matrix=np.asarray([vv['cat:'+key] for key in ids]);by_id={r['material_no']:r for r in catalogue}
    ranks={};records=list(data['identity_pairs'])
    for query in data['materials']:
        if not query['material_no']:continue
        ranked=[ids[i] for i in np.argsort(-(matrix@vv['mat:'+query['record_id']]),kind='stable')[:50]]
        ranks[query['record_id']]=ranked
        for key in ranked:
            candidate=by_id[key];lang=query['language']
            text=candidate['canonical_'+lang.lower()] or candidate['canonical_'+('de' if lang=='EN' else 'en')]
            records.append(dict(task='materials',id=query['record_id']+':'+key,a=query['description'],b=text,
                label=int(key==query['material_no']),cohort=lang,group='material:'+query['record_id'],limit=512,
                policy='half',cross_language=query['cross_language']=='true',candidate=key,**({'material_group':query['material_group']} if 'material_group' in query else {})))
    write(directory/'e5-rankings.json',ranks)
    write(directory/'pairs.json',dict(split=expected_split,records=records))
    write(directory/'e5.complete.json',dict(records=len(feed),queries=len(ranks),pairs=len(records),
        source_files={p.name:sha(p) for p in source.iterdir() if p.name in ('model.safetensors','config.json','tokenizer.json')}))
    print('E5 candidates complete',len(ranks),'queries;',len(records),'BGE pairs',flush=True)

def hf(source,directory,expected_split='heldout2'):
    if (directory/'hf-bge.complete.json').exists():raise FileExistsError('HF evaluation already complete; use the saved scores')
    inputs=json.loads((directory/'pairs.json').read_text());assert inputs['split']==expected_split
    store=Checkpoints(directory,'hf-bge',dict(inputs_sha256=sha(directory/'pairs.json'),source_pins=sha(Path(__file__).with_name('source.json')),batch_size=16))
    model=None;records=[]
    for i in range(0,len(inputs['records']),16):
        chunk=inputs['records'][i:i+16];saved=store.read(i)
        if saved is not None:
            assert [r['id'] for r in saved['records']]==[r['id'] for r in chunk]
            records.extend(saved['records']);continue
        if model is None:model=load(source)
        encoded,tokens=feed(model.tokenizer,chunk)
        with torch.inference_mode():logits=model.model(**encoded).logits[:,0].tolist()
        batch=[dict(r,encoding=t,logit=float(logit),score=sigmoid(float(logit))) for r,t,logit in zip(chunk,tokens,logits)]
        store.write(i,dict(records=batch))
        records.extend(batch)
        if i%256==0:print('HF pairs',len(records),'/',len(inputs['records']),flush=True)
    store.close()
    write(directory/'hf.json',dict(split=expected_split,records=records))
    write(directory/'hf-bge.complete.json',dict(records=len(records),sha256=sha(directory/'hf.json')))

def main():
    p=argparse.ArgumentParser();p.add_argument('action',choices=['candidates','hf']);p.add_argument('--source',type=Path,required=True);p.add_argument('--directory',type=Path,required=True);p.add_argument('--decision',type=Path,required=True);a=p.parse_args()
    frozen_floors()
    decision=json.loads(a.decision.read_text())
    assert decision['split']=='validation' and decision['heldout2_accessed'] is False
    assert decision['decision'] in ('fp32','q8_vocab')
    if decision['decision']=='q8_vocab':assert decision['accepted'] and decision['all_gates_pass'] and decision['parity_pass']
    if a.action=='candidates':candidates(a.source,a.directory)
    else:hf(a.source,a.directory)
if __name__=='__main__':main()
