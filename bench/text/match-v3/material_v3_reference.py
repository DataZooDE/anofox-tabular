"""Selected material reference: cached transformed HF vectors, native-host JW."""
import hashlib,json,os
from pathlib import Path
import numpy as np
from host_classics import classical_batch
from material_v3_candidates import normalize_material
from rules16 import material_score
HERE=Path(__file__).resolve().parent
CACHE=Path(os.environ.get('MATERIAL_V3_CACHE',HERE/'.cache'))
def material_batch(pairs):
 pairs=list(pairs)
 rows=json.loads((CACHE/'material-v3-input.json').read_text())
 texts=sorted({r[k] for r in rows for k in ['a','b']}|{normalize_material(r[k],m) for r in rows for k in ['a','b'] for m in ['baseline','seal aliases','dimensions','both']})
 needed={normalize_material(t,'both') for p in pairs for t in p};vectors={}
 for i in range(0,len(texts),16):
  batch=texts[i:i+16]
  if not needed.intersection(batch):continue
  key=hashlib.sha256(json.dumps(batch).encode()).hexdigest()
  vectors.update(zip(batch,np.load(CACHE/'material-v3-vectors'/(key+'.npy'))))
 normalized=[tuple(normalize_material(t,'both') for t in p) for p in pairs]
 classic=classical_batch(normalized);results=[]
 for (a,b),(x,y),f in zip(pairs,normalized,classic):
  c=float(np.clip(vectors[x].astype(float)@vectors[y].astype(float),0,1))
  result=material_score(a,b,c,f['JW'],f['ME']);result['features']=dict(C=c,**f);results.append(result)
 return results
