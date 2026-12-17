# /// script
# dependencies = ["phonenumbers==9.0.43"]
# ///
"""Offline heldout8 fixture construction. No scoring or implementation imports."""
import sys
sys.dont_write_bytecode=True
import csv,hashlib,importlib.util,itertools,json,re,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]; D=ROOT/'test/data/text/match_heldout8'; S=ROOT/'tools/text_fixtures/sources/match_heldout8'
SEED='202612220802'
def read(name):return list(csv.DictReader((D/name).open()))
def write(name,rows,fields=None):
 rows=list(rows)
 with (D/name).open('w',newline='') as f:
  w=csv.DictWriter(f,fieldnames=fields or list(rows[0]),lineterminator='\n');w.writeheader();w.writerows(rows)
def h(s):return hashlib.sha256((SEED+'/'+str(s)).encode()).hexdigest()
def ordered(rows,key):return sorted(rows,key=lambda x:h(key(x)))
ledger=[]; metadata=[]
def reserve(domain,key,source):ledger.append(dict(entity_domain=domain,entity_id=key,seed='202612220801' if domain in ['customer','address'] else SEED,source_key=source))
def pair(pid,a,b,at,bt,match,diff,lang,family,report=False):
 metadata.append(dict(pair_id=pid,language=lang,family_id=family,template_id=hashlib.sha256((re.sub(r'\d+','#',at)+'\t'+re.sub(r'\d+','#',bt)).encode()).hexdigest(),report_only=str(report).lower()))
 return dict(pair_id=pid,left_id=a,right_id=b,left_text=at,right_text=bt,is_match=str(match).lower(),difficulty=diff,split='heldout8')
subprocess.run(['duckdb','-no-agent'],input=(ROOT/'tools/text_fixtures/heldout8/customers.sql').read_bytes(),cwd=ROOT,check=True)
# Reserve a fresh compound-surname population and non-overlapping house range.
for filename in ['customers.csv','customer_entities.csv']:
 records=read(filename)
 for r in records:
  r['person']+=' '+('Wacholderfels' if r['country']=='DE' else 'Copperheath')
  r['street']=('Wacholderfels-' if r['country']=='DE' else 'Copperheath ')+r['street']
  r['street']=re.sub(r'(\d+)$',lambda m:str(int(m[1])+400),r['street'])
 write(filename,records)
customers=read('customers.csv'); cases={r['record_id']:r for r in read('customer_cases.csv')}; byid={r['record_id']:r for r in customers}
entities=read('customer_entities.csv')
for e in entities:
 reserve('customer',e['entity_id'],e['source_row']);reserve('address',e['address_entity_id'],e['street']+'|'+e['unit']+'|'+e['postal_code'])
cp=[]; pp=[]; ap=[]
for lang in ['EN','DE']:
 rs=[r for r in customers if r['language']==lang]; groups={}
 for r in rs:groups.setdefault(cases[r['record_id']]['entity_id'],[]).append(r)
 positives=[tuple(v) for v in groups.values() if len(v)==2]
 canonical=[r for r in rs if cases[r['record_id']]['variant']=='0']
 negatives=[(a,b) for a,b in itertools.combinations(canonical,2) if cases[a['record_id']]['address_entity_id']!=cases[b['record_id']]['address_entity_id']]
 def priority(ab):
  a,b=ab; ca,cb=cases[a['record_id']],cases[b['record_id']]
  sameunit=ca['challenge']=='same_address_different_unit' and int(ca['source_row'])//2==int(cb['source_row'])//2
  sameperson=a['person']==b['person']; family=a['street']==b['street']
  return (0 if sameunit else 1 if sameperson else 2 if family else 3,h(a['record_id']+b['record_id']))
 negatives=sorted(negatives,key=priority)[:600]
 assert len(positives)==200 and len(negatives)==600
 for i,(a,b) in enumerate(positives+negatives):
  good=i<200; ca,cb=cases[a['record_id']],cases[b['record_id']]
  difficulty='duplicate' if good else 'different_person'
  if not good and a['street']==b['street'] and a['unit'] and b['unit'] and a['unit']!=b['unit']:difficulty='different_unit'
  elif not good and a['person']==b['person']:difficulty='same_name_different_person'
  elif good and a['email'] and b['email'] and a['email']!=b['email']:difficulty='changed_email'
  elif good and a['phone'] and b['phone'] and ca['phone_changed']!=cb['phone_changed']:difficulty='changed_phone'
  pid='H8C'+lang+str(i).zfill(4)
  cp.append(dict(pair_id=pid,left_id=a['record_id'],right_id=b['record_id'],is_match=str(good).lower(),difficulty=difficulty,split='heldout8'))
  metadata.append(dict(pair_id=pid,language=lang,family_id='customer_'+ca['challenge'],template_id=h(ca['noise']+'|'+cb['noise']+'|'+difficulty),report_only='false'))
  pp.append(pair('H8P'+lang+str(i).zfill(4),a['record_id'],b['record_id'],a['person'],b['person'],good,difficulty,lang,'person_'+ca['noise']))
  addr=lambda r:', '.join(r[k] for k in ['street','unit','postal_code','city','country'] if r[k])
  ap.append(pair('H8A'+lang+str(i).zfill(4),a['record_id'],b['record_id'],addr(a),addr(b),good,difficulty,lang,'address_'+ca['challenge']))
write('customer_pairs.csv',cp);write('person_pairs.csv',pp);write('address_pairs.csv',ap)
# Fresh authored company roots; paired neighbours are separate businesses.
roots_de=['Erlenkuppe', 'Föhrenhafen', 'Zinnbach', 'Distelwarte', 'Ulmenklamm', 'Berglärche', 'Sonnenried', 'Torffurt', 'Zirbelbogen', 'Eschenzoll']
roots_en=['Basaltwharf', 'Elmharbour', 'Tinmarsh', 'Heatherwharf', 'Larchhaven', 'Oakravine', 'Hawthornfen', 'Sedgequay', 'Ashcove', 'Alderflint']
roots_de=[x+'quell' for x in roots_de];roots_en=[x+'brook' for x in roots_en]
vp=[]; vr=[]; vt=[]
for lang,roots in [('DE',roots_de),('EN',roots_en)]:
 for i in range(100):
  root=roots[i//10]+([' Technik',' Handel',' Versorgung',' Anlagen',' Logistik',' Werkstoffe',' Systeme',' Betrieb',' Service',' Fertigung'][i%10] if lang=='DE' else [' Engineering',' Trading',' Supply',' Machinery',' Logistics',' Materials',' Systems',' Operations',' Services',' Manufacturing'][i%10])
  legal=['GmbH','AG','KG','OHG'][i%4] if lang=='DE' else ['Ltd','LLC','Inc','PLC','LLP'][i%5]
  names=[root+' '+legal, root.upper()+' '+legal if i%4==0 else root.replace('Technik','Techn.').replace('Engineering','Eng.')+' '+legal if i%4==1 else root[:3]+root[4]+root[3]+root[5:]+' '+legal if i%4==2 else legal+' '+root]
  others=[root+(' Bau' if lang=='DE' else ' Construction')+' '+legal,roots[(i//10+1)%10]+root[len(roots[i//10]):]+' '+legal,roots[(i//10+5)%10]+(' Kredit' if lang=='DE' else ' Finance')+' '+legal]
  ids=[]
  for j,name in enumerate(names+others):
   rid=f'H8V{lang}{i:03}{j}';eid=f'H8VE{lang}{i:03}{max(0,j-1)}';ids.append(rid)
   vr.append(dict(record_id=rid,name=name,legal_form=legal,country='DE' if lang=='DE' else 'US' if legal in ['LLC','Inc'] else 'GB',language=lang,split='heldout8'));vt.append(dict(record_id=rid,entity_id=eid));reserve('vendor',eid,root)
  for j in range(1,5):vp.append(pair(f'H8VP{lang}{i:03}{j}',ids[0],ids[j],names[0],(names+others)[j],j==1,['','duplicate','similar_root','shared_sector','easy'][j],lang,'vendor_'+str(i%10)))
# Identical authored businesses referenced by several negative pairs share identity.
canonical_names={v['record_id']:v['name'] for v in vr}
for t in vt:
 rid=t['record_id'];canonical=canonical_names[rid[:-1]+'0'] if rid.endswith('1') else canonical_names[rid]
 t['entity_id']='H8VE-'+h(canonical)
ledger[:]=[r for r in ledger if r['entity_domain']!='vendor']
for t in vt:reserve('vendor',t['entity_id'],canonical_names[t['record_id']])
write('vendors.csv',vr);write('vendors_truth.csv',vt);write('vendor_pairs.csv',vp)
# New complete equipment families, excluding the development pump-maker families.
families=[('Schneckenförderer', 'screw conveyor'), ('Becherwerk', 'bucket elevator'), ('Bandwaage', 'belt scale'), ('Rüttelsieb', 'vibrating screen'), ('Zellenradschleuse', 'rotary airlock'), ('Prallmühle', 'impact mill'), ('Kugelmühle', 'ball mill'), ('Walzenbrecher', 'roll crusher'), ('Backenbrecher', 'jaw crusher'), ('Trommeltrockner', 'drum dryer'), ('Schwingförderer', 'vibratory conveyor'), ('Wirbelschichttrockner', 'fluid bed dryer'), ('Paddelmischer', 'paddle mixer'), ('Planetenmischer', 'planetary mixer'), ('Doppelkneter', 'double kneader'), ('Schaufeltrockner', 'paddle dryer'), ('Vakuumkneter', 'vacuum kneader'), ('Granulierteller', 'pelletizing disc'), ('Stranggranulator', 'strand pelletizer'), ('Pulverdosierer', 'powder feeder'), ('Sackentleerer', 'bag unloader'), ('Bigbagstation', 'bulk bag station'), ('Magnettrommel', 'magnetic drum'), ('Wirbelstromabscheider', 'eddy current separator')]
mp=[];mc=[];master={};kp=[];edges=[]
def material(f,n,lang,change=''):
 dn=25+n*5;pn=10+n;size=200+n*25;grade='1.4404';rubber='EPDM'
 if change=='DN':dn+=5
 if change=='PN':pn+=5
 if change=='size':size+=25
 if change=='grade':grade='1.4539'
 if change=='elastomer':rubber='PTFE'
 family=families[f][lang=='EN'];series='ZEFYR'+chr(65+f)
 return f'{family} {series} DN{dn} PN{pn} L{size}mm {grade} {rubber}'
def matid(f,n,change=''):
 key=f'{f}/{n}/{change}';mid=str(876000000+int(h(key)[:10],16)%100000000).zfill(18)
 assert mid not in master or master[mid]['key']==key
 master[mid]=dict(MATNR=mid,key=key,family_id='h8_equipment_'+str(f),series='ZEFYR'+chr(65+f));return mid
for lang in ['DE','EN']:
 for f in range(24):
  fam='h8_equipment_'+str(f);reserve('material_family',fam,' / '.join(families[f]));reserve('series','ZEFYR'+chr(65+f),fam)
  for n in range(10):
   a=material(f,n,lang);mid=matid(f,n);b=a.upper() if n%3==0 else ' '.join(a.split()[1:]+a.split()[:1]) if n%3==1 else a.replace('mm',' MM') if n%4 else a[:2]+a[3]+a[2]+a[4:]
   pid=f'H8M{lang}{f:02}{n}P';mp.append(pair(pid,mid,mid,a,b,True,'duplicate',lang,fam))
   for j,conflict in enumerate(['DN','PN','size','grade','elastomer','family']):
    if n%2!=j%2:continue
    other=(f+1)%24 if conflict=='family' else f
    rid=matid(other,n,'' if conflict=='family' else conflict);text=material(other,n,lang,'' if conflict=='family' else conflict)
    mp.append(pair(f'H8M{lang}{f:02}{n}N{j}',mid,rid,a,text,False,conflict,lang,fam))
 for i in range(100):
  f=i%24;n=i//24
  mp.append(pair(f'H8MX{lang}{i:03}',matid(f,n),matid(f,n),material(f,n,lang),material(f,n,'DE' if lang=='EN' else 'EN'),True,'cross_language',lang,'h8_equipment_'+str(f),True))
 for i in range(120):
  f=i%24;typ=['different_kind','equal_kind','missing_kind'][i//40];name=families[f][lang=='EN'];other=families[(f+1)%24][lang=='EN']
  kp.append(dict(pair_id=f'H8K{lang}{i:03}',language=lang,family_id='h8_equipment_'+str(f),left_name=name,right_name=name,left_email=f'orders{i}@exam.example',right_email=f'orders{i}@exam.example',left_kind=name,right_kind=other if typ=='different_kind' else name if typ=='equal_kind' else '',cohort=typ,expected_status='ok',expected_score='0' if typ=='different_kind' else 'ordinary'))
 for typ in 'abcdefgh':
  for i in range(10):
   name=families[i][lang=='EN'];row=dict(pair_id=f'H8E{lang}{typ}{i}',language=lang,family_id='h8_equipment_'+str(i),contract=typ,left_name=name,right_name=name,left_email=f'edge{i}@exam.example',right_email=f'edge{i}@exam.example',left_kind='',right_kind='')
   if typ in 'bd':row['right_email']=''
   if typ=='c':row['right_name']=row['right_email']=''
   if typ in 'de':row['left_kind']=name;row['right_kind']=families[i+1][lang=='EN']
   if typ=='f':row['left_kind']=name
   if typ=='g':row['right_email']='invalid@@'
   if typ=='h':row['left_kind']=row['right_kind']=name
   row.update(expected_status='insufficient' if typ in 'bcdg' else 'ok',expected_score='null' if typ in 'bcdg' else '0' if typ=='e' else 'ordinary',expected_kind_conflict=str(typ in 'de').lower(),compare_without_kind=str(typ=='h').lower());edges.append(row)
write('material_families.csv',[dict(family_id='h8_equipment_'+str(i),canonical_de=a,canonical_en=b,source_row=i) for i,(a,b) in enumerate(families)]);write('material_pairs.csv',mp);write('materials.csv',master.values());write('kind_pairs.csv',kp);write('record_edge_contracts.csv',edges)
for mid,r in master.items():reserve('material',mid,r['key'])
# Only the unchanged alias classifier is called; no scoring functions execute.
spec=importlib.util.spec_from_file_location('frozen_alias',S/'frozen_alias_rule.py');rule=importlib.util.module_from_spec(spec);spec.loader.exec_module(rule)
source=[json.loads(line) for p in sorted(S.glob('gleif_candidates_*.jsonl')) for line in p.read_text().splitlines()]
old_pair_templates=set().union(*(set(p.read_text().splitlines()) for p in S.glob('excluded_*template_hashes.txt')))
def template_used(a,b):return hashlib.sha256((re.sub(r'\d+','#',a)+'\t'+re.sub(r'\d+','#',b)).encode()).hexdigest() in old_pair_templates
positives={'visible_link':[],'no_visible_link':[]}
for r in source:
 reserve('gleif',r['lei'],f"page:{r['source_page']}:row:{r['source_row']}")
 for alias in r['other_names']:
  if alias['name']!=r['legal_name'] and not template_used(r['legal_name'],alias['name']):
   link=rule.alias_link(r['legal_name'],alias['name']);positives[link].append((r,alias));break
out=[];truth=[]
for link,n in [('visible_link',100),('no_visible_link',60)]:
 candidates=ordered(positives[link],lambda x:x[0]['lei']);assert len(candidates)>=n,(link,len(candidates))
 selected=[]
 for r,alias in candidates:
  negatives=[]
  for candidate in ordered(source,lambda s:r['lei']+s['lei']):
   if candidate['lei']!=r['lei'] and not template_used(r['legal_name'],candidate['legal_name']) and rule.alias_link(r['legal_name'],candidate['legal_name'])==link:
    negatives.append(candidate)
    if len(negatives)==3:break
  if len(negatives)==3:selected.append((r,alias,negatives))
  if len(selected)==n:break
 assert len(selected)==n,('insufficient disjoint alias anchors with cohort-matched negatives',link,len(selected))
 for i,(r,alias,negatives) in enumerate(selected):
  for j,(other,text,relationship) in enumerate([(r,alias['name'],alias['type'])]+[(s,s['legal_name'],'different_entity') for s in negatives]):
   pid=f'H8G{link}{i:03}{j}';out.append(pair(pid,r['lei'],other['lei'],r['legal_name'],text,j==0,relationship,r.get('language','und').upper(),link,True))
   truth.append(dict(pair_id=pid,cohort=link,relationship_source=relationship,left_lei=r['lei'],right_lei=other['lei'],actual_visible_link=rule.alias_link(r['legal_name'],text),report_only='true'))
write('company_pairs.csv',out);write('company_cases.csv',truth)
exec((ROOT/'tools/text_fixtures/heldout8/enrich.py').read_text())
exec((ROOT/'tools/text_fixtures/heldout8/material_controls.py').read_text())
write('pair_cases.csv',metadata)
for root in roots_de+roots_en:reserve('vendor_root',root,'authored vendor root')
for r in kp+edges:reserve('contract_probe',r['pair_id'],json.dumps(r,sort_keys=True))
for m in metadata:
 if m['pair_id'].startswith(('H8M','H8SEAL')):reserve('material_template',m['template_id'],m['family_id'])
unique={(r['entity_domain'],r['entity_id']):r for r in ledger};write('exclusions.csv',[unique[k] for k in sorted(unique)])
write('seeds.csv',[dict(component='customer_generation',seed='202612220801'),dict(component='pair_generation',seed=SEED)])
# Mechanical row/template/family audit, never model metrics.
audit=[]
met={r['pair_id']:r for r in metadata}
for file in ['vendor_pairs.csv','person_pairs.csv','address_pairs.csv','customer_pairs.csv','material_pairs.csv','company_pairs.csv']:
 groups={}
 for r in read(file):
  m=met[r['pair_id']];key=(m['language'],r['is_match'],m['report_only']);groups.setdefault(key,[]).append(m)
 for (lang,match,report),rs in sorted(groups.items()):audit.append(dict(file=file,language=lang,is_match=match,report_only=report,rows=len(rs),templates=len({r['template_id'] for r in rs}),families=len({r['family_id'] for r in rs})))
for file in ['kind_pairs.csv','record_edge_contracts.csv']:
 for lang in ['EN','DE']:
  groups={}
  for r in read(file):
   if r['language']!=lang:continue
   groups.setdefault(r.get('cohort',r.get('contract')),[]).append(r)
  for typ,rs in sorted(groups.items()):
   forms={re.sub(r'\d+','#','|'.join(r[k] for k in ['left_name','right_name','left_email','right_email','left_kind','right_kind'])) for r in rs}
   audit.append(dict(file=file,language=lang,is_match=typ,report_only='contract',rows=len(rs),templates=len(forms),families=len({r['family_id'] for r in rs})))
write('audit.csv',audit)
surface_audit=[]
by_pair={p['pair_id']:p for p in pp+ap+mp}
for surface in sorted({r['surface_family'] for r in surface_cases}):
 for lang in ['EN','DE']:
  rs=[r for r in surface_cases if r['surface_family']==surface and met[r['pair_id']]['language']==lang]
  if rs:surface_audit.append(dict(surface_family=surface,language=lang,rows=len(rs),templates=len({met[r['pair_id']]['template_id'] for r in rs}),positives=sum(by_pair[r['pair_id']]['is_match']=='true' for r in rs),negatives=sum(by_pair[r['pair_id']]['is_match']=='false' for r in rs)))
write('surface_audit.csv',surface_audit)
write('vendor_country_counts.csv',[dict(country=c,is_match=label,pairs=sum(1 for r in vp if next(v for v in vr if v['record_id']==r['left_id'])['country']==c and r['is_match']==label)) for c in ['DE','GB','US'] for label in ['true','false']])
# Complete slice labels stay outside compared inputs.
slices={r['pair_id']:r['surface_family'] for r in surface_cases}
write('pair_slices.csv',[dict(pair_id=r['pair_id'],surface_family=slices.get(r['pair_id'],r['family_id']),report_only=r['report_only'],strict_seal_eligible=str(r['report_only']=='false').lower()) for r in metadata]+[dict(pair_id=r['pair_id'],surface_family=r.get('cohort',r.get('contract')),report_only='false',strict_seal_eligible='false') for r in kp+edges])

# Schema inventory with an explicit input allowlist; provenance never becomes input.
inputs={'customers.csv':{'person','company','street','unit','postal_code','city','country','email','phone','vat','iban'},'vendors.csv':{'name','legal_form'},'kind_pairs.csv':{'left_name','right_name','left_email','right_email','left_kind','right_kind'},'record_edge_contracts.csv':{'left_name','right_name','left_email','right_email','left_kind','right_kind'}}
inputs['record_report_explicit.csv']=inputs['customers.csv'];inputs['record_report_headerless.csv']=inputs['customers.csv']
for file in ['person_pairs.csv','address_pairs.csv','vendor_pairs.csv','material_pairs.csv','company_pairs.csv']:inputs[file]={'left_text','right_text'}
write('columns.csv',[dict(file=p.name,column=c,role='input' if c in inputs.get(p.name,set()) else 'metadata' if c in ['pair_id','record_id','left_id','right_id','language','split'] else 'label') for p in sorted(D.glob('*.csv')) if p.name!='columns.csv' for c in (list(customers[0]) if p.name=='record_report_headerless.csv' else next(csv.reader(p.open())))])
