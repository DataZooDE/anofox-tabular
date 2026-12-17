import json
from pathlib import Path
import numpy as np
from selection import auc
from material_v3_candidates import codes,CANDIDATES
H=Path(__file__).resolve().parent
rows=json.loads((H/'.cache/material-v3-input.json').read_text());pred=np.load(H/'.cache/material-v3-predictions.npy');selection=json.loads((H/'material-v3-selection.json').read_text());chosen=selection['final_selection']['index']
# Descriptive full-pool ablations only: never substitute these for nested estimates.
variants={'baseline':0,'selected':chosen}
for i,c in enumerate(CANDIDATES):
 if c['normalization']=='both' and c['alphabetic'] and c['treatment']=='conflict:.10' and c['cosine']=='original':variants['same_rule_original_cosine']=i
report={'scope':'Descriptive full-pool ablation; not selection or nested performance','groups':{}}
for source in ['v3','spent6','spent7','all']:
 for lang in ['EN','DE','DE_EN']:
  ix=[i for i,r in enumerate(rows) if (source=='all' or r['source']==source) and r['cohort']==lang]
  if not ix:continue
  labels=np.array([rows[i]['label'] for i in ix]);out={'rows':len(ix),'auc':{},'code_evidence':{}}
  for name,i in variants.items():out['auc'][name]=auc(labels,pred[ix,i]) if set(labels)=={0,1} else None
  for label in [0,1]:
   rr=[rows[i] for i in ix if rows[i]['label']==label];sets=[(codes(r['a'],True),codes(r['b'],True)) for r in rr]
   out['code_evidence'][str(label)]=dict(rows=len(rr),both=sum(bool(a and b) for a,b in sets),one_sided=sum(bool(a)!=bool(b) for a,b in sets),conflicting=sum(bool(a and b and a.isdisjoint(b)) for a,b in sets))
  out['changed_from_baseline']=int(np.count_nonzero(abs(pred[ix,chosen]-pred[ix,0])>1e-12))
  report['groups'][source+'/'+lang]=out
report['slice_code_coverage']=[]
for key in sorted({(r['source'],r['cohort'],r['label'],r['difficulty']) for r in rows}):
 rr=[r for r in rows if (r['source'],r['cohort'],r['label'],r['difficulty'])==key]
 ss=[(codes(r['a'],True),codes(r['b'],True)) for r in rr]
 report['slice_code_coverage'].append(dict(population=key[0],language=key[1],label=key[2],slice=key[3],rows=len(rr),both=sum(bool(a and b) for a,b in ss),one_sided=sum(bool(a)!=bool(b) for a,b in ss),conflicting=sum(bool(a and b and a.isdisjoint(b)) for a,b in ss)))
(H/'material-v3-ablation.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report['groups']['all/DE'],indent=2))
