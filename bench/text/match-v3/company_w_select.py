"""One final full-development inner selection; nested estimates stay untouched."""
from pathlib import Path
import json,hashlib
source=Path(__file__).with_name('company_v_evaluate.py')
# Reuse V feature construction and candidate enumeration verbatim; do not rerun
# outer selection or substitute a vendor-only objective after seeing its results.
exec(compile(source.read_text().split('outer=folds(rows,seed=16214)')[0],str(source),'exec'))
plans=folds(rows,repeats=5,count=3,seed=16214)
iv=[]
for plan in plans:
 for fold in range(3):
  mask=np.array([plan[r['cluster']]==fold for r in rows])
  iv.append(np.stack([aucs(np.flatnonzero(mask&g)) for g in gates.values()]))
means=np.mean(iv,axis=0)
idx=max(range(len(candidates)),key=lambda i:(means[:,i].min(),means[:,i].mean(),-i))
w,p=candidates[idx]
path=HERE/'company-v-cv.json';report=json.loads(path.read_text())
report['final_selection']=dict(weights=dict(zip(['cosine','core_monge_elkan','legal_jaccard'],[v/20 for v in w])),penalty=p,penalty_cap=.6,unmatched_threshold=.9,seed=16214,repeats=5,folds=3,candidate_index=idx,objective='max weakest gate AUC; then macro AUC; then original grid order',training_cv_gate_auc=dict(zip(gates,means[:,idx].tolist())),performance='Use gates nested estimates above; these full-development selection statistics are not test performance.',input_sha256=hashlib.sha256(Path('/tmp/v-company-input.json').read_bytes()).hexdigest(),fold_sha256=hashlib.sha256(json.dumps(plans,sort_keys=True).encode()).hexdigest())
path.write_text(json.dumps(report,indent=2)+'\n')
md=HERE/'company-v-cv.md';text=md.read_text();marker='\n## Phase W final selection';text=text.split(marker)[0];md.write_text(text+marker+'\n\nOwner approved implementation with GLEIF report-only; vendor gates remain. Nested estimates above remain the reported performance. One full-development inner selection (5×3, seed 16214), unchanged grid and objective:\n\n```json\n'+json.dumps(report['final_selection'],indent=2)+'\n```\n')
print(json.dumps(report['final_selection'],indent=2))
