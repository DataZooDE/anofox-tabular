"""Development-only Granite kind experiment. Explicit cached development input only."""
import json,hashlib,itertools
from pathlib import Path
import numpy as np
from kind17 import *
from selection import folds,auc,se
from analyze_practice import interval
from analyze16 import mean_ci
ROOT=Path(__file__).parent
OUT=ROOT/'task17';OUT.mkdir(exist_ok=True)
STAGE=Path.home()/'.cache/anofox-text-match-v3/task17';STAGE.mkdir(exist_ok=True)
def dump(p,v):p.write_text(json.dumps(v,indent=2,allow_nan=False)+'\n')
def load(p):return json.loads(p.read_text())
def embed(texts,path):
    if path.exists():
        d=np.load(path);assert list(d['texts'])==texts;return d['vectors']
    import torch
    from transformers import AutoTokenizer,AutoModel
    torch.set_num_threads(8)
    modelpath=Path.home()/'Projects/datazoo/anofox-tabular-text-spike/spike/text/round4/models/granite'
    tok=AutoTokenizer.from_pretrained(modelpath,local_files_only=True)
    model=AutoModel.from_pretrained(modelpath,local_files_only=True,dtype=torch.float32,attn_implementation='eager').eval()
    chunks=[]
    with torch.inference_mode():
        for start in range(0,len(texts),32):
            inp=tok(texts[start:start+32],padding=True,truncation=True,max_length=512,return_tensors='pt')
            chunks.append(torch.nn.functional.normalize(model(**inp).last_hidden_state[:,0],p=2,dim=1).numpy())
            if start%320==0:print('encoded',start,'/',len(texts),flush=True)
    v=np.concatenate(chunks);np.savez(path,texts=texts,vectors=v);return v

def main():
    rows=load(STAGE.parent/'task16/materials.json');protocol=load(ROOT/'protocol17.json')
    texts=sorted({product_phrase(r[k]) for r in rows for k in ('a','b')}|{h for r in rows for k in ('a','b') if (h:=head(r[k],r['cohort'])['head'])}|{p for ps in PROTOTYPES.values() for p in ps})
    vecs=embed(texts,STAGE/'vectors.npz');vec=dict(zip(texts,vecs));kinds=list(PROTOTYPES)
    prototypes=np.array([np.mean([vec[p] for p in PROTOTYPES[k]],axis=0) for k in kinds]);prototypes/=np.linalg.norm(prototypes,axis=1)[:,None]
    def evidence(a,b,language,vec):
        hs=[head(x,language)['head'] for x in (a,b)];ps=[]
        for x in (a,b):
            scores=prototypes@vec[product_phrase(x)];ix=np.argsort(scores);ps.append(dict(kind=kinds[ix[-1]],margin=float(scores[ix[-1]]-scores[ix[-2]])))
        return dict(heads=hs,head_available=all(hs),head_similarity=float(vec[hs[0]]@vec[hs[1]]) if all(hs) else 0.,prototypes=ps,prototype_mismatch=ps[0]['kind']!=ps[1]['kind'],prototype_margin=min(p['margin'] for p in ps))
    ev=[evidence(r['a'],r['b'],r['cohort'],vec) for r in rows];dump(STAGE/'evidence.json',ev)
    base=np.array([0 if r['conflicts'] else .6*r['features']['C']+.1*r['features']['JW']+.3*r['features']['ME'] for r in rows]);y=np.array([r['label'] for r in rows]);dev=[i for i,r in enumerate(rows) if r['partition']=='dev'];rr=[rows[i] for i in dev];plans=folds(rr)
    print('difficulties',sorted({r['difficulty'] for r in rr}),flush=True)
    hard=lambda r: 'bom' in r['difficulty'].lower() or 'spare' in r['difficulty'].lower()
    configs=[]
    for method in ('A','B','C_and','C_or_high'):
        for t,m,cap in itertools.product(protocol['head_thresholds'] if method!='B' else [0],protocol['prototype_margins'] if method!='A' else [1],protocol['caps']):configs.append(dict(method=method,head_threshold=t,margin=m,cap=cap))
    candidates=[]
    for cfg in configs:
        score=np.array([min(b,cfg['cap']) if conflict(e,cfg) else b for e,b in zip(ev,base)]);drop=base-score
        admitted=True
        for co in ('EN','DE'):
            ix=np.array([i for i in dev if rows[i]['cohort']==co]);pos=ix[y[ix]==1]
            admitted &= (np.mean(drop[pos]>1e-10)<=.01+1e-12 and drop[pos].mean()<=.005+1e-12 and auc(y[ix],score[ix])>=auc(y[ix],base[ix])-.001-1e-12)
            for d in {rows[i]['difficulty'] for i in pos}:
                sub=[i for i in pos if rows[i]['difficulty']==d];admitted &= np.mean(drop[sub]>1e-10)<=.025+1e-12
        rv=[]
        for plan in plans:
            vals=[]
            for fold in range(3):
                for co in ('EN','DE'):
                    for d in sorted({r['difficulty'] for r in rr if hard(r)}):
                        ix=[i for i in dev if rows[i]['cohort']==co and rows[i]['difficulty']==d and plan[rows[i]['cluster']]==fold]
                        if ix:vals.append(float(drop[ix].mean()))
            rv.append(float(np.mean(vals)))
        candidates.append(dict(config=cfg,admitted=bool(admitted),mean=float(np.mean(rv)),se=se(rv),repeats=rv))
    def simple(c):
        q=c['config'];return (['B','A','C_and','C_or_high'].index(q['method']),-q['cap'],q['head_threshold'],-q['margin'])
    def choose(cs):
        cs=[c for c in cs if c['admitted'] and c['mean']>0]
        if not cs:return None
        best=max(cs,key=lambda c:c['mean']);return min([c for c in cs if c['mean']>=best['mean']-best['se']-1e-12],key=simple)
    selected={m:choose([c for c in candidates if c['config']['method']==m]) for m in ('A','B','C_and','C_or_high')};winner=choose(candidates)
    freeze=dict(protocol=protocol,selected=selected,winner=winner,source_hashes={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in (ROOT/'kind17.py',ROOT/'run17.py',ROOT/'protocol17.json',ROOT/'probes17.json')})
    dump(OUT/'selection-freeze.json',freeze);dump(OUT/'grid.json',candidates)
    print('FROZEN',selected,flush=True)
    result=dict(scope='development descriptive results; not a new exam',selection=freeze,methods={})
    allscores={'base':base}
    for m,c in selected.items():
        cfg=c['config'] if c else dict(method='none');allscores[m]=np.array([min(b,cfg['cap']) if conflict(e,cfg) else b for e,b in zip(ev,base)])
    for m,v in allscores.items():
        report=dict(cohorts={},hard_negatives={},positives={})
        for co in ('EN','DE'):
            ix=[i for i in dev if rows[i]['cohort']==co];rs=[rows[i] for i in ix];report['cohorts'][co]=interval(rs,v[ix],base[ix])
            for d in sorted({rows[i]['difficulty'] for i in ix}):
                sub=[i for i in ix if rows[i]['difficulty']==d];rs=[rows[i] for i in sub]
                stats=mean_ci(rs,v[sub]);stats['drop']=mean_ci(rs,base[sub]-v[sub]);stats['capped']=int(np.sum(v[sub]<base[sub]-1e-10))
                if rs[0]['label']:report['positives'][co+'/'+d]=stats
                else:
                    union=[i for i in ix if rows[i]['label'] or rows[i]['difficulty']==d];stats['auc']=interval([rows[i] for i in union],v[union],base[union]);report['hard_negatives'][co+'/'+d]=stats
        ix=[i for i,r in enumerate(rows) if r['partition']=='diagnostic'];report['cross_language_report_only']=dict(score=mean_ci([rows[i] for i in ix],v[ix]),drop=mean_ci([rows[i] for i in ix],base[ix]-v[ix]),auc=None,reason='positive-only cohort')
        result['methods'][m]=report;dump(OUT/'results.json',result)
    # Fifteen examples: hard extremes then positive failures/perturbations, no concealment.
    chosen=[]
    for co in ('DE','EN'):
        for d in sorted({r['difficulty'] for r in rr if hard(r)}):
            ix=[i for i in dev if rows[i]['cohort']==co and rows[i]['difficulty']==d];chosen.append(max(ix,key=lambda i:base[i]))
    for m,v in allscores.items():
        ix=[i for i in dev if y[i] and i not in chosen];chosen.append(max(ix,key=lambda i:base[i]-v[i]))
    for d in sorted({r['difficulty'] for r in rr if r['label']}):
        ix=[i for i in dev if rows[i]['difficulty']==d and i not in chosen]
        if ix and len(chosen)<15:chosen.append(ix[0])
    result['examples']=[dict(id=rows[i]['id'],a=rows[i]['a'],b=rows[i]['b'],label=rows[i]['label'],difficulty=rows[i]['difficulty'],evidence=ev[i],scores={m:float(v[i]) for m,v in allscores.items()}) for i in chosen[:15]]
    dump(OUT/'results.json',result)
    # Probes are not encoded until the selection artifact above exists.
    probes=load(ROOT/'probes17.json');pt=sorted({product_phrase(p[k]) for p in probes for k in ('a','b')}|{h for p in probes for k in ('a','b') if (h:=head(p[k],'DE')['head'])})
    pv=dict(zip(pt,embed(pt,STAGE/'probe-vectors.npz')));probe_result=[]
    for p in probes:
        e=evidence(p['a'],p['b'],'DE',pv);probe_result.append(dict(**p,evidence=e,conflicts={m:conflict(e,c['config']) if c else False for m,c in selected.items()}))
    dump(OUT/'probes.json',dict(selection_sha256=hashlib.sha256((OUT/'selection-freeze.json').read_bytes()).hexdigest(),scope='self-authored withheld synthetic diagnostics, not independent blind evidence',rows=probe_result))
    print('COMPLETE',flush=True)
if __name__=='__main__':main()
