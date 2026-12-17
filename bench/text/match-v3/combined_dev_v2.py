"""Fixed-weight, five-repeat/three-fold combined development evaluation.
Cached HF components are reused; U1/U2 evidence is recomputed from pair text.
No labels enter the scorer. No floors or weights are selected by this script.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import numpy as np
from selection import auc, folds
from analyze_practice import cv_summary
from rules16 import attributes, attribute_conflicts, address_evidence, address_conflicts

HERE=Path(__file__).resolve().parent
WEIGHTS={'person_name':{'C':.7,'ME':.3},'company_name':{'C':.5,'JW':.1,'ME':.4},'address':{'C':1},'material_text':{'C':.6,'JW':.1,'ME':.3}}
def load(p): return json.loads(p.read_text())
def csvrows(p): return list(csv.DictReader(p.open()))
COMPANY = {}
def score(kind,a,b,f):
    if kind=="company_name" and COMPANY:return COMPANY[(a,b,f["C"])],[]
    conflicts=attribute_conflicts(attributes(a),attributes(b)) if kind=='material_text' else address_conflicts(address_evidence(a),address_evidence(b)) if kind=='address' else []
    return (0. if conflicts else sum(f[k]*w for k,w in WEIGHTS[kind].items())),conflicts

def build_rows(cache,data,exam):
    old=load(cache/'task15/pairs.json'); features=load(cache/'task15/features.json')['features']
    prior_meta={r['group']:r for r in load(cache/'task13/field-pair-scores.json')['rows'] if r['partition']=='dev' and r['task']=='vendors'}
    rows=[]
    sources=[r|{'features':features[str(r['i'])]} for r in old if r['kind'] in ('person_name','company_name') and r.get('partition')=='dev' and 'label' in r]
    sources+=load(cache/'task16/address.json')
    sources+=[r|{'kind':'material_text'} for r in load(cache/'task16/materials.json')]
    for r in sources:
        kind=r['kind']; value,conflicts=score(kind,r['a'],r['b'],r['features'])
        baseline=0. if r.get('conflicts') else sum(r['features'][k]*w for k,w in WEIGHTS[kind].items())
        vendor=r.get('cohort')=='vendor'
        language=prior_meta[r['id']]['language'] if vendor else r['cohort'] if r['cohort'] in ('EN','DE','EN-DE') else 'unknown'
        rows.append(dict(source='v3',id=r['id'],kind=kind,type='vendor' if vendor else kind,language=language,cohort=language,
                         label=r['label'],cluster=r['cluster'],score=value,baseline=baseline,conflicts=conflicts,
                         difficulty=r.get('difficulty',''),report_only=r.get('partition')!='dev' or (kind=='company_name' and r.get('link')=='no_visible_link')))
    cases={r['pair_id']:r for r in csvrows(data/'pair_cases.csv')}
    customer={r['record_id']:r['entity_id'] for r in csvrows(data/'customers_truth.csv')}
    vendor={r['record_id']:r['entity_id'] for r in csvrows(data/'vendors_truth.csv')}
    for name,kind in [('person','person_name'),('company','company_name'),('vendor','company_name'),('address','address'),('material','material_text')]:
        hf={r['pair_id']:r for r in csvrows(exam/f'hf_{name}.csv')}
        for r in csvrows(data/f'{name}_pairs.csv'):
            h=hf[r['pair_id']];assert h['status']=='ok';f=json.loads(h['result'])
            value,conflicts=score(kind,r['left_text'],r['right_text'],f)
            c=cases[r['pair_id']]; cluster=customer[r['left_id']] if name in ('person','address') else vendor[r['left_id']] if name=='vendor' else c['family_id'] if name=='material' else 'gleif:'+r['left_id']
            rows.append(dict(source='spent6',id=r['pair_id'],kind=kind,type='vendor' if name=='vendor' else kind,language=c['language'],cohort=c['language'],label=int(r['is_match']=='true'),cluster=cluster,score=value,baseline=float(h['score']),conflicts=conflicts,difficulty=r['difficulty'],family=c['family_id'],report_only=c['report_only']=='true'))
    return rows

def record_rows(cache,data,exam,v3):
    import phonenumbers as pn
    old=load(cache/'task15/pairs.json'); ff=load(cache/'task15/features.json')
    addr={r['id']:r for r in load(cache/'task16/address.json')}
    customers={r['record_id']:r for r in csvrows(v3/'customers.csv')}
    result=[]
    weights=[.5,.3,.1,.1,.1,.1,.1]
    for rec in load(cache/'task15/record-fields.json'):
        vals=[];before=[]
        for i in rec['fields']:
            r=old[i];kind=r['kind'];status=ff['statuses'][str(i)];f=ff['features'].get(str(i),{})
            w=.5 if kind=='person_name' else .3 if kind=='company_name' else .1
            if kind=='phone':
                values=[customers[rec['pair'][side]] for side in ['left_id','right_id']]
                if not all(v['phone'] for v in values):continue
                phones=[pn.parse(v['phone'],v['country']) for v in values]
                assert all(pn.is_valid_number(p) for p in phones)
                value=float(pn.format_number(phones[0],pn.PhoneNumberFormat.E164)==pn.format_number(phones[1],pn.PhoneNumberFormat.E164));baseline=value
            else:
                if status=='missing':continue
                assert status=='ok', (rec['pair']['pair_id'],kind,status)
                if kind=='address':
                    ar=addr[r['id']];value,_=score(kind,r['a'],r['b'],ar['features']);baseline=ar['features']['C']*(not ar['conflicts'])
                elif kind in WEIGHTS:value,unused=score(kind,r['a'],r['b'],f);baseline=value
                else:value=f['strict'];baseline=value
            vals.append((value,w));before.append((baseline,w))
        assert len(vals)>=2
        result.append(dict(source='v3',id=rec['pair']['pair_id'],kind='records',type='records',language=rec['cohort'],cohort=rec['cohort'],label=int(rec['pair']['is_match']=='true'),cluster=rec['cluster'],score=sum(v*w for v,w in vals)/sum(w for _,w in vals),baseline=sum(v*w for v,w in before)/sum(w for _,w in before),difficulty=rec['pair']['difficulty'],report_only=False))
    hf={r['pair_id']:r for r in csvrows(exam/'hf_records.csv')}
    addresses={r['pair_id']:r for r in csvrows(data/'address_pairs.csv')}
    cases={r['pair_id']:r for r in csvrows(data/'pair_cases.csv')}
    truth={r['record_id']:r['entity_id'] for r in csvrows(data/'customers_truth.csv')}
    customers={r['record_id']:r for r in csvrows(data/'customers.csv')}
    for pair in csvrows(data/'customer_pairs.csv'):
        h=hf[pair['pair_id']];assert h['status']=='ok'
        fields=json.loads(h['result'])['fields'];address=addresses[pair['pair_id'].replace('H6C','H6A',1)]
        fields[2]['score'],unused=score('address',address['left_text'],address['right_text'],fields[2]['result'])
        if COMPANY and fields[1]['status']=='ok':fields[1]['score']=COMPANY[(customers[pair['left_id']]['company'],customers[pair['right_id']]['company'],fields[1]['result']['C'])]
        vals=[(f['score'],w) for f,w in zip(fields,weights) if f['status']=='ok'];assert len(vals)>=2
        lang=cases[pair['pair_id']]['language']
        result.append(dict(source='spent6',id=pair['pair_id'],kind='records',type='records',language=lang,cohort=lang,label=int(pair['is_match']=='true'),cluster=truth[pair['left_id']],score=sum(v*w for v,w in vals)/sum(w for _,w in vals),baseline=float(h['score']),difficulty=pair['difficulty'],report_only=False))
    return result

def summarize(rows):
    if len({r['label'] for r in rows})<2:return dict(n=len(rows),auc=None,reason='single class')
    y=np.array([r['label'] for r in rows]);s=np.array([r['score'] for r in rows])
    out=dict(n=len(rows),positive=int(y.sum()),clusters=len({r['cluster'] for r in rows}),auc=auc(y,s),changed=sum(abs(r['score']-r['baseline'])>1e-12 for r in rows))
    try:
        plans=folds(rows)
        out['cv']=cv_summary(rows,s,plans)
        out['fold_sha256']=hashlib.sha256(json.dumps(plans,sort_keys=True).encode()).hexdigest()
    except ValueError as e:out['cv']={'unavailable':str(e)}
    return out

def main():
    p=argparse.ArgumentParser();p.add_argument('--data',type=Path,required=True);p.add_argument('--v3',type=Path,default=Path('/tmp/match-dev-parity-input'));p.add_argument('--cache',type=Path,default=Path.home()/'.cache/anofox-text-match-v3');p.add_argument('--exam',type=Path,default=Path.home()/'.cache/anofox-text-orch/exam6/scores');a=p.parse_args()
    from company_reference_batch import company_batch
    old=load(a.cache/'task15/pairs.json');ff=load(a.cache/'task15/features.json')['features']
    pairs=[(r['a'],r['b'],ff[str(r['i'])]['C']) for r in old if r['kind']=='company_name' and str(r['i']) in ff]
    for name in ['company','vendor']:
        hf={r['pair_id']:json.loads(r['result']) for r in csvrows(a.exam/f'hf_{name}.csv')}
        pairs += [(r['left_text'],r['right_text'],hf[r['pair_id']]['C']) for r in csvrows(a.data/f'{name}_pairs.csv')]
    customers={r['record_id']:r for r in csvrows(a.data/'customers.csv')}
    hf={r['pair_id']:json.loads(r['result']) for r in csvrows(a.exam/'hf_records.csv')}
    for r in csvrows(a.data/'customer_pairs.csv'):
        f=hf[r['pair_id']]['fields'][1]
        if f['status']=='ok':pairs.append((customers[r['left_id']]['company'],customers[r['right_id']]['company'],f['result']['C']))
    pairs=list(dict.fromkeys(pairs));COMPANY.update({k:v['score'] for k,v in zip(pairs,company_batch(pairs))})
    rows=build_rows(a.cache,a.data,a.exam)+record_rows(a.cache,a.data,a.exam,a.v3)
    report={'protocol':'fixed weights; five repeats x three cluster-grouped folds; seed 16214; no tuning; report-only populations retained in all-population rows','types':{},'legacy_feature_weights':WEIGHTS,'company_rule':{'cosine':.10,'core_monge_elkan':.85,'legal_jaccard':.05,'penalty':.10,'cap':.60}}
    for kind in sorted({r['type'] for r in rows}):
        rr=[r for r in rows if r['type']==kind];report['types'][kind]={}
        for lang in ['all']+sorted({r['language'] for r in rr}):
            subset=[r for r in rr if lang=='all' or r['language']==lang]
            report['types'][kind][lang]=summarize(subset)
            report['types'][kind][lang]['declared_eligible']=summarize([r for r in subset if not r['report_only']])
    vendors=[r for r in rows if r['type']=='vendor' and (r['label'] or 'similar_root' in r['difficulty'] or 'similar_root' in r.get('family',''))]
    report['vendor_similar_root']={lang:summarize([r for r in vendors if lang=='all' or r['language']==lang]) for lang in ['all','EN','DE']}
    report['intentional_changes']={src:{kind:sum(r['source']==src and r['type']==kind and abs(r['score']-r['baseline'])>1e-12 for r in rows) for kind in report['types']} for src in ['v3','spent6']}
    report['status']='Reference analysis; consult separate SQL parity reports'
    proposed=[r for r in rows if not r['report_only'] and not (r['type']=='person_name' and r['difficulty']=='same_name_different_person') and not (r['type']=='company_name' and r['difficulty']=='PREVIOUS_LEGAL_NAME')]
    report['proposed_eligible']={kind:{lang:summarize([r for r in proposed if r['type']==kind and (lang=='all' or r['language']==lang)]) for lang in ['all']+sorted({r['language'] for r in proposed if r['type']==kind})} for kind in report['types']}
    report['source_hashes']={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in list(a.data.glob('*.csv'))+list(a.exam.glob('hf_*.csv'))+[a.v3/'customers.csv',a.cache/'task15/pairs.json',a.cache/'task15/features.json',a.cache/'task15/record-fields.json',a.cache/'task16/address.json',a.cache/'task16/materials.json',a.cache/'task13/field-pair-scores.json']}
    report['rule_sha256']=hashlib.sha256((HERE/'rules16.py').read_bytes()).hexdigest()
    (HERE/'combined-dev-v2.json').write_text(json.dumps(report,indent=2)+'\n')
    lines=['# Combined development v2', '',report['protocol'],'','| Type | Language | N | Whole-file AUC | CV mean AUC |','|---|---|---:|---:|---:|']
    for kind,langs in report['types'].items():
        for lang,r in langs.items():lines.append(f"| {kind} | {lang} | {r['n']} | {r.get('auc')} | {r.get('cv',{}).get('mean_auc')} |")
    lines+=['','## Vendor similar_root (all positives plus matching negative slice)','', '```json',json.dumps(report['vendor_similar_root'],indent=2),'```','', 'Record aggregation and proposed report-only eligibility comparisons are included in combined-dev-v2.json. Floors are unchanged.']
    (HERE/'combined-dev-v2.md').write_text('\n'.join(lines)+'\n')
    print(json.dumps(report['intentional_changes'],indent=2))
if __name__=='__main__':main()
