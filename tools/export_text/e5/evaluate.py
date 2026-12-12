"""Split-isolated retrieval/AUC gates; held-out inference is guarded against reruns."""
import argparse
import csv
import json
import math
import os
import subprocess
import sys
from pathlib import Path
import numpy as np
from e5_common import ROOT, sha, write
DATA=ROOT/'test/data/text'
BACKENDS=('hf','f32','q8')

def rows(name,split=None):
    with (DATA/(name+'.csv')).open() as f:
        return [r for r in csv.DictReader(f) if split is None or r['split']==split]

def prepare(split):
    records=[]
    def add(key,text,kind='passage'):
        records.append(dict(record_id=key,text=text,kind=kind))
    catalogue=rows('materials_catalogue')
    for r in catalogue:
        add('cat:'+r['material_no'],' | '.join(r[k] for k in ('canonical_en','canonical_de') if r[k]))
    materials=rows('materials_messy',split)
    for r in materials: add('mat:'+r['record_id'],r['description'],'query')
    vendors=rows('vendors',split)
    for r in vendors:
        add('vendor:'+r['record_id'],' | '.join(r[k] for k in ('name','street','house_no','postal_code','city') if r[k]))
    pairs=rows('gleif_de_pairs',split)
    for r in pairs:
        for side in ('legal_name','variant_name'): add(r['pair_id']+':'+side,r[side])
    return dict(records=records),dict(catalogue=catalogue,materials=materials,vendors=vendors,pairs=pairs)

def auc(positive,negative):
    if not positive or not negative: return None
    a=np.asarray(positive)[:,None];b=np.asarray(negative)[None,:]
    return float(((a>b)+.5*(a==b)).mean())

def retrieval(ranks):
    return dict(n=len(ranks),recall_at_1=float(np.mean(np.asarray(ranks)<=1)),recall_at_10=float(np.mean(np.asarray(ranks)<=10))) if ranks else dict(n=0)

def score(predictions,truth):
    vectors={r['record_id']:np.asarray(r['normalized'],dtype=np.float64) for r in predictions['records']}
    expected = ({'cat:'+r['material_no'] for r in truth['catalogue']} |
                {'mat:'+r['record_id'] for r in truth['materials']} |
                {'vendor:'+r['record_id'] for r in truth['vendors']} |
                {r['pair_id']+':'+side for r in truth['pairs'] for side in ('legal_name','variant_name')})
    if len(predictions['records']) != len(vectors) or set(vectors) != expected:
        raise ValueError('prediction coverage mismatch or duplicate IDs')
    for key,v in vectors.items():
        if v.shape!=(384,) or not np.isfinite(v).all() or abs(np.linalg.norm(v)-1)>1e-5:
            raise ValueError('invalid normalized vector '+key)
    catalogue=sorted(truth['catalogue'],key=lambda r:r['material_no'])
    cat=np.asarray([vectors['cat:'+r['material_no']] for r in catalogue])
    ids=[r['material_no'] for r in catalogue]
    strata={k:[] for k in ('all','EN','DE','cross_language','DE_to_EN','EN_to_DE')}
    excluded=0
    for r in truth['materials']:
        if not r['material_no']: excluded+=1;continue
        ranked=np.argsort(-(cat@vectors['mat:'+r['record_id']]),kind='stable')
        rank=int(np.where(ranked==ids.index(r['material_no']))[0][0])+1
        keys=['all',r['language']]
        if r['cross_language']=='true': keys+=['cross_language',r['language']+'_to_'+('DE' if r['language']=='EN' else 'EN')]
        for key in keys: strata[key].append(rank)
    materials={k:retrieval(v) for k,v in strata.items()}
    materials['excluded_no_match']=excluded
    entities={r['record_id']:r['entity_id'] for r in rows('vendors_truth')}
    vendors=sorted(truth['vendors'],key=lambda r:r['record_id'])
    vv=np.asarray([vectors['vendor:'+r['record_id']] for r in vendors]);sim=vv@vv.T
    strata={k:[] for k in ('all','EN','DE','other')}
    for i,r in enumerate(vendors):
        candidates=[j for j,s in enumerate(vendors) if j!=i and s['country']==r['country']]
        relevant={j for j in candidates if entities[vendors[j]['record_id']]==entities[r['record_id']]}
        if not relevant: continue
        ranked=sorted(candidates,key=lambda j:(-sim[i,j],vendors[j]['record_id']))
        rank=min(ranked.index(j)+1 for j in relevant)
        language='DE' if r['country'] in ('DE','AT','CH') else 'EN' if r['country'] in ('GB','US') else 'other'
        strata['all'].append(rank);strata[language].append(rank)
    vendor={k:retrieval(v) for k,v in strata.items()}
    neg=[];pos=[];renames=[];aliases=[]
    for r in truth['pairs']:
        value=float(vectors[r['pair_id']+':legal_name']@vectors[r['pair_id']+':variant_name'])
        if r['is_match']=='true':
            pos.append(value);(renames if r['is_rename']=='true' else aliases).append(value)
        else: neg.append(value)
    gleif={k:dict(positive=len(values),negative=len(neg),auc=auc(values,neg)) for k,values in [('all',pos),('rename',renames),('other_alias',aliases)]}
    return dict(materials=materials,vendors=vendor,gleif=gleif,records=len(vectors),minimum_cosine=predictions.get('minimum_cosine',1.0))

def metric_values(metrics):
    out={}
    for task in ('materials','vendors','gleif'):
        for cohort,values in metrics[task].items():
            if not isinstance(values,dict): continue
            for name in ('recall_at_1','recall_at_10','auc'):
                if values.get(name) is not None: out[f'{task}.{cohort}.{name}']=values[name]
    return out

def freeze(validation,gates):
    if gates.exists() and 'text_embed' in json.loads(gates.read_text()):
        raise ValueError('text_embed gates already frozen')
    # Declared before validation inference: max 0.02 absolute degradation from validation HF,
    # rounded down to whole percentage points. All measured cohorts get an absolute floor.
    floors={k:max(0,math.floor((v-.02)*100+1e-8)/100) for k,v in metric_values(validation['hf']).items()}
    value=json.loads(gates.read_text()) if gates.exists() else {}
    value['text_embed']=dict(protocol_version=1,derivation='floor(100*(validation_HF_metric - 0.02))/100, lower bound 0; all nonempty cohorts',
        floors=floors,fp32_cosine_min=.999,q8_cosine_min=.995,q8_recall_at_10_max_drop=.005,
        q6_status='unsupported width 384; q8 vocabulary-only fallback',validation_sha256=sha(validation_path(gates)),
        vendor_features=['name','street','house_no','postal_code','city'],vendor_block='country',vendor_recall='any other record with same entity; duplicate-bearing queries only',
        catalogue='one row per key; canonical_en | canonical_de, NULL parts skipped',no_match='excluded from retrieval denominator; no acceptance threshold in phase 1',
        gleif='passage both sides; all negatives reused for rename/other_alias strata; language und',
        data_sha256={p.name:sha(p) for p in DATA.glob('*.csv') if p.stem in ('materials_catalogue','materials_messy','vendors','vendors_truth','gleif_de_pairs')})
    write(gates,value)

def validation_path(gates): return gates.parent/'embed-validation.json'

def verdict(metrics,gates):
    gate=gates['text_embed'];floors=gate['floors'];results={}
    baseline=metric_values(metrics['hf'])
    for backend,m in metrics.items():
        values=metric_values(m)
        failed={k:dict(actual=values[k],floor=v) for k,v in floors.items() if values.get(k,-1)+1e-12<v}
        if backend=='q8':
            for k,v in baseline.items():
                if k.endswith('recall_at_10') and values[k]+gate.get('q8_recall_at_10_max_drop',.005)+1e-12<v:
                    failed[k+'.fp32_drop']=dict(actual=values[k],floor=v-gate.get('q8_recall_at_10_max_drop',.005))
        threshold=gate.get('q8_cosine_min',.995) if backend=='q8' else gate.get('fp32_cosine_min',.999)
        if m['minimum_cosine']<threshold: failed['cosine']=dict(actual=m['minimum_cosine'],floor=threshold)
        results[backend]=dict(passed=not failed,failed=failed)
    return results

def run(args):
    stage=args.stage;stage.mkdir(parents=True,exist_ok=True)
    if args.split=='heldout':
        gates=json.loads(args.gates.read_text())
        if 'text_embed' not in gates: raise ValueError('text_embed gates are not frozen')
        for name,digest in gates['text_embed']['data_sha256'].items():
            if sha(DATA/name) != digest: raise ValueError('fixture changed since gate freeze: '+name)
        if sha(validation_path(args.gates)) != gates['text_embed']['validation_sha256']:
            raise ValueError('validation results changed since gate freeze')
        # Exclusive marker is written BEFORE any held-out oracle/model is loaded.
        marker=stage/'heldout-once.json'
        with marker.open('x') as out:
            json.dump(dict(gates_sha256=sha(args.gates),source_sha256=sha(Path(__file__)),artifacts_sha256=sha(args.assets/'manifest.json'),runner_sha256=sha(args.runner),tool_sha256={p.name:sha(p) for p in Path(__file__).parent.glob('*.py')}),out,sort_keys=True,indent=2)
    inputs,truth=prepare(args.split)
    feed=stage/(args.split+'-inputs.json');write(feed,inputs)
    oracle=stage/(args.split+'-hf.json')
    cmd=[sys.executable,str(Path(__file__).with_name('reference.py')),'--source',str(args.source),'--input',str(feed),'--output',str(oracle)]
    subprocess.run(cmd,check=True)
    metrics={'hf':score(json.loads(oracle.read_text()),truth)}
    for mode in ('f32','q8'):
        output=stage/(args.split+'-'+mode+'.json')
        env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1',ANOFOX_TEXT_EMBED_FIXTURES=str(args.assets),ANOFOX_TEXT_EMBED_GOLDENS=str(oracle),ANOFOX_TEXT_EMBED_MODE=mode,ANOFOX_TEXT_EMBED_OUTPUT=str(output))
        subprocess.run([str(args.runner),'[text-embed-evaluate]'],check=True,env=env)
        metrics[mode]=score(json.loads(output.read_text()),truth)
    write(args.output,metrics)
    if args.split=='heldout': write(args.output.with_name('embed-verdict.json'),verdict(metrics,gates))

def main():
    p=argparse.ArgumentParser();sub=p.add_subparsers(dest='command',required=True)
    f=sub.add_parser('freeze');f.add_argument('--gates',type=Path,required=True)
    r=sub.add_parser('run');r.add_argument('--split',choices=['validation','heldout'],required=True)
    for arg in ('source','assets','runner','stage','output','gates'):r.add_argument('--'+arg,type=Path,required=True)
    a=p.parse_args()
    if a.command=='freeze': freeze(json.loads(validation_path(a.gates).read_text()),a.gates)
    else:run(a)
if __name__=='__main__':main()
