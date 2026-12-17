# Executed by the generation driver; fixture vocabulary only, never matcher code.
met={r['pair_id']:r for r in metadata}
# Preserve excluded person examples, then replenish distinct eligible negatives.
for lang in ['EN','DE']:
 met={r['pair_id']:r for r in metadata}
 excluded=[r for r in pp if met[r['pair_id']]['language']==lang and r['is_match']=='false' and r['left_text'].casefold()==r['right_text'].casefold()]
 for r in excluded:met[r['pair_id']]['report_only']='true';r['difficulty']='same_name_different_person'
 existing={(r['left_id'],r['right_id']) for r in pp}
 canonical=[r for r in customers if r['language']==lang and cases[r['record_id']]['variant']=='0']
 candidates=ordered([(a,b) for a,b in itertools.combinations(canonical,2) if a['person'].casefold()!=b['person'].casefold() and (a['record_id'],b['record_id']) not in existing],lambda ab:ab[0]['record_id']+ab[1]['record_id'])
 for i,(a,b) in enumerate(candidates[:len(excluded)]):pp.append(pair(f'H8PR{lang}{i:04}',a['record_id'],b['record_id'],a['person'],b['person'],False,'replenished_distinct_person',lang,'person_replenishment'))
write('person_pairs.csv',pp)
# Enrich positive and negative address surfaces while retaining gold identities.
surface_cases=[]
for i,r in enumerate(ap):
 lang=met[r['pair_id']]['language'];a=byid[r['left_id']];b=byid[r['right_id']]
 style=i%7
 def formatted(x):
  street=x['street'];unit=x['unit']
  if lang=='EN' and style%2==0:
   m=re.match(r'(.*) (\d+)$',street)
   if m:street=m[2]+' '+m[1]
  if style==1:street=street.replace('Street','St.').replace('straße','str.')
  label=['','Flat ' if lang=='EN' else 'Whg ','Apt ' if lang=='EN' else 'App ','Unit ','OG ','','EG '][style]
  u=(unit+' OG' if style==5 else label+unit) if unit else ''
  return ', '.join(v for v in [street,u,x['postal_code'],x['city'],x['country']] if v)
 r['left_text']=formatted(a);r['right_text']=formatted(b)
 surface_cases.append(dict(pair_id=r['pair_id'],surface_family=['bare_unit','abbreviated_street','apartment','labelled_unit','floor_prefix','floor_suffix','ground_floor'][style],report_only=met[r['pair_id']]['report_only']))
# A rendering style is a slice only when its visible shape exists.
from surface_shapes import present
address_by_id={r['pair_id']:r for r in ap}
for surface in surface_cases:
 if not present(surface['surface_family'],address_by_id[surface['pair_id']]):
  surface['surface_family']='ordinary_address'
# Explicit synthetic address controls; always reported separately, no changed floors.
for lang in ['EN','DE']:
 for typ in ['matching_unit','missing_unit','different_street','different_house','different_postcode','bare_postcode']:
  for i in range(10):
   street='Copperwillow Street' if lang=='EN' else 'Wacholderbogenstraße';city='Bristol' if lang=='EN' else 'Bonn';post='BS1 4ST' if lang=='EN' else '53111'
   left=f'{street} {31+i}, '+('Flat ' if lang=='EN' else 'Whg ')+f'{i+1}, {post} {city}'
   right=left;good=typ not in ['different_street','different_house','different_postcode']
   if typ=='different_street':right=right.replace(street,'Copperglass Road' if lang=='EN' else 'Wacholderquellstraße')
   if typ=='different_house':right=right.replace(str(31+i),str(131+i),1)
   if typ=='different_postcode':right=right.replace(post,'BS8 1TH' if lang=='EN' else '53113')
   if typ=='missing_unit':right=re.sub(r', (Flat|Whg) \d+,',',',right)
   if typ=='bare_postcode':right=right.replace(post+' '+city,post)
   pid=f'H8AC{lang}{typ}{i}';ap.append(pair(pid,pid+'L',pid+'R',left,right,good,typ,lang,'address_control_'+typ,True));reserve('secondary_address',pid,left+' | '+right)
   surface_cases.append(dict(pair_id=pid,surface_family=typ,report_only='true'))
write('address_pairs.csv',ap)
# Equivalent length and seal spelling also occur in eligible positive pairs.
for i,r in enumerate(mp):
 if r['difficulty']=='duplicate':
  if i%2==0:r['right_text']=re.sub(r'L(\d+)\s*mm',r'\1 mm',r['right_text'],flags=re.I)
  if i%3==0:r['right_text']=re.sub('EPDM','Ethylen-Propylen-Dien-Kautschuk' if met[r['pair_id']]['language']=='DE' else 'ethylene propylene diene rubber',r['right_text'],flags=re.I)
# Material controls are semantic equivalents/conflicts chosen a priori.
aliases=list(csv.DictReader((S/'seal_aliases.csv').open()))
for lang in ['EN','DE']:
 for f in range(24):
  prefix=families[f][lang=='EN']+' ZEFYR'+chr(65+f)
  forms=[('length','L200mm','200 mm',True),('diameter','Ø25 mm','Durchmesser 25 mm' if lang=='DE' else 'diameter 25 mm',True),('inch_fraction','1/2 inch','0.5 inch',True),('width_height','B20×H30 mm','B 20,0 x H 30,0 mm' if lang=='DE' else 'B 20.0 x H 30.0 mm',True),('absent_one_side','L200mm','',True),('ambiguous_multiple','L200mm / L300mm','L200mm',False)]
  for typ,a,b,good in forms:
   pid=f'H8MC{lang}{f:02}{typ}';mp.append(pair(pid,pid+'L',pid+'R',prefix+' '+a,prefix+' '+b,good,typ,lang,'h8_equipment_'+str(f),True));surface_cases.append(dict(pair_id=pid,surface_family=typ,report_only='true'));reserve('material_control',pid,prefix+' '+a+' | '+b)
 for i,a in enumerate(x for x in aliases if x['language']==lang):
  f=i%24;prefix=families[f][lang=='EN']+' ZEFYR'+chr(65+f)+' '+('Dichtung ' if lang=='DE' else 'seal ')
  pid=f'H8SEAL{lang}{i:03}';mp.append(pair(pid,pid+'L',pid+'R',prefix+a['abbreviation'],prefix+a['alias'],True,'seal_alias',lang,'seal_'+a['abbreviation'],True));surface_cases.append(dict(pair_id=pid,surface_family='seal_'+a['abbreviation'],report_only='true'));reserve('material_control',pid,prefix+a['abbreviation']+' | '+a['alias'])
write('material_pairs.csv',mp);write('surface_cases.csv',surface_cases)
for r in metadata:
 for p in pp+ap+mp:
  if p['pair_id']==r['pair_id']:
   r['template_id']=hashlib.sha256((re.sub(r'\d+','#',p['left_text'])+'\t'+re.sub(r'\d+','#',p['right_text'])).encode()).hexdigest();break
# Two lossless record export modes for explicit-header and header-less reports.
fields=list(customers[0]);write('record_report_explicit.csv',customers)
with (D/'record_report_headerless.csv').open('w',newline='') as stream:csv.writer(stream,lineterminator='\n').writerows([r[k] for k in fields] for r in customers)
write('record_report_schema.csv',[dict(ordinal=i+1,column=k) for i,k in enumerate(fields)])
