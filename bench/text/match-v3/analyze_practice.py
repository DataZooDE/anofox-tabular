"""Task-15 development-only selection, nested record features and reports."""
import argparse,json,math,hashlib
from collections import Counter,defaultdict
from pathlib import Path
import numpy as np
from practice import module,load,dump
s=module('selection')

def interval(rows,score,reference=None):
    keys=sorted({r['cluster'] for r in rows});ki={k:i for i,k in enumerate(keys)}
    g=np.array([ki[r['cluster']] for r in rows]);y=np.array([r['label'] for r in rows]);p=np.flatnonzero(y);n=np.flatnonzero(1-y)
    out=dict(n=len(rows),positive=len(p),negative=len(n),clusters=len(keys))
    if not len(p) or not len(n):return dict(out,auc=None,ci95=None)
    w=np.random.default_rng(625814).multinomial(len(keys),np.ones(len(keys))/len(keys),10000).astype(float)
    den=(w@np.bincount(g[p],minlength=len(keys)))*(w@np.bincount(g[n],minlength=len(keys)));valid=den>0;w=w[valid];den=den[valid]
    def boot(a):
        win=(a[p,None]>a[n])+.5*(a[p,None]==a[n]);mat=np.zeros((len(keys),len(keys)))
        np.add.at(mat,(np.repeat(g[p],len(n)),np.tile(g[n],len(p))),win.ravel())
        return float(win.mean()),((w@mat)*w).sum(1)/den
    point,b=boot(np.asarray(score));out.update(auc=point,ci95=np.quantile(b,[.025,.975]).tolist(),valid_replicates=int(valid.sum()))
    if reference is not None:
        rp,rb=boot(np.asarray(reference));out.update(delta=point-rp,paired_ci95=np.quantile(b-rb,[.025,.975]).tolist())
    return out

def cv_summary(rows,scores,plans):
    cohorts=sorted({r['cohort'] for r in rows});y=np.array([r['label'] for r in rows]);out=[]
    for rep,plan in enumerate(plans):
        vals=[]
        for fold in range(3):
            for co in cohorts:
                ix=[i for i,r in enumerate(rows) if r['cohort']==co and plan[r['cluster']]==fold]
                a=scores[rep] if np.asarray(scores).ndim==2 else scores
                vals.append(s.auc(y[ix],np.asarray(a)[ix]))
        out.append(float(np.mean(vals)))
    mean=float(np.mean(out));se=s.se(out)
    return dict(mean_auc=mean,se=se,ci95_split=[max(0,mean-2.776445*se),min(1,mean+2.776445*se)],repeat_auc=out)

def weighted(features,weights):return sum(features[k]*v for k,v in weights.items())

def record_grid(total,counts,weights,labels):
    w=np.array(weights).T/20;num=total@w;den=counts@w
    fallback=np.where(np.asarray(labels)[:,None]==1,-2.,2.)
    return np.divide(num,den,out=np.broadcast_to(fallback,num.shape).copy(),where=den>0)

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--stage',type=Path,required=True);ap.add_argument('--output',type=Path,required=True);args=ap.parse_args()
    stage=args.stage;out=args.output;out.mkdir(exist_ok=True,parents=True)
    pairs=load(stage/'pairs.json');ff=load(stage/'features.json');features={int(k):v for k,v in ff['features'].items()};statuses={int(k):v for k,v in ff['statuses'].items()}
    names={'company_name':['C','JW','ME','D'],'person_name':['C','JW','ME','D'],'address':['C','A','JW']}
    rawrows={};matrices={};selected={};result={'scope':'development only; selected once on Lane E practice, not frozen or blind',
      'input_hashes':load(stage/'input-hashes.json'),'types':{},'status_shares':{},'hard_examples':[]}
    for kind,ns in names.items():
        rr=[r for r in pairs if r['kind']==kind and 'label' in r and r['partition']=='dev' and not (kind=='company_name' and r['label'] and r.get('link')=='no_visible_link')]
        rawrows[kind]=rr;rows=[]
        for r in rr:
            f=features[r['i']];mult=1-f.get('conflict',0) if kind=='address' else 1
            rows.append(dict(id=r['id'],partition='dev',cluster=r['cluster'],cohort=r['cohort'],label=r['label'],
                             hard_negative=not r['label'] and r['difficulty'] not in ('easy','cached_vendor'),features={n:f[n]*mult for n in ns}))
        matrices[kind]=rows
        file=out/(kind+'-selection.json')
        if file.exists():selection=load(file)
        else:
            print('select',kind,len(rows),flush=True);selection=s.select(rows,ns);selection['status']='development selected; pending owner freeze';dump(file,selection)
        selected[kind]=selection['selected']['weights'];plans=selection['fold_assignments']
        methods={n:np.array([features[r['i']][n] for r in rr]) for n in ('C','JW')}
        methods['mean']=(methods['C']+methods['JW'])/2;methods['max']=np.maximum(methods['C'],methods['JW'])
        methods['selected']=np.array([weighted(r['features'],selected[kind]) for r in rows])
        entry=dict(weights=selected[kind],cv={m:cv_summary(rows,v,plans) for m,v in methods.items()},cohorts={})
        for co in ['all']+sorted({r['cohort'] for r in rows}):
            ix=[i for i,r in enumerate(rows) if co=='all' or r['cohort']==co];rs=[rows[i] for i in ix]
            entry['cohorts'][co]={m:interval(rs,v[ix],methods['selected'][ix]) for m,v in methods.items()}
            if co=='vendor':
                bge=np.array([rr[i]['bge'] for i in ix]);entry['cohorts'][co]['historical_bge']=interval(rs,bge,methods['selected'][ix])
        if kind=='company_name':
            nr=[r for r in pairs if r['kind']==kind and r.get('cohort')=='gleif_visible' and (not r['label'] or r.get('link')=='no_visible_link')]
            entry['no_link_report_only']=interval(nr,np.array([weighted(features[r['i']],selected[kind]) for r in nr]))
        result['types'][kind]=entry
        result['status_shares'][kind]={co:dict(n=sum(co=='all' or r['cohort']==co for r in rr),counts=dict(Counter(statuses[r['i']] for r in rr if co=='all' or r['cohort']==co))) for co in ['all']+sorted({r['cohort'] for r in rr})}
        for difficulty in ('family_members','same_address_different_unit','same_name_different_person','sector_verwaltungs'):
            candidates=[(v,r) for v,r in zip(methods['selected'],rr) if r['difficulty']==difficulty and not r['label']]
            if candidates:
                value,r=max(candidates,key=lambda x:x[0]);result['hard_examples'].append(dict(kind=kind,id=r['id'],difficulty=difficulty,a=r['a'],b=r['b'],selected=float(value),components=features[r['i']]))
        dump(out/'task15-results.json',result)
    sentinel=next(r for r in pairs if r['id']=='synthetic:bank-bahn')
    result['hard_examples'].append(dict(kind='company_name',id=sentinel['id'],difficulty='synthetic diagnostic, excluded from selection',a=sentinel['a'],b=sentinel['b'],components=features[sentinel['i']],selected=weighted(features[sentinel['i']],selected['company_name'])))
    # Records: make strict validity/missingness explicit, never zero-impute missing fields.
    records=load(stage/'record-fields.json');valid=[];statusrecords=[]
    for rec in records:
        filled=[i for i in rec['fields'] if statuses[i]!='missing'];state='ok' if len(filled)>=2 else 'insufficient'
        if state=='ok':
            for invalid in ('invalid','ambiguous','unavailable','too_long'):
                if any(statuses[i]==invalid for i in filled):state=invalid;break
        statusrecords.append(dict(id=rec['pair']['pair_id'],cohort=rec['cohort'],label=int(rec['pair']['is_match']=='true'),status=state,
                                  compared=sum(statuses[i]=='ok' for i in filled),coverage=sum(statuses[i]=='ok' for i in filled)/7))
        if state=='ok':valid.append(rec)
    result['status_shares']['records']={co:dict(n=sum(co=='all' or r['cohort']==co for r in statusrecords),counts=dict(Counter(r['status'] for r in statusrecords if co=='all' or r['cohort']==co))) for co in ('all','EN','DE')}
    dump(stage/'record-statuses.json',statusrecords)
    rows=[dict(id=r['pair']['pair_id'],partition='dev',cluster=r['cluster'],cohort=r['cohort'],label=int(r['pair']['is_match']=='true'),features={n:0 for n in ('person','company','address','strict')}) for r in valid]
    plans=s.folds(rows);groups=['person','company','address','strict'];fold_features={};inner=[]
    def sums(person_weights,address_weights,method=None):
        total=np.zeros((len(valid),4));counts=np.zeros_like(total)
        for j,r in enumerate(valid):
            for i in r['fields']:
                if statuses[i]!='ok':continue
                kind=pairs[i]['kind'];f=features[i]
                if kind in names:
                    group={'person_name':0,'company_name':1,'address':2}[kind]
                    if method in ('C','JW'):score=f[method]
                    elif method=='mean':score=(f['C']+f['JW'])/2
                    elif method=='max':score=max(f['C'],f['JW'])
                    else:
                        ww=person_weights if kind=='person_name' else address_weights if kind=='address' else selected[kind]
                        score=weighted(f,ww)*(1-f.get('conflict',0) if kind=='address' else 1)
                else:group=3;score=f['strict']
                total[j,group]+=score;counts[j,group]+=1
        return total,counts
    # Cross-fit person/address weight selection inside each outer record fold.
    for rep,plan in enumerate(plans):
        for fold in range(3):
            p=stage/f'inner-{rep}-{fold}.json'
            if p.exists():fits=load(p)
            else:
                fits={};excluded={k for k,v in plan.items() if v==fold}
                for kind in ('person_name','address'):
                    train=[r for r in matrices[kind] if r['cluster'] not in excluded]
                    print('inner',rep,fold,kind,len(train),flush=True)
                    fit=s.select(train,names[kind]);fits[kind]=dict(weights=fit['selected']['weights'],training_clusters=sorted({r['cluster'] for r in train}))
                dump(p,fits)
            for fit in fits.values():assert all(plan.get(c)!=fold for c in fit['training_clusters'])
            fold_features[rep,fold]=sums(fits['person_name']['weights'],fits['address']['weights'])
            inner.append(dict(repeat=rep,fold=fold,weights={k:v['weights'] for k,v in fits.items()}))
    def factory(weights,rep,fold):
        total,counts=fold_features[rep,fold]
        # Reduced-support diagnostic candidates can abstain if all active fields
        # are missing. Every comparison involving such an abstention loses.
        return record_grid(total,counts,weights,[r['label'] for r in rows])
    print('record aggregate selection',len(rows),flush=True)
    recsel=s.select(rows,groups,prediction_factory=factory,positive_weights_only=True)
    if recsel['status']=='tooling rehearsal; not frozen weights':recsel['status']='development selected; pending owner freeze'
    dump(out/'record-selection.json',recsel);dump(out/'record-inner-selections.json',inner)
    rw=recsel['selected']['weights'];w=np.array([rw[n] for n in groups]);oof=np.zeros((5,len(rows)))
    for rep,plan in enumerate(plans):
        for fold in range(3):
            total,counts=fold_features[rep,fold];v=(total@w)/(counts@w)
            ix=[i for i,r in enumerate(rows) if plan[r['cluster']]==fold];oof[rep,ix]=v[ix]
    final_total,counts=sums(selected['person_name'],selected['address']);final=(final_total@w)/(counts@w)
    methods={'selected_crossfit':oof.mean(axis=0),'selected_final_fields':final}
    for m in ('C','JW','mean','max'):
        total,counts=sums(None,None,m);methods[m]=total.sum(axis=1)/counts.sum(axis=1)
    result['types']['records']=dict(weights=rw,selection_status=recsel['status'],
      cv={'selected':cv_summary(rows,oof,plans),**{m:cv_summary(rows,v,plans) for m,v in methods.items() if m in ('C','JW','mean','max')}},cohorts={})
    for co in ('all','EN','DE'):
        ix=[i for i,r in enumerate(rows) if co=='all' or r['cohort']==co];rs=[rows[i] for i in ix]
        result['types']['records']['cohorts'][co]={m:interval(rs,v[ix],methods['selected_crossfit'][ix]) for m,v in methods.items()}
    result['types']['records']['coverage_distribution']=dict(Counter(str(r['compared']) for r in statusrecords))
    result['types']['records']['missed_positives']=sum(r['label'] for r in statusrecords if r['status']!='ok')
    for difficulty in ('family_members','same_address_different_unit','lookalike_company'):
        ix=[i for i,r in enumerate(valid) if r['pair']['difficulty']==difficulty]
        if ix:
            i=max(ix,key=lambda i:final[i]);result['hard_examples'].append(dict(kind='records',id=rows[i]['id'],difficulty=difficulty,selected=float(final[i]),fields={pairs[k]['kind']:dict(a=pairs[k]['a'],b=pairs[k]['b'],status=statuses[k]) for k in valid[i]['fields']}))
    for group in result['status_shares'].values():
        for stats in group.values():stats['shares']={k:stats['counts'].get(k,0)/stats['n'] for k in ('ok','insufficient','ambiguous','invalid')}
    result['source_sha256']={name:hashlib.sha256((Path(__file__).parent/name).read_bytes()).hexdigest() for name in ('practice.py','analyze_practice.py','selection.py')}
    dump(out/'task15-results.json',result);print('analysis complete',flush=True)

if __name__=='__main__':main()
