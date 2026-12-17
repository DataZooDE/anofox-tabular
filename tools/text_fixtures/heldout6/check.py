# /// script
# dependencies = ["phonenumbers==9.0.43"]
# ///
"""Independent fixture contracts. No matching implementation or model calls."""
import csv,collections,hashlib,json,re,subprocess
from pathlib import Path
import phonenumbers
ROOT=Path(__file__).resolve().parents[3];D=ROOT/'test/data/text/match_heldout6';S=ROOT/'tools/text_fixtures/sources/match_heldout6'
def rows(file):return list(csv.DictReader((D/file).open()))
meta={r['pair_id']:r for r in rows('pair_cases.csv')}
for file,pos,neg in [('vendor_pairs.csv',100,300),('person_pairs.csv',200,600),('address_pairs.csv',200,600),('customer_pairs.csv',200,600),('material_pairs.csv',240,720)]:
 data=rows(file)
 assert len({r['pair_id'] for r in data})==len(data)
 for lang in ['EN','DE']:
  group=[r for r in data if meta[r['pair_id']]['language']==lang and meta[r['pair_id']]['report_only']=='false']
  assert sum(r['is_match']=='true' for r in group)==pos,(file,lang,'positives')
  assert sum(r['is_match']=='false' for r in group)==neg,(file,lang,'negatives')
  if file=='address_pairs.csv':assert sum(r['difficulty']=='different_unit' for r in group)>=40
  if file=='material_pairs.csv':
   for conflict in ['DN','PN','size','grade','elastomer']:assert sum(r['difficulty']==conflict for r in group)>=40
   assert sum(meta[r['pair_id']]['language']==lang and r['difficulty']=='cross_language' for r in data)==100
customers={r['record_id']:r for r in rows('customers.csv')};truth={r['record_id']:r['entity_id'] for r in rows('customers_truth.csv')}
assert phonenumbers.__version__=='9.0.43'
for r in customers.values():
 if r['phone']:assert phonenumbers.is_valid_number_for_region(phonenumbers.parse(r['phone'],r['country']),r['country']),r['record_id']
for r in rows('customer_pairs.csv'):assert (truth[r['left_id']]==truth[r['right_id']])==(r['is_match']=='true')
vtruth={r['record_id']:r['entity_id'] for r in rows('vendors_truth.csv')}
for r in rows('vendor_pairs.csv'):assert (vtruth[r['left_id']]==vtruth[r['right_id']])==(r['is_match']=='true')
for lang in ['EN','DE']:
 for typ in ['different_kind','equal_kind','missing_kind']:
  group=[r for r in rows('kind_pairs.csv') if r['language']==lang and r['cohort']==typ]
  assert len(group)==40 and len({r['family_id'] for r in group})>=20
  for r in group:
   assert all(r[k] for k in ['left_name','right_name','left_email','right_email'])
   assert r['expected_score']==('0' if typ=='different_kind' else 'ordinary')
 for typ in 'abcdefgh':
  group=[r for r in rows('record_edge_contracts.csv') if r['language']==lang and r['contract']==typ]
  assert len(group)>=10
  for r in group:
   usable=int(bool(r['left_name'] and r['right_name']))+int(bool(r['left_email'] and r['right_email'] and r['right_email']!='invalid@@'))
   assert r['expected_status']==('ok' if usable>=2 else 'insufficient')
   assert r['expected_score']==('null' if usable<2 else '0' if typ=='e' else 'ordinary')
   assert r['expected_kind_conflict']==str(typ in 'de').lower()
old=list(csv.DictReader((S/'excluded_dev3_exclusions.csv').open()));oldids={r['entity_id'] for r in old};new=rows('exclusions.csv')
assert not oldids & {r['entity_id'] for r in new}
for p in (ROOT/'test/data/text').glob('*truth.csv'):
 with p.open() as f:
  previous=list(csv.DictReader(f));priorids={r.get('entity_id','') for r in previous}
 assert not priorids & {r['entity_id'] for r in new}
oldleis={r['entity_id'] for r in old if r['entity_domain']=='gleif'}
for p in (ROOT/'tools/text_fixtures/sources').glob('gleif_de*.jsonl'):oldleis.update(json.loads(s)['lei'] for s in p.read_text().splitlines())
source=[json.loads(line) for p in S.glob('gleif_candidates_*.jsonl') for line in p.read_text().splitlines()]
assert not oldleis & {r['lei'] for r in source}
for cohort,n in [('visible_link',100),('no_visible_link',60)]:
 cases=[r for r in rows('company_cases.csv') if r['cohort']==cohort];pairs={r['pair_id']:r for r in rows('company_pairs.csv')}
 assert len(cases)==4*n and sum(pairs[r['pair_id']]['is_match']=='true' for r in cases)==n
 for c in cases:
  p=pairs[c['pair_id']];assert (c['left_lei']==c['right_lei'])==(p['is_match']=='true')
  assert c['actual_visible_link']==cohort
for p in list(D.iterdir())+list(S.iterdir()):
 if p.is_file():assert p.stat().st_size<=2000000,p
print('PASS: cohort counts, gold identities, edge contracts, phone validity, reserved IDs/LEIs, file limits')
# Semantic source collisions, not merely prefixed fixture identifiers.
oldcustomers=list(csv.DictReader((S/'excluded_dev3_customer_entities.csv').open()))
addr=lambda r:tuple(r.get(k,'').casefold() for k in ['street','unit','postal_code','city','country'])
assert not {addr(r) for r in oldcustomers}&{addr(r) for r in rows('customer_entities.csv')}
oldmats={r['MATNR'] for r in csv.DictReader((S/'excluded_dev3_material_mara.csv').open())}
assert not oldmats & {r['MATNR'] for r in rows('materials.csv')}
oldsurfaces=set((S/'excluded_dev3_material_surface_hashes.txt').read_text().splitlines())
for r in rows('material_pairs.csv'):
 for k in ['left_text','right_text']:
  assert hashlib.sha256(re.sub(r'\d+','#',r[k]).casefold().encode()).hexdigest() not in oldsurfaces
oldseries={r.get('series','') for r in csv.DictReader((S/'excluded_dev3_material_text_families.csv').open())}
assert not oldseries & {r['series'] for r in rows('materials.csv')}
for p in (ROOT/'test/data/text').glob('materials_catalogue*.csv'):
 oldcatalogue=list(csv.DictReader(p.open()));assert not {r.get('material_no') for r in oldcatalogue}&{r['MATNR'] for r in rows('materials.csv')}
# Prior authored vendor roots must not appear in newly authored company names.
for p in (ROOT/'tools/text_fixtures/vocab').glob('*vendor_roots.csv'):
 for line in csv.DictReader(p.open()):
  for value in line.values():
   if value and len(value)>5:assert not any(value.casefold() in r['name'].casefold() for r in rows('vendors.csv'))
print('PASS: canonical address, material surface/template, series, MATNR and vendor-root exclusions')
expected=['pair_id','left_id','right_id','left_text','right_text','is_match','difficulty','split']
for file in ['person_pairs.csv','address_pairs.csv','vendor_pairs.csv','material_pairs.csv','company_pairs.csv']:
 assert next(csv.reader((D/file).open()))==expected
assert next(csv.reader((D/'customers.csv').open()))==['record_id','person','company','street','unit','postal_code','city','country','email','phone','vat','iban','split','language']
for r in rows('pair_cases.csv'):
 assert r['language'] in ['EN','DE'] and r['report_only'] in ['true','false']
# Required, explicitly shared engineering vocabulary is not treated as an entity.
assert len({r['family_id'] for r in rows('materials.csv')})==24
assert len({json.dumps(r['golden_copy'],sort_keys=True) for r in json.loads((S/'gleif_acquisition.json').read_text())})==1
import sys
if '--damage-tests' in sys.argv:
 probes=[('vendor_pairs.csv','is_match','false'),('kind_pairs.csv','expected_score','null'),('record_edge_contracts.csv','expected_status','WRONG'),('customers.csv','phone','INVALID')]
 for file,column,bad in probes:
  path=D/file;before=path.read_bytes();data=rows(file);data[0][column]=bad
  try:
   with path.open('w',newline='') as f:
    w=csv.DictWriter(f,fieldnames=data[0],lineterminator='\n');w.writeheader();w.writerows(data)
   result=subprocess.run([sys.executable,str(Path(__file__).resolve())],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
   assert result.returncode!=0,('damage not detected',file)
  finally:path.write_bytes(before)
 print('PASS: red/green damaged-label, KIND, edge-contract and invalid-phone probes')
for r in rows('material_pairs.csv'):
 def spec(text):
  return tuple(re.search(pattern,text,re.I).group(1).upper() for pattern in [r'DN(\d+)',r'PN(\d+)',r'L(\d+)\s*mm',r'(1\.\d{4})',r'(EPDM|PTFE)'])
 left,right=spec(r['left_text']),spec(r['right_text'])
 differences=[i for i in range(5) if left[i]!=right[i]]
 if r['is_match']=='true' or r['difficulty']=='family':assert not differences
 else:assert differences==[['DN','PN','size','grade','elastomer'].index(r['difficulty'])]
for r in rows('columns.csv'):
 if r['column'].startswith('expected_') or r['column'] in ['is_match','report_only','family_id','template_id']:assert r['role']=='label'
print('PASS: independent material specification normalization and input/label separation')
assert hashlib.sha256((S/'frozen_alias_rule.py').read_bytes()).hexdigest()=='7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511'
for r in json.loads((S/'gleif_acquisition.json').read_text()):
 assert hashlib.sha256((S/r['snapshot']).read_bytes()).hexdigest()==r['snapshot_sha256']
for r in json.loads((S/'exclusion_source_provenance.json').read_text()):
 assert hashlib.sha256((ROOT/r['local_path']).read_bytes()).hexdigest()==r['sha256']
print('PASS: unchanged frozen alias rule and pinned source hashes')
reserved={(r['entity_domain'],r['entity_id']) for r in rows('exclusions.csv')}
for r in rows('kind_pairs.csv')+rows('record_edge_contracts.csv'):assert ('contract_probe',r['pair_id']) in reserved
for r in rows('pair_cases.csv'):
 if r['pair_id'].startswith('H6M'):assert ('material_template',r['template_id']) in reserved
assert sum(domain=='vendor_root' for domain,key in reserved)==20
print('PASS: every secondary probe and material template explicitly reserved')
for r in rows('exclusions.csv'):
 assert r['seed']==('202612190701' if r['entity_domain'] in ['customer','address'] else '202612190702')
oldseeds={r['seed'] for r in csv.DictReader((S/'excluded_dev3_seeds.csv').open())}|{'719384620571','817263940521'}
assert not oldseeds & {r['seed'] for r in rows('seeds.csv')}
print('PASS: fresh seeds and exact generation-seed attribution')
newids={r['entity_id'] for r in rows('exclusions.csv')}|set(customers)|set(vtruth)
for p in (ROOT/'test/data/text').glob('*.csv'):
 with p.open() as stream:
  for r in csv.DictReader(stream):
   assert not {r.get(k,'') for k in ['entity_id','record_id','material_no']}&newids
for p in (ROOT/'test/data/text').glob('vendors*.csv'):
 previous=list(csv.DictReader(p.open()))
 assert not {r.get('name','').casefold() for r in previous}&{r['name'].casefold() for r in rows('vendors.csv')}
print('PASS: all earlier root fixture identities and vendor surfaces disjoint')
assert sum(bool(r['phone']) for r in customers.values())==1050
assert sum(not r['email'] for r in customers.values())==300
assert sum(not r['unit'] for r in customers.values())==900
for lang in ['EN','DE']:
 for typ in ['changed_email','changed_phone']:
  assert any(r['difficulty']==typ and meta[r['pair_id']]['language']==lang for r in rows('customer_pairs.csv'))
print('PASS: missingness and changed-contact support in both languages')
