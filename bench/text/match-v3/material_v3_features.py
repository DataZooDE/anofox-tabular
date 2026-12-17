"""Independent HF fp32 + native-host classical candidate feature generation."""
import hashlib,json,sys
from pathlib import Path
import numpy as np
import torch
from material_v3_candidates import CANDIDATES,normalize_material,codes,code_adjustment
from host_classics import classical_batch
from rules16 import attributes,attribute_conflicts
HERE=Path(__file__).resolve().parent;ROOT=HERE.parents[2];CACHE=HERE/'.cache'
sys.path.insert(0,str(ROOT/'tools/export_text/granite'))
import granite_reference as gr
rows=json.loads((CACHE/'material-v3-input.json').read_text())
modes=list(dict.fromkeys(c['normalization'] for c in CANDIDATES))
texts=sorted({r[k] for r in rows for k in ['a','b']}|{normalize_material(r[k],m) for r in rows for k in ['a','b'] for m in modes})
torch.set_num_threads(8);torch.set_num_interop_threads(1)
vp=CACHE/'material-v3-vectors';vp.mkdir(exist_ok=True)
model=tok=None;vectors={}
for start in range(0,len(texts),16):
 batch=texts[start:start+16];key=hashlib.sha256(json.dumps(batch).encode()).hexdigest();p=vp/(key+'.npy')
 if p.exists():v=np.load(p)
 else:
  if model is None:model,tok=gr.load(Path.home()/'.cache/anofox-text-embed/granite/source')
  with torch.inference_mode():
   inp=tok(batch,padding=True,truncation=True,max_length=512,return_tensors='pt')
   v=torch.nn.functional.normalize(model(**inp).last_hidden_state[:,0],p=2,dim=1).numpy()
  np.save(p,v)
 vectors.update(zip(batch,v))
 if start%320==0:print('HF',start,len(texts),flush=True)
del model
cosines={};classic={}
for m in modes:
 pairs=[(normalize_material(r['a'],m),normalize_material(r['b'],m)) for r in rows]
 classic[m]=classical_batch(pairs)
 for choice in ['original','normalized']:
  cosines[m,choice]=[float(np.clip(vectors[a].astype(float)@vectors[b].astype(float),0,1)) for a,b in ([(r['a'],r['b']) for r in rows] if choice=='original' else pairs)]
 print('classical',m,flush=True)
conflicts=[attribute_conflicts(attributes(r['a']),attributes(r['b'])) for r in rows]
code_sets={a:[(codes(r['a'],a),codes(r['b'],a)) for r in rows] for a in [False,True]}
pred=[]
for c in CANDIDATES:
 m=c['normalization'];cc=cosines[m,c['cosine']]
 pred.append([0. if conflicts[i] else code_adjustment(.6*cc[i]+.1*classic[m][i]['JW']+.3*classic[m][i]['ME'],*code_sets[c['alphabetic']][i],c['treatment']) for i in range(len(rows))])
np.save(CACHE/'material-v3-predictions.npy',np.array(pred).T)
meta=dict(rows=len(rows),texts=len(texts),candidates=CANDIDATES,input_sha256=hashlib.sha256((CACHE/'material-v3-input.json').read_bytes()).hexdigest(),implementation_sha256=hashlib.sha256((HERE/'material_v3_candidates.py').read_bytes()).hexdigest(),cosine='HF fp32, fresh per transformed text, clipped [0,1]',classical='stock DuckDB host JW, independently aggregated symmetric ME')
(HERE/'material-v3-features.json').write_text(json.dumps(meta,indent=2)+'\n')
print('DONE',flush=True)
