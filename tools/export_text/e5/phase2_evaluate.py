"""Validation-only phase 2 metrics and separate e5-base floor freeze. No mixed-split reader."""
import argparse,json,math,os,subprocess
from pathlib import Path
import numpy as np
from e5_common import ROOT,sha,write
def auc(positive,negative):
    if not positive or not negative: return None
    a=np.asarray(positive)[:,None];b=np.asarray(negative)[None,:]
    return float(((a>b)+.5*(a==b)).mean())

def retrieval(ranks):
    return dict(n=len(ranks),recall_at_1=float(np.mean(np.asarray(ranks)<=1)),recall_at_10=float(np.mean(np.asarray(ranks)<=10)),recall_at_50=float(np.mean(np.asarray(ranks)<=50))) if ranks else dict(n=0)

def score(predictions,truth):
    vectors={r['record_id']:np.asarray(r['normalized'],dtype=np.float64) for r in predictions['records']}
    expected = ({'cat:'+r['material_no'] for r in truth['catalogue']} |
                {'mat:'+r['record_id'] for r in truth['materials']} |
                {'vendor:'+r['record_id'] for r in truth['vendors']} |
                {r['pair_id']+':'+side for r in truth['pairs'] for side in ('legal_name','variant_name')})
    if len(predictions['records']) != len(vectors) or set(vectors) != expected:
        raise ValueError('prediction coverage mismatch or duplicate IDs')
    for key,v in vectors.items():
        if v.shape not in ((384,),(768,)) or not np.isfinite(v).all() or abs(np.linalg.norm(v)-1)>1e-5:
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
    entities={r['record_id']:r['entity_id'] for r in truth['vendor_truth']}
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
            for name in ('recall_at_1','recall_at_10','recall_at_50','auc'):
                if values.get(name) is not None: out[f'{task}.{cohort}.{name}']=values[name]
    return out


def main():
 p=argparse.ArgumentParser();p.add_argument('--model',choices=['small','base'],required=True)
 for arg in ('reference','assets','runner','output','stage'):p.add_argument('--'+arg,type=Path,required=True)
 p.add_argument('--freeze',action='store_true');a=p.parse_args()
 oracle=json.loads(a.reference.read_text());truth=oracle['truth']
 for name in ('materials','vendors','pairs'):
  if any(r['split']!='validation' for r in truth[name]):raise ValueError('validation-only input required')
 metrics={'st':score(oracle,truth)}
 for mode in ('f32','q8'):
  dest=a.stage/(a.model+'-validation-'+mode+'.json')
  env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1',ANOFOX_TEXT_EMBED_FIXTURES=str(a.assets),ANOFOX_TEXT_EMBED_GOLDENS=str(a.reference),ANOFOX_TEXT_EMBED_MODEL='multilingual-e5-'+a.model,ANOFOX_TEXT_EMBED_MODE=mode,ANOFOX_TEXT_EMBED_OUTPUT=str(dest))
  subprocess.run([str(a.runner),'[embed-phase2-evaluate]'],check=True,env=env)
  metrics[mode]=score(json.loads(dest.read_text()),truth)
 write(a.output,dict(model='multilingual-e5-'+a.model,split='validation',reference_sha256=sha(a.reference),metrics=metrics))
 if a.freeze:
  if a.model!='base':raise ValueError('small floors are immutable')
  path=ROOT/'bench/text/gates.json';gates=json.loads(path.read_text())
  if 'text_embed_base' in gates:raise ValueError('base floors already frozen')
  gates['text_embed_base']=dict(model='multilingual-e5-base',revision=oracle['model_revision'],status='validation-frozen-in-working-tree; commit required before held-out',
   derivation='floor(100*(ggml_fp32_validation_metric - 0.02))/100, lower bound 0',floors={k:max(0,math.floor((v-.02)*100+1e-8)/100) for k,v in metric_values(metrics['f32']).items()},
   fp32_cosine_min=.999,batch_cosine_min=.99999,q8_cosine_min=.995,q8_recall_at_10_max_drop=.005,validation_sha256=sha(a.output))
  write(path,gates)
if __name__=='__main__':main()
