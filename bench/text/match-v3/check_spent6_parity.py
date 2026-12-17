"""Per-pair U1/U2 SQL/reference parity for every spent6 scalar pair."""
import argparse,csv,json,subprocess,tempfile,time,hashlib
from pathlib import Path
from combined_dev_v2 import score, csvrows
from company_reference_batch import company_batch
from host_classics import classical_batch
from material_v3_reference import material_batch
ROOT=Path(__file__).resolve().parents[3];HERE=Path(__file__).resolve().parent
KINDS={'person':'person_name','company':'company_name','vendor':'company_name','address':'address','material':'material_text'}
def main():
 p=argparse.ArgumentParser();p.add_argument('--data',type=Path,required=True);p.add_argument('--scores',type=Path,default=Path.home()/'.cache/anofox-text-orch/exam6/scores');a=p.parse_args()
 rows=[];hashes={}
 for typ,kind in KINDS.items():
  path=a.data/f'{typ}_pairs.csv';hashes[path.name]=hashlib.sha256(path.read_bytes()).hexdigest()
  hf={r['pair_id']:r for r in csvrows(a.scores/f'hf_{typ}.csv')}
  for r in csvrows(path):
   h=hf[r['pair_id']];assert h['status']=='ok';components=json.loads(h['result'])
   value,conflicts=score(kind,r['left_text'],r['right_text'],components)
   rows.append(dict(id=r['pair_id'],type=typ,kind=kind,a=r['left_text'],b=r['right_text'],reference=value,baseline=float(h['score']),reference_components=components,conflicts=conflicts))
 classics=[r for r in rows if r['kind'] in ('person_name','material_text')]
 for r,classic in zip(classics,classical_batch((r['a'],r['b']) for r in classics)):
  r['reference_components']=dict(r['reference_components'],**classic)
  r['reference']=score(r['kind'],r['a'],r['b'],r['reference_components'])[0]
 materials=[r for r in rows if r['kind']=='material_text']
 for r,new in zip(materials,material_batch((r['a'],r['b']) for r in materials)):
  r['reference']=new['score'];r['reference_components']=new['features']
 for r in rows:r['pre_w_score']=r['reference']
 companies=[r for r in rows if r['kind']=='company_name']
 for r,new in zip(companies,company_batch((r['a'],r['b'],r['reference_components']['C']) for r in companies)):
  r['reference']=new['score'];r['company_reference']=new
 with tempfile.TemporaryDirectory(prefix='anofox-spent6-parity-') as tmp:
  path=Path(tmp)/'input.json';path.write_text(json.dumps(rows))
  queries=[f"SELECT id,text_match_score(a,b,kind := '{kind}') r FROM read_json_auto('{path}') WHERE kind='{kind}'" for kind in sorted(set(KINDS.values()))]
  start=time.monotonic();run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c','SET threads=8; '+' UNION ALL '.join(queries)],capture_output=True,text=True,check=True,cwd=ROOT);elapsed=time.monotonic()-start
  sql={r['id']:r['r'] for r in json.loads(run.stdout)}
 assert len(sql)==len(rows)
 for r in rows:
  r['sql']=sql[r['id']];r['delta']=abs(r['sql']['score']-r['reference']) if r['sql']['score'] is not None else None
 report=dict(scope='all spent6 scalar pairs; explicit kinds; records and edge contracts validated separately',pairs=len(rows),seconds=elapsed,input_sha256=hashes,types={})
 for typ in KINDS:
  rr=[r for r in rows if r['type']==typ];report['types'][typ]=dict(n=len(rr),max_delta=max((r['delta'] or 0) for r in rr),above_1e_3=sum(r['delta'] is None or r['delta']>.001 for r in rr),w_changes=sum(abs(r['reference']-r['pre_w_score'])>1e-12 for r in rr),intentional_changes=sum(abs(r['reference']-r['baseline'])>1e-12 for r in rr))
 report['worst']=sorted(rows,key=lambda r:r['delta'] if r['delta'] is not None else float('inf'),reverse=True)[:20]
 (HERE/'.cache').mkdir(exist_ok=True)
 (HERE/'.cache/host-spent6-scores.json').write_text(json.dumps([{'id':r['id'],'kind':r['kind'],'score':r['sql']['score']} for r in rows])+'\n')
 (HERE/'spent6-parity.json').write_text(json.dumps(report,indent=2)+'\n')
 lines=['# Spent6 scalar parity','','| Type | Pairs | Max delta | Above .001 | Cumulative U/W changes | W changes |','|---|---:|---:|---:|---:|---:|']
 for typ,r in report['types'].items():lines.append(f"| {typ} | {r['n']} | {r['max_delta']} | {r['above_1e_3']} | {r['intentional_changes']} | {r['w_changes']} |")
 (HERE/'spent6-parity.md').write_text('\n'.join(lines)+'\n')
 print(json.dumps(report['types'],indent=2))
 assert all(r['above_1e_3']==0 for r in report['types'].values()),'Per-pair parity failed; inspect spent6-parity.json'
if __name__=='__main__':main()
