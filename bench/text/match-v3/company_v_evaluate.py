"""Research candidate only; nested CV acceptance gate, no product changes."""
import json,sys,importlib.util,subprocess,tempfile,hashlib
from pathlib import Path
import numpy as np
from scipy.stats import rankdata
from selection import folds,grid
ROOT=Path(__file__).resolve().parents[3];HERE=Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('frozen',ROOT/'tools/export_text/granite/scoring_rules.py');legal=importlib.util.module_from_spec(spec);sys.modules['frozen']=legal;spec.loader.exec_module(legal)
C=Path.home()/'.cache/anofox-text-match-v3';E=Path.home()/'.cache/anofox-text-orch/exam6/scores'
import csv
rows=json.loads(Path('/tmp/v-company-input.json').read_text())
old={r['id']:r for r in json.loads((C/'task15/pairs.json').read_text())};features=json.loads((C/'task15/features.json').read_text())['features']
hf={typ:{r['pair_id']:json.loads(r['result']) for r in csv.DictReader((E/f'hf_{typ}.csv').open())} for typ in ['company','vendor']}
stop=legal.GENERIC_TOKENS;forms=legal.LEGAL_TOKENS|legal.LEGAL_ABBREVIATIONS
cross=set()
for r in rows:
 r['C']=features[str(old[r['id']]['i'])]['C'] if r['source']=='v3' else hf['vendor' if r['type']=='vendor' else 'company'][r['id']]['C']
 for side in ['a','b']:
  ts=legal.legal_name_tokens(r[side]);r[side+'_legal']=set(ts)&forms;r[side+'_core']=[t for t in ts if t not in forms]
 cross.update((a,b) for a in r['a_core'] for b in r['b_core'])
with tempfile.TemporaryDirectory(prefix='anofox-company-v-') as tmp:
 path=Path(tmp)/'cross.json';path.write_text(json.dumps([dict(a=a,b=b) for a,b in sorted(cross)]))
 run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',f"SELECT a,b,jaro_winkler_similarity(a,b) v FROM read_json_auto('{path}')"],cwd=ROOT,capture_output=True,text=True,check=True)
 jw={(r['a'],r['b']):r['v'] for r in json.loads(run.stdout)}
for r in rows:
 a,b=r['a_core'],r['b_core'];la,lb=r['a_legal'],r['b_legal']
 left=[max((jw[x,y] for y in b),default=0) for x in a];right=[max((jw[x,y] for x in a),default=0) for y in b]
 me=(sum(left)/len(a)+sum(right)/len(b))/2 if a and b else 0
 def acronym(x,y):
  x=[t for t in x if t not in stop];y=[t for t in y if t not in stop]
  return len(x)==1 and len(y)>1 and x[0]==''.join(t[0] for t in y)
 acr=acronym(a,b) or acronym(b,a)
 unmatched=sum(t not in stop and v<.9 for t,v in zip(a,left))+sum(t not in stop and v<.9 for t,v in zip(b,right))
 r['components']=[r['C'],max(me,float(acr)),len(la&lb)/len(la|lb) if la and lb else .5]
 r['unmatched']=0 if acr else unmatched
 r['legal_conflict']=bool(la and lb and la!=lb)
 r['cohort']=('company' if r['type']=='company_name' else 'vendor')+'_'+(r['language'] if r['language'] in ['EN','DE'] else 'other')
 # Tiny vendor languages contribute to overall metrics, without impossible per-language folds.
 if r['cohort']=='vendor_other':r['cohort']='vendor_DE'
y=np.array([r['label'] for r in rows]);x=np.array([r['components'] for r in rows]);u=np.array([r['unmatched'] for r in rows])
weights=[w for w in grid(3) if w[0]>=2 and w[1]>=2 and w[2]>=1]
candidates=[(w,p) for w in weights for p in [.10,.20,.30,.40]]
pred=np.stack([np.clip(x@(np.array(w)/20)-np.minimum(.6,p*u),0,1) for w,p in candidates],axis=1)
gates={'company_all':np.array([r['type']=='company_name' for r in rows]),'company_EN':np.array([r['type']=='company_name' and r['language']=='EN' for r in rows]),'vendor_all':np.array([r['type']=='vendor' for r in rows]),'vendor_EN':np.array([r['type']=='vendor' and r['language']=='EN' for r in rows]),'vendor_DE':np.array([r['type']=='vendor' and r['language']=='DE' for r in rows])}
def aucs(ix):
 yy=y[ix];n=int(yy.sum());m=len(yy)-n
 if not n or not m:raise ValueError('class-unsupported fold')
 ranks=rankdata(pred[ix],axis=0,method='average');return (ranks[yy==1].sum(axis=0)-n*(n+1)/2)/(n*m)
outer=folds(rows,seed=16214);values={k:[] for k in gates};chosen=[]
for repeat,plan in enumerate(outer):
 foldvalues={k:[] for k in gates}
 for fold in range(3):
  test=np.array([plan[r['cluster']]==fold for r in rows]);train=np.flatnonzero(~test)
  inner=folds([rows[i] for i in train],repeats=5,count=3,seed=16214+1000+repeat*3+fold)
  iv=[]
  for ip in inner:
   for f in range(3):
    mask=(~test)&np.array([ip.get(r['cluster'],-1)==f for r in rows])
    iv.append(np.stack([aucs(np.flatnonzero(mask&g)) for g in gates.values()]))
  means=np.mean(iv,axis=0)
  # Maximize the weakest acceptance gate; tie-break by macro AUC, then fixed grid order.
  idx=max(range(len(candidates)),key=lambda i:(means[:,i].min(),means[:,i].mean(),-i));chosen.append(dict(repeat=repeat,fold=fold,weights=candidates[idx][0],penalty=candidates[idx][1],inner_min_auc=float(means[:,idx].min())))
  for k,g in gates.items():foldvalues[k].append(float(aucs(np.flatnonzero(test&g))[idx]))
 for k in gates:values[k].append(float(np.mean(foldvalues[k])))
report={'candidate_count':len(candidates),'protocol':'nested 5x3 outer and 5x3 inner cluster folds, outer seed 16214; selection max weakest gate then macro AUC; no outer-fold selection','legal_resource_sha256':hashlib.sha256((ROOT/'tools/export_text/granite/scoring_rules.py').read_bytes()).hexdigest(),'rule':'C/core symmetric host-JW Monge-Elkan with exact acronym allowance/position-independent legal-set Jaccard; missing legal forms .5; unmatched distinctive token threshold .9; fixed additive penalty capped .6; C weight >=.10, core >=.10, legal >=.05; weights .05 grid; penalty [.1,.2,.3,.4] selected inside inner CV only','gates':{},'selected':chosen}
for k,v in values.items():
 mean=float(np.mean(v));se=float(np.std(v,ddof=1)/np.sqrt(5));report['gates'][k]=dict(n=int(gates[k].sum()),mean_auc=mean,lower_split=mean-2.776445*se,upper_split=min(1.,mean+2.776445*se),repeat_auc=v)
report['accepted']=all(r['lower_split']>=.95 for r in report['gates'].values())
report['diagnostic_best_full_data']={k:float(aucs(np.flatnonzero(g)).max()) for k,g in gates.items()}
report['diagnostic_caveat']='Full-data per-gate maxima are optimistic grid bounds, not evaluated/selected nested-CV rules or proof of impossibility beyond this candidate family.'
(HERE/'company-v-cv.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report['gates'],indent=2));print('accepted',report['accepted'])
