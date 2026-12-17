import sys,json,csv
from pathlib import Path
sys.path.insert(0,'bench/text/match-v3')
from combined_dev_v2 import build_rows
C=Path.home()/'.cache/anofox-text-match-v3';D=Path('/tmp/match-spent6');E=Path.home()/'.cache/anofox-text-orch/exam6/scores'
rows=[r for r in build_rows(C,D,E) if r['type'] in ('company_name','vendor')]
old=json.loads((C/'task15/pairs.json').read_text());texts={('v3',r['id']):(r['a'],r['b']) for r in old}
v3={r['pair_id']:r for r in csv.DictReader(open('/tmp/match-dev-parity-input/company_pairs.csv'))}
for typ in ['company','vendor']:
 for r in csv.DictReader((D/f'{typ}_pairs.csv').open()):texts['spent6',r['pair_id']]=r['left_text'],r['right_text']
out=[]
for r in rows:
 if r['report_only'] or r['difficulty']=='PREVIOUS_LEGAL_NAME':continue
 if r['source']=='v3' and r['type']=='company_name' and v3[r['id']]['name_type']=='PREVIOUS_LEGAL_NAME':continue
 r['a'],r['b']=texts[r['source'],r['id']];out.append(r)
Path('/tmp/v-company-input.json').write_text(json.dumps(out))
for typ in ['company_name','vendor']:
 print(typ)
 for label in [1,0]:
  rr=sorted([r for r in out if r['type']==typ and r['label']==label],key=lambda r:r['score'],reverse=not label)[:12]
  for r in rr:print(r['label'],round(r['score'],4),r['language'],r['a'],' VS ',r['b'])
