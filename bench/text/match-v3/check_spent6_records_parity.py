"""Explicit spent6 records with per-customer country hints, as in HF reference."""
import argparse,json,subprocess,tempfile
from pathlib import Path
import phonenumbers as pn
from combined_dev_v2 import csvrows,score
ROOT=Path(__file__).resolve().parents[3];HERE=Path(__file__).resolve().parent
KINDS=['person_name','company_name','address','email','phone','vat','iban']
def main():
 p=argparse.ArgumentParser();p.add_argument('--data',type=Path,required=True);a=p.parse_args()
 customers={r['record_id']:r for r in csvrows(a.data/'customers.csv')}
 persons={r['pair_id']:r for r in csvrows(a.data/'person_pairs.csv')};addresses={r['pair_id']:r for r in csvrows(a.data/'address_pairs.csv')}
 hf={r['pair_id']:r for r in csvrows(Path.home()/'.cache/anofox-text-orch/exam6/scores/hf_records.csv')}
 rows=[];expected={}
 for pair in csvrows(a.data/'customer_pairs.csv'):
  pid=pair['pair_id'];row={'id':pid};address=addresses[pid.replace('H6C','H6A',1)];person=persons[pid.replace('H6C','H6P',1)]
  for side,rid,textkey in [('c','left_id','left_text'),('d','right_id','right_text')]:
   r=customers[pair[rid]]
   phone=r['phone']
   if phone:
    parsed=pn.parse(phone,r['country']);assert pn.is_valid_number(parsed)
    phone=pn.format_number(parsed,pn.PhoneNumberFormat.E164)
   values=[person[textkey],r['company'],address[textkey],r['email'],phone,r['vat'],r['iban']]
   row.update({f'{side}{i}':v for i,v in enumerate(values)})
  rows.append(row)
  fields=json.loads(hf[pid]['result'])['fields'];fields[2]['score'],unused=score('address',address['left_text'],address['right_text'],fields[2]['result'])
  vals=[(f['score'],w) for f,w in zip(fields,[.5,.3,.1,.1,.1,.1,.1]) if f['status']=='ok'];assert len(vals)>=2
  expected[pid]=sum(v*w for v,w in vals)/sum(w for v,w in vals)
 with tempfile.TemporaryDirectory(prefix='anofox-spent6-records-') as tmp:
  path=Path(tmp)/'input.json';path.write_text(json.dumps(rows))
  cols=','.join(f'CAST({s}{i} AS VARCHAR) {s}{i}' for s in ['c','d'] for i in range(7))
  left='['+','.join(f"'c{i}'" for i in range(7))+']';right=left.replace('c','d');kinds='MAP {'+','.join(f"'c{i}':'{k}'" for i,k in enumerate(KINDS))+'}'
  sql=f"SET threads=8; CREATE TABLE pairs AS SELECT id,{cols} FROM read_json_auto('{path}'); SELECT record_pair_id,record_score,record_status,record_fields FROM text_match_records('pairs','id',{left},{right},kinds := {kinds})"
  run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',sql],cwd=ROOT,capture_output=True,text=True,check=True)
  actual=json.loads(run.stdout)
 assert len(actual)==len(rows)
 results=[]
 for r in actual:
  ref=expected[r['record_pair_id']];delta=abs(r['record_score']-ref) if r['record_score'] is not None else None
  results.append(dict(id=r['record_pair_id'],reference=ref,sql=r,delta=delta))
 report=dict(pairs=len(results),scope='Explicit kinds; phones canonicalized using each customer country, identical to HF context. No header-less claim.',max_delta=max(r['delta'] or 0 for r in results),above_1e_3=sum(r['delta'] is None or r['delta']>.001 for r in results),worst=sorted(results,key=lambda r:r['delta'] if r['delta'] is not None else float('inf'),reverse=True)[:20])
 (HERE/'spent6-records-parity.json').write_text(json.dumps(report,indent=2)+'\n');print({k:v for k,v in report.items() if k!='worst'})
 assert report['above_1e_3']==0
if __name__=='__main__':main()
