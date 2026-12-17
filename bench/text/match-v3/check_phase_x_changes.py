"""Reference score changes against committed phase W, with cached HF cosines."""
import csv,json,subprocess,types
from pathlib import Path
import rules16 as new
import company_reference_batch as batch
from check_dev_parity import WEIGHTS,FILES
H=Path(__file__).resolve().parent;C=Path.home()/'.cache/anofox-text-match-v3'
old=types.ModuleType('phase_w_rules');old.__file__=str(H/'rules16.py')
exec(subprocess.check_output(['git','show','HEAD:bench/text/match-v3/rules16.py'],text=True),old.__dict__)
def load(p):return json.loads(p.read_text())
features=load(C/'task15/features.json')['features'];pairs=load(C/'task15/pairs.json')
refs={k:{r['id']:dict(r,features=features[str(r['i'])]) for r in pairs if r.get('kind')==k} for k in ('person_name','company_name')}
refs['address']={r['id']:r for r in load(C/'task16/address.json')};refs['material_text']={r['id']:r for r in load(C/'task16/materials.json')}
rows=[]
for k,file in FILES.items():
 for r in csv.DictReader(open('/tmp/match-dev-parity-input/'+file)):
  v=refs[k][r['pair_id']];rows.append(dict(source='v3',kind=k,a=v['a'],b=v['b'],f=v['features']))
for typ,k in [('person','person_name'),('company','company_name'),('vendor','company_name'),('address','address'),('material','material_text')]:
 hf={r['pair_id']:json.loads(r['result']) for r in csv.DictReader((Path.home()/f'.cache/anofox-text-orch/exam6/scores/hf_{typ}.csv').open())}
 for r in csv.DictReader(open('/tmp/match-spent6/'+typ+'_pairs.csv')):rows.append(dict(source='spent6',kind='vendor' if typ=='vendor' else k,a=r['left_text'],b=r['right_text'],f=hf[r['pair_id']]))
companies=[r for r in rows if r['kind'] in ('company_name','vendor')]
for module,key in [(old,'before'),(new,'after')]:
 batch.company_score=module.company_score
 for r,v in zip(companies,batch.company_batch((r['a'],r['b'],r['f']['C']) for r in companies)):r[key]=v['score']
 for r in rows:
  if key in r:continue
  k=r['kind'];conflicts=module.attribute_conflicts(module.attributes(r['a']),module.attributes(r['b'])) if k=='material_text' else module.address_conflicts(module.address_evidence(r['a']),module.address_evidence(r['b'])) if k=='address' else []
  r[key]=0 if conflicts else sum(r['f'][c]*w for c,w in WEIGHTS[k].items())
report={src:{k:dict(pairs=sum(r['source']==src and r['kind']==k for r in rows),changed=sum(r['source']==src and r['kind']==k and abs(r['after']-r['before'])>1e-12 for r in rows)) for k in sorted({r['kind'] for r in rows if r['source']==src})} for src in ['v3','spent6']}
(H/'phase-x-changes.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
