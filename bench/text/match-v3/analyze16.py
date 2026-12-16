"""Task-16 constrained selection and paired development diagnostics."""
import argparse,json,hashlib
from pathlib import Path
from collections import Counter,defaultdict
import numpy as np
from practice import load,dump,module
from select16 import constrained
from analyze_practice import interval,weighted,cv_summary
s=module('selection')

def mean_ci(rows,values):
    keys=sorted({r['cluster'] for r in rows});ki={k:i for i,k in enumerate(keys)}
    g=np.array([ki[r['cluster']] for r in rows]);v=np.array(values);counts=np.bincount(g,minlength=len(keys));total=np.bincount(g,weights=v,minlength=len(keys))
    draws=np.random.default_rng(625814).integers(0,len(keys),(10000,len(keys)))
    boot=total[draws].sum(1)/counts[draws].sum(1)
    return dict(n=len(rows),clusters=len(keys),mean=float(v.mean()),ci95=np.quantile(boot,[.025,.975]).tolist(),
                minimum=float(v.min()),maximum=float(v.max()),median=float(np.median(v)))

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--stage',type=Path,required=True);ap.add_argument('--output',type=Path,required=True);a=ap.parse_args()
    out=a.output;out.mkdir(exist_ok=True,parents=True);old=out.parent/'task15';stageold=a.stage.parent/'task15'
    oldpairs=load(stageold/'pairs.json');oldfeatures=load(stageold/'features.json');address=load(a.stage/'address.json');materials=load(a.stage/'materials.json')
    result=dict(scope='development only, task16 owner constraint; no frozen floor',input_hashes=load(a.stage/'input-hashes.json'),types={})
    datasets={};selections={};names={'company_name':['C','JW','ME','D'],'person_name':['C','JW','ME','D'],'address':['C','A','JW'],'material_text':['C','JW','ME','N']}
    for kind in names:
        if kind in ('company_name','person_name'):
            rr=[dict(r,features=oldfeatures['features'][str(r['i'])]) for r in oldpairs if r['kind']==kind and 'label' in r and r['partition']=='dev' and not (kind=='company_name' and r['label'] and r.get('link')=='no_visible_link')]
            base=load(old/(kind+'-selection.json'))
        else:
            rr=address if kind=='address' else [r for r in materials if r['partition']=='dev']
            path=out/(kind+'-grid.json')
            rows=[dict(id=r['id'],partition='dev',cluster=r['cluster'],cohort=r['cohort'],label=r['label'],
                       features={n:r['features'][n]*(1-int(bool(r.get('conflicts',[])))) for n in names[kind]}) for r in rr]
            if path.exists():base=load(path)
            else:
                print('CV',kind,len(rows),flush=True);base=s.select(rows,names[kind]);dump(path,base)
        chosen=constrained(base['grid']);dump(out/(kind+'-constraint.json'),chosen);selections[kind]=chosen;datasets[kind]=rr
        def score(r,w):return weighted(r['features'],w)*(1-int(bool(r.get('conflicts',[]))))
        weights=chosen['selected']['weights'];free=chosen['unconstrained']['best']['weights']
        methods={n:np.array([r['features'][n] for r in rr]) for n in ('C','JW')}
        methods['mean']=(methods['C']+methods['JW'])/2;methods['max']=np.maximum(methods['C'],methods['JW'])
        methods['selected']=np.array([score(r,weights) for r in rr]);methods['unconstrained_best']=np.array([score(r,free) for r in rr])
        if kind in ('address','material_text'):methods['C_with_conflict_rule']=methods['C']*np.array([1-int(bool(r.get('conflicts'))) for r in rr])
        entry=dict(weights=weights,minimum_c=chosen['minimum_c'],cost=chosen['cost_vs_unconstrained_best'],
                   cv={m:cv_summary(rr,v,base['fold_assignments']) for m,v in methods.items()},cohorts={})
        for co in ['all']+sorted({r['cohort'] for r in rr}):
            ix=[i for i,r in enumerate(rr) if co=='all' or r['cohort']==co];rows=[rr[i] for i in ix]
            entry['cohorts'][co]={m:interval(rows,v[ix],methods['selected'][ix]) for m,v in methods.items()}
        if kind=='address':
            entry['false_conflicts']=dict(Counter(r['cohort'] for r in rr if r['label'] and r['conflicts']))
            entry['true_apartment_conflicts']=dict(n=sum(r['difficulty']=='same_address_different_unit' for r in rr),
              zero=int(sum(r['difficulty']=='same_address_different_unit' and methods['selected'][i]==0 for i,r in enumerate(rr))))
            entry['missing_unit_positive']=sum(r['label'] and (not r['evidence_a'].get('unit') or not r['evidence_b'].get('unit')) for r in rr)
        if kind=='material_text':
            entry['hard_negatives']={};entry['positive_perturbations']={}
            for co in ('EN','DE'):
                for difficulty in sorted({r['difficulty'] for r in rr}):
                    ix=[i for i,r in enumerate(rr) if r['cohort']==co and r['difficulty']==difficulty]
                    if not ix:continue
                    rs=[rr[i] for i in ix];vals=methods['selected'][ix]
                    summary=mean_ci(rs,vals);summary.update(zero=int((vals==0).sum()),above_05=int((vals>.5).sum()),above_09=int((vals>.9).sum()),
                       C_mean=float(methods['C'][ix].mean()),JW_mean=float(methods['JW'][ix].mean()))
                    entry['positive_perturbations' if rs[0]['label'] else 'hard_negatives'][co+'/'+difficulty]=summary
            cross=[r for r in materials if r['partition']=='diagnostic'];v=[score(r,weights) for r in cross]
            entry['cross_language_report_only']=dict(**mean_ci(cross,v),positive=len(cross),negative=0,auc=None,above_05=sum(x>.5 for x in v),above_09=sum(x>.9 for x in v))
            entry['conflict_examples']=[dict(id=r['id'],a=r['a'],b=r['b'],conflicts=r['conflicts']) for r in rr if r['conflicts']][:8]
            entry['hard_examples']={}
            for key in entry['hard_negatives']:
                co,diff=key.split('/');ix=[i for i,r in enumerate(rr) if r['cohort']==co and r['difficulty']==diff]
                i=max(ix,key=lambda i:methods['selected'][i]);r=rr[i]
                entry['hard_examples'][key]=dict(id=r['id'],a=r['a'],b=r['b'],score=float(methods['selected'][i]),features=r['features'],conflicts=r['conflicts'])
        result['types'][kind]=entry;dump(out/'task16-results.json',result)
    # Apply unchanged task-15 aggregation to the newly selected fuzzy field rules.
    records=load(stageold/'record-fields.json');statuses=oldfeatures['statuses'];addr={r['id']:r for r in address};rw={'person_name':.5,'company_name':.3,'address':.1,'strict':.1}
    scored=[];scores=[];status_counts=Counter();missed=Counter()
    for rec in records:
        filled=[i for i in rec['fields'] if statuses[str(i)]!='missing'];state='ok' if len(filled)>=2 else 'insufficient'
        if state=='ok' and any(statuses[str(i)]!='ok' for i in filled):state='invalid'
        status_counts[state]+=1
        if state!='ok':
            if rec['pair']['is_match']=='true':missed[rec['cohort']]+=1
            continue
        num=den=0.
        for i in filled:
            pair=oldpairs[i];kind=pair['kind'];fs=oldfeatures['features'][str(i)]
            if kind in names:
                if kind=='address':r=addr[pair['id']];fs=r['features'];veto=bool(r['conflicts'])
                else:veto=False
                value=weighted(fs,selections[kind]['selected']['weights'])*(1-int(veto));w=rw[kind]
            else:value=fs['strict'];w=rw['strict']
            num+=w*value;den+=w
        scored.append(dict(id=rec['pair']['pair_id'],cluster=rec['cluster'],cohort=rec['cohort'],label=int(rec['pair']['is_match']=='true')));scores.append(num/den)
    result['record_application']=dict(weights='task15 aggregate constants unchanged; new fuzzy weights; descriptive, not new nested CV',statuses=dict(status_counts),missed_positives=dict(missed),cohorts={})
    for co in ('all','EN','DE'):
        ix=[i for i,r in enumerate(scored) if co=='all' or r['cohort']==co]
        result['record_application']['cohorts'][co]=interval([scored[i] for i in ix],np.array(scores)[ix])
    # Shared #165 directional mapping diagnostic: never an input to selection.
    mapping=load(a.stage/'mapping.json');result['mapping_diagnostic']={}
    for co in sorted({r['cohort'] for r in mapping}):
        rr=[r for r in mapping if r['cohort']==co]
        result['mapping_diagnostic'][co]={k:mean_ci(rr,[r[k] for r in rr]) for k in ('cosine_top1','top1','cosine_recall50')}
    result['source_hashes']={name:hashlib.sha256((Path(__file__).parent/name).read_bytes()).hexdigest() for name in ('rules16.py','select16.py','practice16.py','analyze16.py')}
    dump(out/'task16-results.json',result);print('task16 analysis complete',flush=True)

if __name__=='__main__':main()
