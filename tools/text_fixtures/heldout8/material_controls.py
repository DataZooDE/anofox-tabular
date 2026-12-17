# Executed within generate.py after inherited enrichment, before audit emission.
control_spec=__import__('runpy').run_path(str(ROOT/'tools/text_fixtures/heldout8/controls.py'))
controls=control_spec['CONTROLS']
met={r['pair_id']:r for r in metadata}
for lang in ['EN','DE']:
 met={r["pair_id"]:r for r in metadata}
 gated=[r for r in mp if met[r['pair_id']]['language']==lang and met[r['pair_id']]['report_only']=='false']
 schedule=[controls[i%len(controls)] for i in range(len(gated))]
 seal_shapes={'seal_spelled_out','seal_spelled_out_hyphen','seal_hardness','nitrile_trade_name'}
 # Move seal shapes off seal-conflict rows, preserving slice counts and truth.
 for i,r in enumerate(gated):
  if r['difficulty']=='elastomer' and schedule[i][0] in seal_shapes:
   j=next(j for j in range(len(gated)) if gated[j]['difficulty'] not in ['elastomer','family'] and schedule[j][0] not in seal_shapes)
   schedule[i],schedule[j]=schedule[j],schedule[i]
 for i,r in enumerate(gated):
  typ,a,b=schedule[i]
  # Append controlled context equally on conflicts; independently generated
  # DN/PN/length/grade/seal/family differences remain the truth source.
  if typ in ['masked_code','slash_code_conflict','multiple_code_disjoint'] and r['is_match']=='true':b=a
  if r['difficulty']=='family':
   typ='product_and_series_conflict';a=b=''
  if typ in ['hyphen_code','underscore_code','equal_code','missing_code','multiple_code_shared','multiple_code_disjoint','masked_code','slash_code_conflict','dimension_as_code','decimal_thread']:
   for key in ['left_text','right_text']:r[key]=re.sub(r'ZEFYR[A-Z]', '', r[key],flags=re.I)
  if typ.startswith('seal_') or typ=='nitrile_trade_name':
   if r['difficulty']!='elastomer':
    for key,value in [('left_text',a),('right_text',b)]:
     r[key]=re.sub(r'EPDM|Ethylen-Propylen-Dien-Kautschuk|ethylene propylene diene rubber',value,r[key],flags=re.I)
  elif typ in ['single_length','uppercase_lowercase_mm']:
   r['right_text']=re.sub(r'L(\d+)\s*mm',r'\1 mm',r['right_text'],flags=re.I)
  else:
   if a:r['left_text']+=' '+a
   if b:r['right_text']+=' '+b
  if lang=='DE' and i%2==0:
   for key in ['left_text','right_text']:r[key]=r[key].upper().replace('MM','mm')
   typ+='__uppercase_lowercase_mm'
  surface_cases.append(dict(pair_id=r['pair_id'],surface_family=typ,report_only='false'))
 for i in range(24):
  base=material(i,0,lang);pid=f'H8SPELLNEG{lang}{i:02}'
  p=pair(pid,pid+'L',pid+'R',base.replace('EPDM','Ethylene Propylene Diene Rubber'),base.replace('EPDM','NBR'),False,'spelled_out_vs_abbreviation_seal_negative',lang,'h8_equipment_'+str(i),True)
  mp.append(p);surface_cases.append(dict(pair_id=pid,surface_family='spelled_out_vs_abbreviation_seal_negative',report_only='true'))
for r in mp:
 m=next(x for x in metadata if x['pair_id']==r['pair_id'])
 m['template_id']=hashlib.sha256((re.sub(r'\d+','#',r['left_text'])+'\t'+re.sub(r'\d+','#',r['right_text'])).encode()).hexdigest()
write('material_pairs.csv',mp);write('surface_cases.csv',surface_cases)
