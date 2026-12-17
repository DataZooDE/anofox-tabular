"""Frozen 128-candidate nested selection with amendment-1 endpoint exclusion."""
import json,hashlib
from collections import Counter
from pathlib import Path
import numpy as np
from scipy.stats import rankdata
from selection import folds
from material_v3_candidates import CANDIDATES
HERE=Path(__file__).resolve().parent
rows=json.loads((HERE/'.cache/material-v3-input.json').read_text())
pred=np.load(HERE/'.cache/material-v3-predictions.npy')
audit=json.loads((HERE/'material-v3-amended-fold-audit.json').read_text())
labels=np.array([r['label'] for r in rows])
strict_names={'DN','PN','size','grade','elastomer','different_pressure','different_size','different_grade','different_rubber'}
strict=np.array([r['difficulty'] in strict_names for r in rows])
def subset(indices,plan,f,test):
 return np.array([i for i in indices if rows[i]['cluster'] in plan and rows[i]['right_cluster'] in plan and (plan[rows[i]['cluster']]==f)==test and (plan[rows[i]['right_cluster']]==f)==test],dtype=int)
def auc(ix):
 y=labels[ix];n=y.sum();m=len(y)-n
 if not n or not m:raise ValueError('unsupported AUC split')
 return (rankdata(pred[ix],axis=0)[y==1].sum(axis=0)-n*(n+1)/2)/(n*m)
def metrics(ix):
 return np.stack([auc(np.array([i for i in ix if rows[i]['cohort']==lang])) for lang in ['EN','DE']])
def select(indices,plans):
 vals=[];admitted=np.all(pred[indices[strict[indices]]]==0,axis=0)
 for plan in plans:
  for f in range(3):vals.append(metrics(subset(indices,plan,f,True)))
 means=np.mean(vals,axis=0)
 eligible=np.flatnonzero(admitted)
 if not len(eligible):raise ValueError('no candidate preserves every labelled strict zero')
 best=max(eligible,key=lambda i:(means[:,i].min(),means[:,i].mean(),-i))
 return int(best),means.tolist(),eligible.tolist(),np.array(vals).tolist()
def outer_diagnostics(plan, fold, selected):
 test=subset(np.arange(len(rows)),plan,fold,True)
 cross=np.array([i for i in test if rows[i]['cohort'] not in ['EN','DE']],dtype=int)
 cross_result=dict(rows=len(cross),positive=int(labels[cross].sum()),auc=None,
                   mean_score=float(pred[cross,selected].mean()) if len(cross) else None)
 if len(cross) and 0<labels[cross].sum()<len(cross):cross_result['auc']=float(auc(cross)[selected])
 slices={}
 for name in sorted(strict_names):
  ix=[i for i in test if rows[i]['difficulty']==name]
  slices[name]=dict(rows=len(ix),nonzero=int(np.count_nonzero(pred[ix,selected])),
                    zero_rate=float(np.mean(pred[ix,selected]==0)) if ix else None)
 return dict(cross_language_test=cross_result,strict_slice_test=slices)

report=dict(protocol_commit='7dbb28a',candidates=CANDIDATES,outer=[],status='RUNNING')
all_ix=np.array([i for i,r in enumerate(rows) if r['cohort'] in ['EN','DE']])
try:
 for out in audit['folds']:
  train=subset(all_ix,out['plan'],out['fold'],False);test=subset(all_ix,out['plan'],out['fold'],True)
  plans=[out['inner'][i]['plan'] for i in range(0,15,3)]
  idx,means,eligible,fold_values=select(train,plans)
  report['outer'].append(dict(repeat=out['repeat'],fold=out['fold'],selected=idx,inner_means=means,inner_fold_values=fold_values,eligible=eligible,auc=metrics(test)[:,idx].tolist(),strict_nonzero=int(np.count_nonzero(pred[test[strict[test]],idx])),**outer_diagnostics(out['plan'],out['fold'],idx)))
 endpoints=[rows[i] for i in all_ix]+[dict(rows[i],cluster=rows[i]['right_cluster']) for i in all_ix]
 final_plans=folds(endpoints,seed=16214)
 idx,means,eligible,fold_values=select(all_ix,final_plans)
 report['final_selection']=dict(index=idx,candidate=CANDIDATES[idx],inner_means=means,inner_fold_values=fold_values,fold_plans=final_plans,eligible=eligible)
 report['final_selection']['exclusions']=[]
 for rep,plan in enumerate(final_plans):
  for fold in range(3):
   totals=Counter((r['source'],r['cohort'],r['label'],r['difficulty']) for r in rows)
   exc=Counter((r['source'],r['cohort'],r['label'],r['difficulty']) for r in rows if (plan[r['cluster']]==fold)!=(plan[r['right_cluster']]==fold))
   report['final_selection']['exclusions'].append(dict(repeat=rep,fold=fold,coverage=[dict(population=k[0],language=k[1],label=k[2],slice=k[3],total=n,excluded=exc[k],share=exc[k]/n) for k,n in sorted(totals.items())]))
 report['nested']={}
 for j,lang in enumerate(['EN','DE']):
  v=np.array([np.mean([r['auc'][j] for r in report['outer'] if r['repeat']==rep]) for rep in range(5)])
  mean=float(v.mean());margin=float(2.776445*v.std(ddof=1)/np.sqrt(5))
  report['nested'][lang]=dict(mean=mean,lower=mean-margin,upper=min(1.,mean+margin),repeats=v.tolist())
 cross=np.array([i for i,r in enumerate(rows) if r['cohort'] not in ['EN','DE']],dtype=int)
 report['cross_language_report_only']=dict(scope='Descriptive full-pool statistic, not outer-test performance',rows=len(cross),positive=int(labels[cross].sum()),auc=None,reason='Only positive cross-language pairs; AUC undefined',mean_score=float(pred[cross,idx].mean()))
 report['strict_slices']={name:dict(rows=int(sum(r['difficulty']==name for r in rows)),nonzero=int(np.count_nonzero(pred[[i for i,r in enumerate(rows) if r['difficulty']==name],idx]))) for name in sorted(strict_names)}
 report['status']='PASS'
except ValueError as e:report['status']='FAIL';report['reason']=str(e)
report['prediction_sha256']=hashlib.sha256((HERE/'.cache/material-v3-predictions.npy').read_bytes()).hexdigest()
(HERE/'material-v3-selection.json').write_text(json.dumps(report,indent=2)+'\n')
print(report['status'],report.get('reason',''),report.get('nested',{}),report.get('final_selection',{}).get('candidate'))
