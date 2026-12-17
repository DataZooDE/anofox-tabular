"""W parity for v3 + spent6 records and unchanged records without company.
Phone country context is applied identically to the original HF record reference.
"""
import argparse,json,subprocess,tempfile,csv,io
from pathlib import Path
import phonenumbers as pn
from combined_dev_v2 import csvrows,load,score,WEIGHTS
from company_reference_batch import company_batch
from host_classics import classical_batch
ROOT=Path(__file__).resolve().parents[3];HERE=Path(__file__).resolve().parent
KINDS=['person_name','company_name','address','email','phone','vat','iban'];W=[.5,.3,.1,.1,.1,.1,.1]
def phone(value,country):
 if not value:return value
 p=pn.parse(value,country);assert pn.is_valid_number(p)
 return pn.format_number(p,pn.PhoneNumberFormat.E164)
def aggregate(fields,indices):
 vals=[(fields[i]['score'],W[i]) for i in indices if fields[i]['status']=='ok']
 assert len(vals)>=2
 return sum(v*w for v,w in vals)/sum(w for _,w in vals)
def main():
 p=argparse.ArgumentParser();p.add_argument('--v3',type=Path,required=True);p.add_argument('--spent6',type=Path,required=True);p.add_argument('--include-spent7',action='store_true');a=p.parse_args()
 C=Path.home()/'.cache/anofox-text-match-v3';E=Path.home()/'.cache/anofox-text-orch/exam6/scores'
 old=load(C/'task15/pairs.json');ff=load(C/'task15/features.json');addresses={r['id']:r for r in load(C/'task16/address.json')}
 customers={r['record_id']:r for r in csvrows(a.v3/'customers.csv')};rows=[];details={}
 for rec in load(C/'task15/record-fields.json'):
  pid=rec['pair']['pair_id'];row={'id':pid,'source':'v3'};fields=[]
  for n,i in enumerate(rec['fields']):
   r=old[i];kind=r['kind'];assert kind==KINDS[n]
   av,bv=r['a'],r['b'];status=ff['statuses'][str(i)];features=ff['features'].get(str(i),{})
   if kind=='phone':
    left,right=[customers[rec['pair'][side]] for side in ['left_id','right_id']]
    av,bv=phone(left['phone'],left['country']),phone(right['phone'],right['country'])
    status='ok' if av and bv else 'missing';value=float(av==bv) if status=='ok' else None
   elif status=='ok':
    if kind=='address':features=addresses[r['id']]['features']
    value=score(kind,av,bv,features)[0] if kind in WEIGHTS else features['strict']
   else:assert status=='missing';value=None
   row[f'c{n}']=av;row[f'd{n}']=bv;fields.append(dict(status=status,score=value,result=features))
  rows.append(row);details[pid]=fields
 for generation in ([6,7] if a.include_spent7 else [6]):
  E=Path.home()/f'.cache/anofox-text-orch/exam{generation}/scores'
  def read_spent(filename):
   if generation==6:return csvrows(a.spent6/filename)
   blob=subprocess.check_output(['git','-C','/home/jr/Projects/datazoo/anofox-tabular-text-e','show','123baaa:test/data/text/match_heldout7/'+filename])
   return list(csv.DictReader(io.StringIO(blob.decode())))
  customers={r['record_id']:r for r in read_spent('customers.csv')};persons={r['pair_id']:r for r in read_spent('person_pairs.csv')};addresses={r['pair_id']:r for r in read_spent('address_pairs.csv')};hf={r['pair_id']:r for r in csvrows(E/'hf_records.csv')}
  for rec in read_spent('customer_pairs.csv'):
   pid=rec['pair_id'];row={'id':pid,'source':'spent'+str(generation)};ad=addresses[pid.replace(f'H{generation}C',f'H{generation}A',1)];pe=persons[pid.replace(f'H{generation}C',f'H{generation}P',1)]
   for side,rid,tk in [('c','left_id','left_text'),('d','right_id','right_text')]:
    r=customers[rec[rid]];vals=[pe[tk],r['company'],ad[tk],r['email'],phone(r['phone'],r['country']),r['vat'],r['iban']];row.update({f'{side}{i}':v for i,v in enumerate(vals)})
   fields=json.loads(hf[pid]['result'])['fields'];fields[2]['score']=score('address',ad['left_text'],ad['right_text'],fields[2]['result'])[0];rows.append(row);details[pid]=fields
 persons=[r for r in rows if details[r['id']][0]['status']=='ok']
 for r,classic in zip(persons,classical_batch((r['c0'],r['d0']) for r in persons)):
  f=details[r['id']][0];f['score']=.7*f['result']['C']+.3*classic['ME']
 before={pid:aggregate(fields,range(7)) for pid,fields in details.items()};without={pid:aggregate(fields,[0,2,3,4,5,6]) for pid,fields in details.items()}
 companies=[r for r in rows if details[r['id']][1]['status']=='ok']
 for r,new in zip(companies,company_batch((r['c1'],r['d1'],details[r['id']][1]['result']['C']) for r in companies)):
  details[r['id']][1]['score']=new['score'];details[r['id']][1]['company_reference']=new
 expected={pid:aggregate(fields,range(7)) for pid,fields in details.items()}
 with tempfile.TemporaryDirectory(prefix='anofox-company-w-records-') as tmp:
  path=Path(tmp)/'input.json';path.write_text(json.dumps(rows))
  cols=','.join(f'CAST({side}{i} AS VARCHAR) {side}{i}' for side in ['c','d'] for i in range(7));setup=f"SET threads=8; CREATE TABLE pairs AS SELECT id,{cols} FROM read_json_auto('{path}'); "
  queries=[]
  for mode,indices in [('full',list(range(7))),('without_company',[0,2,3,4,5,6])]:
   left='['+','.join(f"'c{i}'" for i in indices)+']';right=left.replace('c','d');kinds='MAP {'+','.join(f"'c{i}':'{KINDS[i]}'" for i in indices)+'}'
   queries.append(f"SELECT '{mode}' AS \"mode\",record_pair_id,record_score,record_status,record_fields FROM text_match_records('pairs','id',{left},{right},kinds := {kinds})")
  actual=[]
  # Separate processes keep the two address projections from concurrently
  # entering libpostal's shared parser state through UNION ALL.
  for offset in range(0,len(rows),512):
   path.write_text(json.dumps(rows[offset:offset+512]))
   for query in queries:
    run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',setup+query],cwd=ROOT,capture_output=True,text=True)
    if run.returncode:raise RuntimeError(f'CLI exit {run.returncode} at batch {offset}: '+run.stderr)
    actual.extend(json.loads(run.stdout))
   print('records completed',offset+len(rows[offset:offset+512]),len(rows),flush=True)

 assert len(actual)==len(rows)*2
 sources={r['id']:r['source'] for r in rows};report={'change_count_baseline':'Original pre-company-rule reference (.50 cosine/.10 whole JW/.40 ME), not the preceding Phase W rule. SQL parity uses the current v2.1 rule.', 'scope':'Explicit kinds; per-customer country hints canonicalize phones as in HF reference. No header-less claim.','populations':{}};worst=[]
 for src in (['v3','spent6','spent7'] if a.include_spent7 else ['v3','spent6']):
  ids={r['id'] for r in rows if r['source']==src};summary={'pairs':len(ids),'records_changed':sum(abs(expected[i]-before[i])>1e-12 for i in ids),'without_company_reference_changes':0}
  for mode,refs in [('full',expected),('without_company',without)]:
   out=[r for r in actual if r['mode']==mode and r['record_pair_id'] in ids];assert len(out)==len(ids)
   deltas=[abs(r['record_score']-refs[r['record_pair_id']]) if r['record_score'] is not None else float('inf') for r in out]
   summary[mode]={'max_delta':max(deltas),'above_1e_3':sum(d>.001 for d in deltas)}
   worst.extend(dict(source=src,mode=mode,id=r['record_pair_id'],reference=refs[r['record_pair_id']],sql=r,delta=d) for r,d in zip(out,deltas))
  report['populations'][src]=summary
 report['execution']='Sequential 512-row batches and separate full/without-company projections, threads=8; the prior single large record query terminated abnormally.'
 if a.include_spent7:report['change_count_baseline']='v3/spent6 changed counts compare to the original pre-company-rule reference; spent7 uses the frozen v2.1 reference. These counts are not Phase Y changes.'
 report['worst']=sorted(worst,key=lambda r:r['delta'],reverse=True)[:20]
 (HERE/('material-v3-records-parity.json' if a.include_spent7 else 'company-w-records-parity.json')).write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report['populations'],indent=2))
 lines=['# Phase Y all-population record parity' if a.include_spent7 else '# Phase W customer-record parity','',report['scope'],'',report['change_count_baseline'],'',
        '| Population | Pairs | Changed by company field | Full max delta | Without-company max delta | Above .001 |',
        '|---|---:|---:|---:|---:|---:|']
 for src,r in report['populations'].items():
  lines.append(f"| {src} | {r['pairs']} | {r['records_changed']} | {r['full']['max_delta']} | {r['without_company']['max_delta']} | {r['full']['above_1e_3']+r['without_company']['above_1e_3']} |")
 lines += ['', 'On each host, records without company retain their pre-company-rule reference scores. Each changed company field has positive weight in these usable records, so the changed-field and changed-record counts coincide. SQL scores use the new C++ rule; reference scores independently use cached HF cosine and host JW primitives. The JSON report includes the 20 largest differences with SQL field components.']
 (HERE/('material-v3-records-parity.md' if a.include_spent7 else 'company-w-records-parity.md')).write_text('\n'.join(lines)+'\n')
 assert all(v[m]['above_1e_3']==0 for v in report['populations'].values() for m in ['full','without_company'])
if __name__=='__main__':main()
