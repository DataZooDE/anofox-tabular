# /// script
# dependencies = ["phonenumbers==9.0.43"]
# ///
import csv,hashlib,json,subprocess,sys
from pathlib import Path
import phonenumbers
ROOT=Path(__file__).resolve().parents[3];D=ROOT/'test/data/text/match_heldout8';S=ROOT/'tools/text_fixtures/sources/match_heldout8'
def rows(f):return list(csv.DictReader((D/f).open()))
meta={r['pair_id']:r for r in rows('pair_cases.csv')}
for file,pos,neg in [('vendor_pairs.csv',100,300),('person_pairs.csv',200,600),('address_pairs.csv',200,600),('customer_pairs.csv',200,600),('material_pairs.csv',240,720)]:
 data=rows(file)
 for lang in ['EN','DE']:
  rs=[r for r in data if meta[r['pair_id']]['language']==lang and meta[r['pair_id']]['report_only']=='false']
  assert sum(r['is_match']=='true' for r in rs)==pos,(file,lang,'positive')
  assert sum(r['is_match']=='false' for r in rs)==neg,(file,lang,'negative')
  if file=='person_pairs.csv':assert not any(r['is_match']=='false' and r['left_text'].casefold()==r['right_text'].casefold() for r in rs)
 assert len({r['pair_id'] for r in data})==len(data)
for r in rows('company_cases.csv'):assert r['report_only']=='true' and meta[r['pair_id']]['report_only']=='true'
for lang in ['EN','DE']:
 for typ in ['different_kind','equal_kind','missing_kind']:
  rs=[r for r in rows('kind_pairs.csv') if r['language']==lang and r['cohort']==typ];assert len(rs)==40 and len({r['family_id'] for r in rs})>=20
 for typ in 'abcdefgh':
  rs=[r for r in rows('record_edge_contracts.csv') if r['language']==lang and r['contract']==typ];assert len(rs)==10
  for r in rs:assert r['expected_score']==('null' if typ in 'bcdg' else '0' if typ=='e' else 'ordinary')
assert phonenumbers.__version__=='9.0.43'
for r in rows('customers.csv'):
 if r['phone']:assert phonenumbers.is_valid_number_for_region(phonenumbers.parse(r['phone'],r['country']),r['country'])
oldids=set()
for p in S.glob('excluded_*exclusions.csv'):oldids.update(r['entity_id'] for r in csv.DictReader(p.open()))
assert not oldids & {r['entity_id'] for r in rows('exclusions.csv')}
oldtemplates=set((S/'excluded_heldout6_template_hashes.txt').read_text().splitlines())
assert not oldtemplates & {r['template_id'] for r in rows('pair_cases.csv')}
for p in list(D.iterdir())+list(S.iterdir()):
 if p.is_file():assert p.stat().st_size<2000000,p
for file in ['person_pairs.csv','address_pairs.csv','material_pairs.csv','company_pairs.csv','vendor_pairs.csv']:
 assert next(csv.reader((D/file).open()))==['pair_id','left_id','right_id','left_text','right_text','is_match','difficulty','split']
assert len(list(csv.reader((D/'record_report_headerless.csv').open())))==len(rows('customers.csv'))
if '--damage-tests' in sys.argv:
 for file,column,bad in [('vendor_pairs.csv','is_match','false'),('company_cases.csv','report_only','false'),('customers.csv','phone','invalid'),('record_edge_contracts.csv','expected_score','bad'),('vendor_pairs.csv','unexpected','x'),('exclusions.csv','entity_id',next(iter(oldids)))]:
  p=D/file;original=p.read_bytes();data=rows(file);data[0][column]=bad
  try:
   with p.open('w',newline='') as f:w=csv.DictWriter(f,fieldnames=data[0],lineterminator='\n');w.writeheader();w.writerows(data)
   result=subprocess.run([sys.executable,__file__],stdout=subprocess.PIPE,stderr=subprocess.STDOUT);assert result.returncode!=0,file
  finally:p.write_bytes(original)
print('PASS: support, eligibility, contracts, phones, schema, exclusions and file sizes')

oldsurfaces=set((S/'excluded_heldout6_surface_hashes.txt').read_text().splitlines())
for file in ['person_pairs.csv','address_pairs.csv','vendor_pairs.csv','material_pairs.csv','company_pairs.csv']:
 for r in rows(file):
  for k in ['left_text','right_text']:assert hashlib.sha256(r[k].casefold().encode()).hexdigest() not in oldsurfaces,(file,'surface overlap')
prior_names=set((S/'excluded_prior_gleif_name_hashes.txt').read_text().splitlines())
for p in S.glob('gleif_candidates_*.jsonl'):
 for line in p.read_text().splitlines():
  r=json.loads(line)
  assert all(hashlib.sha256(n.casefold().encode()).hexdigest() not in prior_names for n in [r['legal_name']]+[a['name'] for a in r['other_names']])
for file in ['vendor_pairs.csv','customer_pairs.csv']:
 truth={r['record_id']:r['entity_id'] for r in rows('vendors_truth.csv' if file.startswith('vendor') else 'customers_truth.csv')}
 for r in rows(file):assert (truth[r['left_id']]==truth[r['right_id']])==(r['is_match']=='true')
for link,n in [('visible_link',100),('no_visible_link',60)]:
 cs=[r for r in rows('company_cases.csv') if r['cohort']==link];pairs={r['pair_id']:r for r in rows('company_pairs.csv')}
 assert len(cs)==4*n and sum(pairs[r['pair_id']]['is_match']=='true' for r in cs)==n
 assert all(r['actual_visible_link']==link for r in cs)
for lang in ['EN','DE']:
 main=[r for r in rows('material_pairs.csv') if meta[r['pair_id']]['language']==lang and meta[r['pair_id']]['report_only']=='false']
 for conflict in ['DN','PN','size','grade','elastomer']:assert sum(r['difficulty']==conflict for r in main)>=40
 assert sum(meta[r['pair_id']]['language']==lang and r['difficulty']=='cross_language' for r in rows('material_pairs.csv'))==100
 assert sum(meta[r['pair_id']]['language']==lang and r['difficulty']=='different_unit' for r in rows('address_pairs.csv'))>=40
for source in ['excluded_dev3_material_text_families.csv','excluded_heldout6_materials.csv']:
 oldseries={r.get('series','') for r in csv.DictReader((S/source).open())}
 assert not oldseries & {r['series'] for r in rows('materials.csv')}
assert list(csv.reader((D/'record_report_explicit.csv').open()))[1:]==list(csv.reader((D/'record_report_headerless.csv').open()))
print('PASS: public source names, gold identities, source cohorts, conflict slices and report modes')
roots={r['entity_id'] for r in rows('exclusions.csv') if r['entity_domain']=='vendor_root'}
for p in (ROOT/'tools/text_fixtures/vocab').glob('*vendor_roots.csv'):
 for r in csv.DictReader(p.open()):assert not roots & set(r.values())
oldfamilies=list(csv.DictReader((S/'excluded_heldout6_material_families.csv').open()))
for r in rows('material_families.csv'):
 assert all(r['canonical_en'].casefold()!=o['canonical_en'].casefold() and r['canonical_de'].casefold()!=o['canonical_de'].casefold() for o in oldfamilies)
old_material_surfaces=set((S/'excluded_dev3_material_surface_hashes.txt').read_text().splitlines())
import re
for r in rows('material_pairs.csv'):
 for k in ['left_text','right_text']:assert hashlib.sha256(re.sub(r'\d+','#',r[k]).casefold().encode()).hexdigest() not in old_material_surfaces
for lang in ['EN','DE']:
 assert any(r['language']==lang and r['phone'] and not r['phone'].startswith('+') for r in rows('customers.csv'))
seals=json.loads((S/'seal_aliases_provenance.json').read_text());assert hashlib.sha256((S/'seal_aliases.csv').read_bytes()).hexdigest()==seals['sha256']
for r in json.loads((S/'gleif_acquisition.json').read_text()):assert hashlib.sha256((S/r['snapshot']).read_bytes()).hexdigest()==r['snapshot_sha256']
print('PASS: authored roots/families, dev material surfaces, national phones and source hashes')

provenance=json.loads((S/'alias_rule_provenance.json').read_text())
assert hashlib.sha256((S/'frozen_alias_rule.py').read_bytes()).hexdigest()==provenance['sha256']
for lang in ['EN','DE']:
 for typ in 'abcdefgh':
  for r in rows('record_edge_contracts.csv'):
   if r['language']!=lang or r['contract']!=typ:continue
   usable=int(bool(r['left_name'] and r['right_name']))+int(bool(r['left_email'] and r['right_email'] and r['right_email']!='invalid@@'))
   assert r['expected_status']==('ok' if usable>=2 else 'insufficient')
   assert r['expected_kind_conflict']==str(typ in 'de').lower()
   assert r['compare_without_kind']==str(typ=='h').lower()
print('PASS: independent edge-field eligibility and immutable alias split rule')
olddevsurfaces=set((S/'excluded_dev3_all_surface_hashes.txt').read_text().splitlines())
olddevtemplates=set((S/'excluded_dev3_all_template_hashes.txt').read_text().splitlines())
assert not olddevtemplates & {r['template_id'] for r in rows('pair_cases.csv')}
for file in ['person_pairs.csv','address_pairs.csv','material_pairs.csv','vendor_pairs.csv','company_pairs.csv']:
 for r in rows(file):
  for k in ['left_text','right_text']:assert hashlib.sha256(r[k].casefold().encode()).hexdigest() not in olddevsurfaces,(file,'dev surface')
print('PASS: full dev-v3 pair surface and template exclusions')
canonical=lambda r:tuple(r.get(k,'').casefold() for k in ['country','street','unit','postal_code','city'])
newaddresses={canonical(r) for r in rows('customer_entities.csv')}
for f in ['excluded_dev3_customer_entities.csv','excluded_heldout6_customer_entities.csv']:
 assert not newaddresses & {canonical(r) for r in csv.DictReader((S/f).open())}
assert not {r['seed'] for r in rows('seeds.csv')} & {'719384620571','817263940521'}
for f in ['excluded_dev3_seeds.csv','excluded_heldout6_seeds.csv']:
 assert not {r['seed'] for r in rows('seeds.csv')} & {r['seed'] for r in csv.DictReader((S/f).open())}
for r in rows('surface_audit.csv'):assert int(r['rows'])==int(r['positives'])+int(r['negatives']) and int(r['templates'])<=int(r['rows'])
print('PASS: canonical address/seed disjointness and surface-support accounting')
for prefix in ['dev3','heldout6','heldout7']:
 for p in S.glob('excluded_'+prefix+'*surface_hashes.txt'):
  old=set(p.read_text().splitlines())
  for file in ['person_pairs.csv','address_pairs.csv','vendor_pairs.csv','material_pairs.csv','company_pairs.csv']:
   for r in rows(file):
    for key in ['left_text','right_text']:assert hashlib.sha256(r[key].casefold().encode()).hexdigest() not in old,(p,file,r['pair_id'])
 for p in S.glob('excluded_'+prefix+'*template_hashes.txt'):
  assert not set(p.read_text().splitlines()) & {r['template_id'] for r in rows('pair_cases.csv')},p
 for p in S.glob('excluded_'+prefix+'_seeds.csv'):
  assert not {r['seed'] for r in csv.DictReader(p.open())} & {r['seed'] for r in rows('seeds.csv')}
for r in rows('material_families.csv'):
 for p in S.glob('excluded_*material_families.csv'):
  for old in csv.DictReader(p.open()):
   assert r['canonical_en'].casefold()!=old['canonical_en'].casefold()
   assert r['canonical_de'].casefold()!=old['canonical_de'].casefold()
assert {r['pair_id'] for r in rows('material_pairs.csv') if meta[r['pair_id']]['report_only']=='false'} <= {r['pair_id'] for r in rows('surface_cases.csv')}
print('PASS: heldout8 prior-population disjointness and gated material slice coverage')
# Compare every inherited table header with its frozen predecessor schema.
for p in sorted(D.glob('*.csv')):
 if p.name in ['pair_slices.csv','record_report_headerless.csv']:continue
 prior=subprocess.run(['git','show','123baaa:test/data/text/match_heldout7/'+p.name],capture_output=True,check=True)
 assert next(csv.reader(prior.stdout.decode().splitlines()))==next(csv.reader(p.open())),p.name
slices=rows('pair_slices.csv')
assert len({r['pair_id'] for r in slices})==len(slices)
assert {r['pair_id'] for r in slices}==set(meta)|{r['pair_id'] for r in rows('kind_pairs.csv')+rows('record_edge_contracts.csv')}
print('PASS: every inherited schema and complete unique slice labels')
from surface_shapes import present
surface_pairs={r['pair_id']:r for file in ['material_pairs.csv','address_pairs.csv'] for r in rows(file)}
failures=[(r['pair_id'],r['surface_family']) for r in rows('surface_cases.csv') if not present(r['surface_family'],surface_pairs[r['pair_id']])]
assert not failures,('missing defining shapes',len(failures),failures[:20])
print('PASS: defining shape present in EVERY pair of EVERY surface slice')
# Empty text must never satisfy a slice, including any newly introduced label.
for label in {r['surface_family'] for r in rows('surface_cases.csv')}:
 assert not present(label,dict(left_text='',right_text='')),label
if '--damage-tests' in sys.argv:
 p=D/'material_pairs.csv';original=p.read_bytes();data=rows(p.name)
 target=next(r['pair_id'] for r in rows('surface_cases.csv') if r['surface_family']=='seal_hardness')
 for r in data:
  if r['pair_id']==target:
   for key in ['left_text','right_text']:r[key]=re.sub(r'Viton75|FKM75','EPDM',r[key],flags=re.I)
 try:
  with p.open('w',newline='') as f:
   w=csv.DictWriter(f,fieldnames=data[0],lineterminator='\n');w.writeheader();w.writerows(data)
  result=subprocess.run([sys.executable,__file__],capture_output=True,text=True)
  assert result.returncode!=0 and 'missing defining shapes' in result.stderr,result.stderr
 finally:p.write_bytes(original)
 print('PASS: damaged seal surface rejected by shape check; original restored')
# Verify that adding a surface control did not erase the gated negative truth.
patterns={'DN':r'\bDN\s*(\d+)', 'PN':r'\bPN\s*(\d+)', 'size':r'(?:\bL\s*)?(\d+)\s*mm', 'grade':r'\b(1\.\d{4})\b'}
for r in rows('material_pairs.csv'):
 if r['is_match']!='false' or meta[r['pair_id']]['report_only']!='false':continue
 typ=r['difficulty'];a,b=r['left_text'],r['right_text']
 if typ in patterns:
  x=re.search(patterns[typ],a,re.I);y=re.search(patterns[typ],b,re.I)
  assert x and y and x[1]!=y[1],('erased negative',r['pair_id'],typ)
 elif typ=='elastomer':assert re.search(r'\bEPDM\b',a,re.I) and re.search(r'\bPTFE\b',b,re.I)
 elif typ=='family':assert present('product_and_series_conflict',r)
 else:raise AssertionError(('undefined negative truth',typ))
for r in rows('surface_cases.csv'):
 if r['surface_family']=='spelled_out_vs_abbreviation_seal_negative':
  assert r['report_only']=='true' and meta[r['pair_id']]['report_only']=='true'
print('PASS: strict negative differences preserved and spelled-out seal conflicts report-only')
