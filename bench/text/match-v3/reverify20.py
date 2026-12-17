import json,csv,hashlib,types
from pathlib import Path
import numpy as np
import phonenumbers as pn
from practice import load,dump,read,module,token_score
from run17 import embed
from analyze_practice import interval
P=Path(__file__).parent;O=P/'task20';O.mkdir(exist_ok=True);S=Path.home()/'.cache/anofox-text-match-v3';D=Path(__import__('os').environ['MATCH_DATA'])
prior=load(P/'task16/task16-results.json');hashes={**load(S/'task15/input-hashes.json'),**load(S/'task16/input-hashes.json')}
unchanged={n:hashlib.sha256((D/n).read_bytes()).hexdigest()==hashes[n] for n in ('person_pairs.csv','address_pairs.csv','company_pairs.csv','company_link_truth.csv','material_pairs.csv','customer_pairs.csv')};assert all(unchanged.values())
spike=module('spike');rules=spike.load_rules(Path.home()/'Projects/datazoo/anofox-tabular-text-spike/spike/text/round6/scoring_rules.py')
args=types.SimpleNamespace(duckdb=Path.cwd()/'build/release/duckdb',extension=Path.cwd()/'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension')
v=read(D/'vendor_en_pairs.csv');texts=sorted({r[k] for r in v for k in ('left_text','right_text')});stage=S/'task20';stage.mkdir(exist_ok=True);vectors=dict(zip(texts,embed(texts,stage/'vendor-vectors.npz')))
normal=[];cross=[];counts={}
for i,r in enumerate(v):
    a,b=[list(rules.legal_name_tokens(r[k])) for k in ('left_text','right_text')];normal.append(dict(i=i,a=' '.join(a),b=' '.join(b)))
    for t in (a,b):
        while len(t)>1 and t[-1] in rules.LEGAL_TOKENS|rules.LEGAL_ABBREVIATIONS:t.pop()
    counts[i]=(len(a),len(b));cross.extend(dict(i=i,l=j,r=k,a=x,b=y) for j,x in enumerate(a) for k,y in enumerate(b))
dump(stage/'norm.json',normal);dump(stage/'cross.json',cross)
jw=spike.sql(args,f"SELECT i,jaro_winkler_similarity(a,b) jw FROM read_json_auto('{stage}/norm.json')")
tj=spike.sql(args,f"SELECT i,l,r,jaro_winkler_similarity(a,b) jw FROM read_json_auto('{stage}/cross.json')")
new=[]
truth={r['record_id']:r['entity_id'] for r in read(D/'vendors_en_truth.csv')}
for i,r in enumerate(v):
    c=float(np.clip(vectors[r['left_text']]@vectors[r['right_text']],0,1));j=next(x['jw'] for x in jw if x['i']==i);me=token_score([x for x in tj if x['i']==i],*counts[i]);new.append(dict(cluster=truth[r['left_id']],label=int(r['is_match']=='true'),score=.5*c+.1*j+.4*me,difficulty=r['difficulty']))
result=dict(source_commit='0ee60b302595f985b01d1e605eb65301ec325e97',unchanged_payload_checks=unchanged,new_vendor=interval(new,np.array([r['score'] for r in new])),new_vendor_by_kind={})
for kind in sorted({r['difficulty'] for r in new}):
    subset=[r for r in new if r['label'] or r['difficulty']==kind]
    result['new_vendor_by_kind'][kind]=interval(subset,np.array([r['score'] for r in subset]))
# Reapply fixed aggregate, changing only repaired phone values; fuzzy inputs unchanged.
pairs=load(S/'task15/pairs.json');ff=load(S/'task15/features.json');records=load(S/'task15/record-fields.json');addr={r['id']:r for r in load(S/'task16/address.json')};customers={r['record_id']:r for r in read(D/'customers.csv')}
weights={'company_name':{'C':.5,'JW':.1,'ME':.4},'person_name':{'C':.7,'ME':.3},'address':{'C':1.}};agg={'company_name':.3,'person_name':.5,'address':.1};rr=[];statuses={}
for rec in records:
    a,b=[customers[rec['pair'][k]] for k in ('left_id','right_id')];vals=[];state='ok'
    for i in rec['fields']:
        p=pairs[i];kind=p['kind'];status=ff['statuses'][str(i)];fs=ff['features'].get(str(i),{})
        if kind=='phone':
            if not a['phone'] or not b['phone']:continue
            aa,bb=[pn.parse(x['phone'],x['country']) for x in (a,b)];assert pn.is_valid_number(aa) and pn.is_valid_number(bb);value=float(pn.format_number(aa,pn.PhoneNumberFormat.E164)==pn.format_number(bb,pn.PhoneNumberFormat.E164));status='ok'
        else:
            if status=='missing':continue
            if status!='ok':state=status;continue
            if kind=='address':x=addr[p['id']];value=x['features']['C']*(not x['conflicts'])
            elif kind in weights:value=sum(fs[k]*w for k,w in weights[kind].items())
            else:value=fs['strict']
        vals.append((value,agg.get(kind,.1)))
    if len(vals)<2:state='insufficient'
    statuses[state]=statuses.get(state,0)+1
    if state=='ok':rr.append(dict(cluster=rec['cluster'],cohort=rec['cohort'],label=int(rec['pair']['is_match']=='true'),score=sum(x*w for x,w in vals)/sum(w for _,w in vals)))
result['record_statuses']=statuses;result['records']={}
for co in ('EN','DE'):
    sub=[r for r in rr if r['cohort']==co];result['records'][co]=interval(sub,np.array([r['score'] for r in sub]))
result['prior_cv']={k:x['cv']['selected'] for k,x in prior['types'].items()};dump(O/'reverification.json',result);print(json.dumps(result,indent=2))
oldmeta={r['group']:r for r in load(S/'task13/field-pair-scores.json')['rows'] if r['task']=='vendors' and r['partition']=='dev'}
combined=list(new)
for i,r in enumerate(pairs):
    if r.get('cohort')=='vendor' and oldmeta[r['id']]['language']=='EN':
        fs=ff['features'][str(i)];combined.append(dict(cluster=r['cluster'],label=r['label'],score=.5*fs['C']+.1*fs['JW']+.4*fs['ME']))
result['combined_EN_vendor']=interval(combined,np.array([r['score'] for r in combined]));dump(O/'reverification.json',result)
