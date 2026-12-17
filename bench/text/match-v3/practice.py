"""Task-15 practice feature extraction. Read-only fixture inputs, local caches."""
import argparse, csv, hashlib, importlib.util, json, os, re, unicodedata
from collections import defaultdict
from pathlib import Path
import numpy as np

HERE=Path(__file__).parent
def module(name):
    spec=importlib.util.spec_from_file_location(name,HERE/(name+'.py'));m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
spike=module('spike')
def read(path):return list(csv.DictReader(path.open()))
def dump(path,obj):path.write_text(json.dumps(obj,indent=2,ensure_ascii=False,allow_nan=False)+'\n')
def load(path):return json.loads(path.read_text())
def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()

def token_score(values,left_count,right_count):
    if not left_count or not right_count:return 0.
    left=[max(v['jw'] for v in values if v['l']==j) for j in range(left_count)]
    right=[max(v['jw'] for v in values if v['r']==j) for j in range(right_count)]
    return (sum(left)/left_count+sum(right)/right_count)/2

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--data',type=Path,required=True);ap.add_argument('--stage',type=Path,required=True)
    ap.add_argument('--spike-root',type=Path,required=True);ap.add_argument('--duckdb',type=Path,required=True);ap.add_argument('--extension',type=Path,required=True)
    args=ap.parse_args();root=args.data;stage=args.stage;stage.mkdir(parents=True,exist_ok=True)
    assert not any('heldout' in p.lower() for p in root.resolve().parts)
    # Verify only explicitly listed practice payloads, never follow an exam path.
    files=['README.md','customers.csv','customers_truth.csv','customer_pairs.csv','person_pairs.csv','address_pairs.csv',
           'company_pairs.csv','company_link_truth.csv','company_difficulty.csv','customer_entities.csv','exclusions.csv']
    manifest={line.split()[1].split('/')[-1]:line.split()[0] for line in (root/'SHA256SUMS').read_text().splitlines()}
    for f in files:assert digest(root/f)==manifest[f], f
    hashes={f:digest(root/f) for f in files};dump(stage/'input-hashes.json',hashes)
    rules=spike.load_rules(args.spike_root/'round6/scoring_rules.py');assert digest(args.spike_root/'round6/scoring_rules.py')=='7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511'
    customers={x['record_id']:x for x in read(root/'customers.csv')};truth={x['record_id']:x['entity_id'] for x in read(root/'customers_truth.csv')}
    links={x['pair_id']:x['link_class'] for x in read(root/'company_link_truth.csv')};diff={x['pair_id']:x for x in read(root/'company_difficulty.csv')}
    cp=read(root/'company_pairs.csv');parent={}
    def find(k):
        parent.setdefault(k,k)
        if parent[k]!=k:parent[k]=find(parent[k])
        return parent[k]
    for r in cp:parent[find(r['other_lei'])]=find(r['lei'])
    pairs=[]
    def add(kind,a,b,**meta):
        pairs.append(dict(i=len(pairs),kind=kind,a=a,b=b,**meta));return len(pairs)-1
    for r in cp:
        assert r['split']=='development_v3' and rules.alias_link(r['legal_name'],r['variant_name'])==links[r['pair_id']]
        add('company_name',r['legal_name'],r['variant_name'],id=r['pair_id'],label=int(r['is_match']=='true'),
            cluster='gleif:'+find(r['lei']),cohort='gleif_visible',link=links[r['pair_id']],difficulty=diff[r['pair_id']].get('difficulty',''),partition='dev')
    # Existing task-13 vendor DEVELOPMENT pairs; cached BGE is available only here.
    prior=load(stage.parent/'task13/field-pair-scores.json');seen={}
    for j,r in enumerate(prior['rows']):
        if r['partition']!='dev' or r['task']!='vendors':continue
        key=r['group']
        if key in seen:
            pairs[seen[key]]['bge']=max(pairs[seen[key]]['bge'],prior['scores']['bge'][j]);continue
        seen[key]=add('company_name',r['a'],r['b'],id=key,label=r['label'],cluster='vendor:'+r['cluster'],
                      cohort='vendor',difficulty='cached_vendor',partition='dev',bge=prior['scores']['bge'][j])
    for kind,file in [('person_name','person_pairs.csv'),('address','address_pairs.csv')]:
        for r in read(root/file):
            assert r['split']=='development_v3'
            add(kind,r['left_text'],r['right_text'],id=r['pair_id'],label=int(r['is_match']=='true'),
                cluster='customer:'+truth[r['left_id']],cohort=customers[r['left_id']]['language'],difficulty=r['difficulty'],partition='dev')
    recordpairs=read(root/'customer_pairs.csv');fieldmap=[]
    addressix={r['id']:r['i'] for r in pairs if r['kind']=='address'}
    personix={r['id']:r['i'] for r in pairs if r['kind']=='person_name'}
    for r in recordpairs:
        a,b=customers[r['left_id']],customers[r['right_id']]
        fm=dict(pair=r,cluster='customer:'+truth[r['left_id']],cohort=a['language'],fields=[])
        for kind in ('person_name','company_name','address','email','phone','vat','iban'):
            if kind=='person_name':ix=personix[r['pair_id']]
            elif kind=='address':ix=addressix[r['pair_id']]
            else:
                col='company' if kind=='company_name' else kind
                ix=add(kind,a[col],b[col],id='field:'+r['pair_id']+':'+kind,partition='dev',region_a=a['country'],region_b=b['country'])
            fm['fields'].append(ix)
        fieldmap.append(fm)
    # Diagnostic synthetic confusable pair is never a selection row.
    add('company_name','Deutsche Bank AG','Deutsche Bahn AG',id='synthetic:bank-bahn',partition='diagnostic')
    dump(stage/'pairs.json',pairs);dump(stage/'record-fields.json',fieldmap)
    # Cached Granite original-text fp32 embeddings. Do not embed labels or IDs.
    texts=sorted({r[k] for r in pairs if r['kind'] in ('company_name','person_name','address') for k in ('a','b') if r[k].strip()})
    extra=stage/'vectors.npz';known={}
    if extra.exists():
        z=np.load(extra);known.update(zip(z['texts'].tolist(),z['vectors']))
    missing=[t for t in texts if t not in known]
    if missing:
        import torch
        from transformers import AutoModel,AutoTokenizer
        torch.set_num_threads(8);torch.set_num_interop_threads(1)
        path=args.spike_root/'round4/models/granite';tok=AutoTokenizer.from_pretrained(path,local_files_only=True)
        model=AutoModel.from_pretrained(path,local_files_only=True,dtype=torch.float32,attn_implementation='eager').eval()
        with torch.inference_mode():
            for start in range(0,len(missing),32):
                ts=missing[start:start+32];inp=tok(ts,padding=True,truncation=True,max_length=512,return_tensors='pt')
                vec=torch.nn.functional.normalize(model(**inp).last_hidden_state[:,0],p=2,dim=1).numpy();known.update(zip(ts,vec))
                np.savez(extra,texts=np.array(list(known)),vectors=np.array(list(known.values())))
                if start%320==0:print('Granite',min(start+32,len(missing)),len(missing),flush=True)
        del model
    normals=[];tokens={}
    for r in pairs:
        if r['kind'] not in ('company_name','person_name','address'):continue
        a,b=(list(rules.legal_name_tokens(r[k])) if r['kind']=='company_name' else rules.name_tokens(r[k]) for k in ('a','b'))
        normals.append(dict(i=r['i'],a=' '.join(a),b=' '.join(b)))
        if r['kind']=='company_name':
            for v in (a,b):
                while len(v)>1 and v[-1] in rules.LEGAL_TOKENS|rules.LEGAL_ABBREVIATIONS:v.pop()
        tokens[r['i']]=(a,b)
    p=stage/'normalized.json';dump(p,normals)
    out=spike.sql(args,f'''SELECT i,jaro_winkler_similarity(a,b) AS jw,
      CASE WHEN greatest(length(a),length(b))=0 THEN 0 ELSE 1.0-damerau_levenshtein(a,b)/greatest(length(a),length(b)) END AS d
      FROM read_json_auto({spike.literal(p)}) ORDER BY i;''')
    features={x['i']:dict(JW=x['jw'],D=x['d']) for x in out}
    tp=[]
    for i,(a,b) in tokens.items():
        if pairs[i]['kind'] in ('company_name','person_name'):
            tp.extend(dict(i=i,l=l,r=r,a=aa,b=bb) for l,aa in enumerate(a) for r,bb in enumerate(b))
    p=stage/'token-cross.json';dump(p,tp)
    vals=spike.sql(args,f'SELECT i,l,r,jaro_winkler_similarity(a,b) AS jw FROM read_json_auto({spike.literal(p)});')
    ts=defaultdict(list)
    for v in vals:ts[v['i']].append(v)
    for i,fs in features.items():
        r=pairs[i];a,b=r['a'],r['b']
        fs['C']=min(1,max(0,float(np.dot(known[a].astype(float),known[b].astype(float))))) if a.strip() and b.strip() else 0.
        if i in ts:
            aa,bb=tokens[i];fs['ME']=token_score(ts[i],len(aa),len(bb))
    # Keep full parser labels. Existing public six-field wrapper is insufficient.
    postal=Path(spike.sql(args,"SELECT current_setting('anofox_tab_postal_data_path') AS path;")[0]['path']).expanduser()
    parse=spike.postal_parser(postal);assert parse,'existing libpostal data required'
    parts=[];parsed={}
    keys=('house_number','road','city','state','postcode','country','unit','level','staircase','entrance','house')
    for r in pairs:
        if r['kind']!='address':continue
        a,b=parse(r['a']),parse(r['b']);parsed[r['i']]=(a,b)
        for k in sorted(set(a)|set(b)):
            if k in keys:parts.append(dict(i=r['i'],key=k,a=a.get(k,''),b=b.get(k,'')))
    p=stage/'postal.json';dump(p,parts)
    vals=spike.sql(args,f'SELECT i,key,a,b,jaro_winkler_similarity(a,b) AS jw FROM read_json_auto({spike.literal(p)});')
    groups=defaultdict(list)
    for v in vals:groups[v['i']].append(v)
    strict={'house_number','postcode','unit','level','staircase','entrance','house'}
    for i,vs in groups.items():
        features[i]['A']=float(np.mean([v['jw'] if v['key'] in ('road','city','state') and v['a'] and v['b'] else float(v['a']==v['b']) if v['a'] and v['b'] else 0 for v in vs]))
        features[i]['conflict']=int(any(v['key'] in strict and v['a'] and v['b'] and v['a']!=v['b'] for v in vs))
    # Strict validators through existing SQL. PII IBAN recognizer exposes validated entities.
    strictrows=[r for r in pairs if r['kind'] in ('email','phone','vat','iban')];p=stage/'strict.json';dump(p,strictrows)
    vals=spike.sql(args,f'''SELECT i,email_is_valid(a,'regex') AS ea,email_is_valid(b,'regex') AS eb,
      phonenumber_parse(a,region_a) AS pa,phonenumber_parse(b,region_b) AS pb,
      vat_is_valid_syntax(a) AS va,vat_is_valid_syntax(b) AS vb
      FROM read_json_auto({spike.literal(p)}) ORDER BY i;''')
    # IBAN recognition is exercised by SQL separately below; never a new MOD97 implementation.
    ibanrows=[r for r in strictrows if r['kind']=='iban' and r['a'] and r['b']]
    p=stage/'iban.json';dump(p,ibanrows)
    iv=spike.sql(args,f"SELECT i, pii_detect_ibans(a) AS a, pii_detect_ibans(b) AS b FROM read_json_auto({spike.literal(p)});")
    ib={v['i']:v for v in iv}
    statuses={}
    for r in pairs:
        statuses[r['i']]='missing' if not r['a'].strip() or not r['b'].strip() else 'ok'
    for r,v in zip(strictrows,vals):
        i=r['i'];kind=r['kind'];valid=True;score=None
        if statuses[i]=='missing':continue
        if kind=='email':
            valid=v['ea'] and v['eb'];norm=lambda t:t.strip().rsplit('@',1)[0]+'@'+t.strip().rsplit('@',1)[1].lower()
            if valid:score=float(norm(r['a'])==norm(r['b']))
        elif kind=='phone':
            a,b=v['pa'],v['pb'];valid=a['valid'] and b['valid']
            if valid:score=float(tuple(a[k] for k in ('country_code','national_number','extension'))==tuple(b[k] for k in ('country_code','national_number','extension')))
        elif kind=='vat':valid=v['va'] and v['vb'];score=float(re.sub(r'\s','',r['a']).upper()==re.sub(r'\s','',r['b']).upper())
        else:
            valid=all(bool(ib[i][k]) for k in ('a','b'))
            score=float(re.sub(r'\s','',r['a']).upper()==re.sub(r'\s','',r['b']).upper())
        statuses[i]='ok' if valid else 'invalid';features[i]={'strict':score if valid else None}
    dump(stage/'features.json',dict(features=features,statuses=statuses,parsed_addresses={str(k):v for k,v in parsed.items()}))
    print('features complete',len(pairs),flush=True)

if __name__=='__main__':main()
