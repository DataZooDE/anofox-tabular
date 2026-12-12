"""Prepare ONLY the spike's validation snapshot and exact E5 top-50 candidates.
Never reads the mixed-split repository fixtures. HF logits are the pinned round-3
fp32 reference; a separate small-golden run independently executes HF again.
"""
import argparse,json,math
from pathlib import Path
import numpy as np
from transformers import AutoTokenizer
from reference import write,encode,sha,PINS,sigmoid
p=argparse.ArgumentParser();p.add_argument('--spike',type=Path,required=True);p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
a=p.parse_args();a.output.mkdir(parents=True,exist_ok=True)
manifest=json.loads((a.spike/'manifest.json').read_text());assert manifest['bge_large']['revision']==PINS['revision']
data=json.loads((a.spike/'inputs.json').read_text())
assert all(r.get('split','validation')=='validation' for r in data['truth']['materials'])
ranks=json.loads((a.spike/'results/e5_small/rankings.json').read_text())
ids={rid+':'+cid for rid,cids in ranks.items() for cid in cids[:50]}
rows=json.loads((a.spike/'union.json').read_text());raw=np.load(a.spike/'results/bge_large/logits.npy')
assert len(rows)==len(raw)
tok=AutoTokenizer.from_pretrained(a.source,local_files_only=True)
selected=[]
for row,logit in zip(rows,raw):
 if row['task'] not in ('vendors','gleif') and row['id'] not in ids:continue
 selected.append(dict(row,encoding=encode(tok,row['a'],row['b']),logit=float(logit),score=sigmoid(float(logit))))
write(a.output/'hf.json',dict(split='validation',revision=PINS['revision'],records=selected))
write(a.output/'provenance.json',{'split':'validation','candidate_generator':'e5_small fp32 spike vectors, exact cosine top50, stable key ties','files':{str(f):sha(a.spike/f) for f in [Path('inputs.json'),Path('union.json'),Path('results/e5_small/rankings.json'),Path('results/bge_large/logits.npy')]}})
print(len(selected),'ordered validation pairs')
