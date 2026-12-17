"""Compare non-material scalar scores against saved pre-Y scores on this host."""
import csv,io,json,subprocess,tempfile
from pathlib import Path
H=Path(__file__).resolve().parent;ROOT=H.parents[2]
C=Path.home()/'.cache/anofox-text-match-v3'
old=json.loads((C/'task15/pairs.json').read_text())+json.loads((C/'task16/address.json').read_text())
inputs={(r.get('kind','address'),r['id']):r for r in old};rows=[]
for src in ['v3','spent6']:
 baseline=json.loads((H/'.cache'/('pre-y-host-'+src+'-scores.json')).read_text())
 if src=='spent6':
  inputs={}
  for file,kind in [('person','person_name'),('company','company_name'),('vendor','company_name'),('address','address')]:
   blob=subprocess.check_output(['git','-C','/home/jr/Projects/datazoo/anofox-tabular-text-e','show','44c24e0:test/data/text/match_heldout6/'+file+'_pairs.csv'])
   for r in csv.DictReader(io.StringIO(blob.decode())):inputs[kind,r['pair_id']]=dict(a=r['left_text'],b=r['right_text'])
 for b in baseline:
  if b['kind']=='material_text':continue
  key=(b['kind'],b['id'].removeprefix('supplementary:'));r=inputs[key]
  rows.append(dict(i=len(rows),source=src,kind=b['kind'],a=r['a'],b=r['b'],before=b['score']))
with tempfile.TemporaryDirectory(prefix='material-v3-unchanged-') as tmp:
 path=Path(tmp)/'input.json';path.write_text(json.dumps(rows))
 queries=[f"SELECT i,(text_match_score(a,b,kind := '{k}')).score score FROM read_json_auto('{path}') WHERE kind='{k}'" for k in sorted({r['kind'] for r in rows})]
 run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c','SET threads=8; '+' UNION ALL '.join(queries)],capture_output=True,text=True,check=True,cwd=ROOT)
 actual={r['i']:r['score'] for r in json.loads(run.stdout)}
assert len(actual)==len(rows)
report={}
for kind in sorted({r['kind'] for r in rows}):
 rr=[r for r in rows if r['kind']==kind];d=[abs(actual[r['i']]-r['before']) for r in rr]
 report[kind]=dict(pairs=len(rr),exact_changes=sum(x!=0 for x in d),above_1e_6=sum(x>1e-6 for x in d),max_delta=max(d))
(H/'material-v3-unchanged.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
assert all(v['above_1e_6']==0 for v in report.values())
