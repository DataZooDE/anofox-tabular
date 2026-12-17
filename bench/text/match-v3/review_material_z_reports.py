"""Read-only diagnostics on saved assignments and predictions: no reselection."""
import json,hashlib
from pathlib import Path
import numpy as np
from rules16 import attributes,attribute_conflicts
from material_v3_candidates import ALIAS_PATTERN,aliases,normal
H=Path(__file__).resolve().parent
rows=json.loads((H/'.cache/material-v3-input.json').read_text());pred=np.load(H/'.cache/material-v3-predictions.npy');audit=json.loads((H/'material-v3-amended-fold-audit.json').read_text());sel=json.loads((H/'material-v3-selection.json').read_text())
strict={'DN','PN','size','grade','elastomer','different_pressure','different_size','different_grade','different_rubber'}
def split(ix,plan,f,test):return [i for i in ix if (plan[rows[i]['cluster']]==f)==test and (plan[rows[i]['right_cluster']]==f)==test]
outer=[];ix=list(range(len(rows)))
for o,choice in zip(audit['folds'],sel['outer']):
 test=split(ix,o['plan'],o['fold'],True);selected=choice['selected']
 cross=[i for i in test if rows[i]['cohort'] not in ['EN','DE']]
 slices={}
 for name in sorted(strict):
  si=[i for i in test if rows[i]['difficulty']==name]
  slices[name]=dict(rows=len(si),zero_rate=float(np.mean(pred[si,selected]==0)) if si else None,nonzero=int(np.count_nonzero(pred[si,selected])))
 outer.append(dict(repeat=o['repeat'],fold=o['fold'],selected=selected,strict_slices=slices,cross_language=dict(rows=len(cross),positive=sum(rows[i]['label'] for i in cross),auc=None,mean_score=float(pred[cross,selected].mean()) if cross else None)))
seal={}
for pop in ['v3','spent6','spent7']:
 rr=[r for r in rows if r['source']==pop and r['difficulty'] in ['elastomer','different_rubber']];spelled=changed=0
 for r in rr:
  a,b=normal(r['a']),normal(r['b'])
  spelled+=any(m[0].lower()!='viton' for text in [a,b] for m in ALIAS_PATTERN.finditer(text))
  before=attribute_conflicts(attributes(a),attributes(b));after=attribute_conflicts(attributes(aliases(a)),attributes(aliases(b)))
  changed+=set(before)!=set(after)
 seal[pop]=dict(strict_seal_rows=len(rr),spelled_out_rows=spelled,veto_evidence_changes_if_aliases_used=changed)
report=dict(scope='Saved folds and predictions only. No grid, fold, weights or selection changes.',outer=outer,strict_seal_measurement=seal,full_pool_cross_language=dict(sel['cross_language_report_only'],scope='Descriptive full-pool statistic, not outer-test performance'))
(H/'material-z-review-diagnostics.json').write_text(json.dumps(report,indent=2)+'\n')
print('Outer-test partitions:',len(outer));print(seal)
