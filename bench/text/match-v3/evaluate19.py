"""Development only. Fixed grid, duplicate-only alignment selection, family holdouts."""
import csv,json,hashlib,subprocess
from pathlib import Path
import numpy as np
import kind19 as k
from run17 import embed
P=Path(__file__).parent;O=P/'task19';S=Path.home()/'.cache/anofox-text-match-v3/task19';S.mkdir(parents=True,exist_ok=True)
D=Path(__import__('os').environ['MATCH_DATA'])
def read(n):return list(csv.DictReader((D/n).open()))
def dump(n,x):(O/n).write_text(json.dumps(x,indent=2,allow_nan=False)+'\n')
cases={r['pair_id']:r for r in read('product_kind_cases.csv')}
rows=[dict(cases[r['pair_id']],a=r['left_text'],b=r['right_text'],label=int(r['is_match']=='true')) for r in read('product_kind_pairs.csv')]
old=json.loads((S.parent/'task16/materials.json').read_text())
rows += [dict(a=r['a'],b=r['b'],label=r['label'],family_id='legacy',language=r['cohort'],cohort='legacy',template_id=r['difficulty'],pair_id=r['id']) for r in old]
ts=sorted({t for r in rows for text in (r['a'],r['b']) for t in k.tokens(text)}|{t for r in rows for side in k.residual(r['a'],r['b']) for t in side})
frames=['This item is '+t for t in ts];proto=['This item is a spare part or repair kit','This item is a plain complete product']
v=embed(ts+frames+proto,S/'vectors.npz');vv=dict(zip(ts,v));cos=v[:len(ts)]@v[:len(ts)].T;idx={t:i for i,t in enumerate(ts)}
# DuckDB 2.0.1 supplies classic similarity; no reimplementation.
(S/'tokens.json').write_text(json.dumps([{'t':t} for t in ts]))
q=f"SET threads=8; SELECT a.t a,b.t b,jaro_winkler_similarity(a.t,b.t) jw FROM read_json_auto('{S}/tokens.json') a CROSS JOIN read_json_auto('{S}/tokens.json') b WHERE jaro_winkler_similarity(a.t,b.t)>=.9;"
p=subprocess.run(['build/release/duckdb','-json','-c',q],capture_output=True,text=True,check=True)
jw={(x['a'],x['b']) for x in json.loads(p.stdout)}
def sim(a,b):
    if (a,b) in jw:return 1.
    return float(cos[idx[a],idx[b]]) if a in idx and b in idx else -1.
margin={t:float(v[len(ts)+i]@(v[-2]-v[-1])) for i,t in enumerate(ts)}
taus=[round(x,2) for x in np.arange(1.,-.01,-.05)];mus=[0.,.05,.1,.15,.2]
# Cached predictions contain no gold-dependent feature computation.
allres={};pred={}
for tau in taus:
    residuals=[k.residual(r['a'],r['b'],sim,tau) for r in rows];allres[tau]=np.array([bool(a or b) for a,b in residuals])
    for mu in mus:
        pred[tau,mu]=[k.decide(r['a'],r['b'],sim,tau,lambda t:margin.get(t,-1.),mu) for r in rows]
    print('grid',tau,flush=True)
def select(indices):
    positives=[i for i in indices if rows[i]['label']]
    eligible=[t for t in taus if np.mean(allres[t][positives])<=.01]
    if not eligible:return dict(tau=None,enabled=[],mu=None,reason='residual gate failed')
    tau=max(eligible);enabled=[];chosen_mu=None
    for mechanism in ('R-partof','R-role:closed-class','R-role:Granite'):
        options=[]
        for mu in mus:
            hit=np.array([any(x.startswith(mechanism) for x in r['rules']) for r in pred[tau,mu]])
            if not hit[positives].any():options.append((int(sum(hit[i] for i in indices if not rows[i]['label'])),mu))
        if options:
            gain,mu=max(options)
            if gain:enabled.append(mechanism);chosen_mu=mu if chosen_mu is None else max(chosen_mu,mu)
    return dict(tau=tau,mu=chosen_mu if chosen_mu is not None else .2,enabled=enabled,positive_residual=float(np.mean(allres[tau][positives])))
def hits(config,indices):
    if config['tau'] is None:return [False]*len(indices)
    return [any(any(rule.startswith(m) for m in config['enabled']) for rule in pred[config['tau'],config['mu']][i]['rules']) for i in indices]
families=sorted({r['family_id'] for r in rows if r['family_id']!='legacy'});folds=[]
for family in families:
    train=[i for i,r in enumerate(rows) if r['family_id']!=family];test=[i for i,r in enumerate(rows) if r['family_id']==family];cfg=select(train);hh=hits(cfg,test)
    folds.append(dict(family=family,parameters=cfg,n=len(test),templates=len({rows[i]['template_id'] for i in test}),positive_caps=sum(h and rows[i]['label'] for h,i in zip(hh,test)),negative_hits=sum(h and not rows[i]['label'] for h,i in zip(hh,test))))
config=select(list(range(len(rows))));hh=hits(config,list(range(len(rows))))
# Any leave-family-out positive damage rejects the corresponding combined candidate.
if any(f['positive_caps'] for f in folds):config['enabled']=[];config['reason']='family-held-out positive damage; no rule admitted';hh=[False]*len(rows)
config.update(partof_cap=.25,role_cap=.6,status='frozen development candidate' if config['enabled'] else 'frozen abstaining baseline; no mechanism admitted',model_revision='a9cb5338491faf32b73dd17b714a31821c021bbf',source_sha256=hashlib.sha256((P/'kind19.py').read_bytes()).hexdigest())
dump('frozen-parameters.json',config)
summary=[]
for lang,cohort in sorted({(r['language'],r['cohort']) for r in rows}):
    ix=[i for i,r in enumerate(rows) if (r['language'],r['cohort'])==(lang,cohort)]
    summary.append(dict(language=lang,cohort=cohort,n=len(ix),templates=len({rows[i]['template_id'] for i in ix}),positives=sum(rows[i]['label'] for i in ix),positive_caps=sum(hh[i] and rows[i]['label'] for i in ix),negative_hits=sum(hh[i] and not rows[i]['label'] for i in ix)))
dump('evaluation.json',dict(parameters=config,parameter_sha256=hashlib.sha256((O/'frozen-parameters.json').read_bytes()).hexdigest(),folds=folds,summary=summary,alignment_grid=[dict(tau=t,positive_residual=float(np.mean(allres[t][[i for i,r in enumerate(rows) if r['label']]]))) for t in taus],input_hashes={n:hashlib.sha256((D/n).read_bytes()).hexdigest() for n in ('product_kind_pairs.csv','product_kind_cases.csv')}))
dump('examples.json',[dict(**r,evidence=pred[config['tau'] or 1.,config.get('mu') or .2][i]) for i,r in enumerate(rows[:20])])
print(config,flush=True)
t=config['tau']
if t is not None:
    dump('mechanism-admission.json',[dict(mu=mu,mechanism=m,positive_fires=sum(rows[i]['label'] and any(x.startswith(m) for x in e['rules']) for i,e in enumerate(pred[t,mu])),negative_fires=sum(not rows[i]['label'] and any(x.startswith(m) for x in e['rules']) for i,e in enumerate(pred[t,mu]))) for mu in mus for m in ('R-partof','R-role:closed-class','R-role:Granite')])
dump('policy-examples.json',[r for r in rows if r['cohort']=='b' and any(x in (r['a']+' '+r['b']).lower() for x in ('replacement','ersatz','et '))][:12])
