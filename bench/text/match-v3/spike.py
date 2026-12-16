"""Development-only task-13 ablation. No product implementation or blind data access.

Inputs are explicitly allowlisted Round-8 validation snapshots. Customer-like rows
reuse validation vendor contact fields; historical BGE is NAME-ONLY for that proxy.
"""
import argparse, csv, ctypes, hashlib, importlib.util, json, os, subprocess
from collections import defaultdict
from pathlib import Path
import numpy as np

METHODS = ('bge', 'C', 'JW', 'max', 'mean', 'type_rules')
REPS = 10000

def dump(path, obj):
    path.write_text(json.dumps(obj, indent=2, ensure_ascii=False, allow_nan=False)+'\n')

def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()

def load_rules(path):
    spec=importlib.util.spec_from_file_location('frozen_rules',path)
    mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod);return mod

def sql(args, statement):
    env=dict(os.environ, DATAZOO_DISABLE_TELEMETRY='1', DATAZOO_NO_BANNER='1', OMP_NUM_THREADS='8')
    prefix='SET threads=8; '
    if args.extension:
        prefix += "LOAD '"+str(args.extension).replace("'","''")+"'; SET anofox_tab_trace_level='off'; "
    p=subprocess.run([str(args.duckdb),'-unsigned','-json','-c',prefix+statement],capture_output=True,text=True,env=env,check=True)
    # LOAD may log before the single SELECT JSON array.
    start=p.stdout.find('[{');return json.loads(p.stdout[start:])

def literal(s): return "'"+str(s).replace("'","''")+"'"

def postal_parser(datadir):
    class Opt(ctypes.Structure): _fields_=[('language',ctypes.c_char_p),('country',ctypes.c_char_p)]
    class Resp(ctypes.Structure): _fields_=[('num_components',ctypes.c_size_t),('components',ctypes.POINTER(ctypes.c_char_p)),('labels',ctypes.POINTER(ctypes.c_char_p))]
    try:
        lib=ctypes.CDLL('libpostal.so');lib.libpostal_setup.restype=ctypes.c_bool;lib.libpostal_setup_parser.restype=ctypes.c_bool
        lib.libpostal_setup_datadir.argtypes=[ctypes.c_char_p];lib.libpostal_setup_datadir.restype=ctypes.c_bool
        lib.libpostal_setup_parser_datadir.argtypes=[ctypes.c_char_p];lib.libpostal_setup_parser_datadir.restype=ctypes.c_bool
        if not lib.libpostal_setup_datadir(str(datadir).encode()) or not lib.libpostal_setup_parser_datadir(str(datadir).encode()):return None
        lib.libpostal_get_address_parser_default_options.restype=Opt
        lib.libpostal_parse_address.argtypes=[ctypes.c_char_p,Opt];lib.libpostal_parse_address.restype=ctypes.POINTER(Resp)
        lib.libpostal_address_parser_response_destroy.argtypes=[ctypes.POINTER(Resp)]
    except (OSError,AttributeError):return None
    def parse(text,country=None):
        options=lib.libpostal_get_address_parser_default_options()
        if country:options.country=country.encode()
        p=lib.libpostal_parse_address(text.encode(),options)
        if not p:return {}
        out={}
        for i in range(p.contents.num_components):
            k=p.contents.labels[i].decode();v=p.contents.components[i].decode()
            out[k]=(out[k]+' '+v) if k in out else v
        lib.libpostal_address_parser_response_destroy(p);return out
    return parse

def bootstrap(rows, scores, seed=625814):
    y=np.array([r['label'] for r in rows]);keys=sorted({r['cluster'] for r in rows});ki={k:i for i,k in enumerate(keys)}
    g=np.array([ki[r['cluster']] for r in rows]);pos=np.where(y==1)[0];neg=np.where(y==0)[0]
    info=dict(n=len(rows),positive=len(pos),negative=len(neg),clusters=len(keys))
    if not len(pos) or not len(neg):return {m:dict(info,auc=None,ci95=None,delta_vs_bge=None,delta_ci95=None,valid_replicates=0) for m in METHODS}
    w=np.random.default_rng(seed).multinomial(len(keys),np.ones(len(keys))/len(keys),REPS).astype(float)
    den=(w@np.bincount(g[pos],minlength=len(keys)))*(w@np.bincount(g[neg],minlength=len(keys)))
    valid=den>0;w=w[valid];den=den[valid];out={};baseboot=None;basepoint=None
    for m in METHODS:
        s=np.asarray(scores[m]);assert np.isfinite(s).all()
        wins=(s[pos,None]>s[neg])+.5*(s[pos,None]==s[neg])
        mat=np.zeros((len(keys),len(keys)))
        np.add.at(mat,(np.repeat(g[pos],len(neg)),np.tile(g[neg],len(pos))),wins.ravel())
        boot=((w@mat)*w).sum(1)/den;point=float(wins.mean())
        if m=='bge':baseboot=boot;basepoint=point
        out[m]=dict(info,auc=point,ci95=np.quantile(boot,[.025,.975]).tolist(),delta_vs_bge=point-basepoint,
                    delta_ci95=np.quantile(boot-baseboot,[.025,.975]).tolist(),valid_replicates=int(valid.sum()))
    return out

def top1(rows,scores):
    queries=defaultdict(list)
    for i,r in enumerate(rows):queries[r['group']].append(i)
    keys=sorted({r['cluster'] for r in rows});ki={k:i for i,k in enumerate(keys)}
    g=np.array([ki[rows[ix[0]]['cluster']] for ix in queries.values()]);counts=np.bincount(g,minlength=len(keys))
    draw=np.random.default_rng(48392017).integers(0,len(keys),(REPS,len(keys)));den=counts[draw].sum(1)
    result={}
    for m in METHODS:
        hit=np.array([rows[min(ix,key=lambda i:(-scores[m][i],rows[i]['id']))]['label'] for ix in queries.values()])
        total=np.bincount(g,weights=hit,minlength=len(keys));boot=total[draw].sum(1)/den
        if m=='bge':base=boot;basepoint=float(hit.mean())
        result[m]=dict(n=len(hit),keys=len(keys),top1=float(hit.mean()),ci95=np.quantile(boot,[.025,.975]).tolist(),
                       delta_vs_bge=float(hit.mean())-basepoint,delta_ci95=np.quantile(boot-base,[.025,.975]).tolist())
    return result

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--spike-root',type=Path,required=True);ap.add_argument('--stage',type=Path,required=True)
    ap.add_argument('--duckdb',type=Path,required=True);ap.add_argument('--extension',type=Path,required=True)
    ap.add_argument('--output',type=Path,required=True);args=ap.parse_args();args.stage.mkdir(parents=True,exist_ok=True)
    root=args.spike_root;rd=root/'round8';rulespath=root/'round6/scoring_rules.py'
    assert sha(rulespath)==json.loads((rd/'initial-freeze.json').read_text())['rules_sha256']
    assert sha(rd/'inputs.json')==json.loads((rd/'protocol-freeze.json').read_text())['hashes']['inputs.json']
    rules=load_rules(rulespath);version=sql(args,'SELECT version() AS version;')[0]['version'];assert version=='v2.0.1'
    protocol=dict(scope='Round8 original reused validation only; dev/check inherited, no blind exam',
        methods=list(METHODS),type_rules=dict(company='mean(C,JW)',material='C if no NUMBER tokens, else .5*C+.5*NUMBER_Jaccard',
        customer='equal mean of company, strict email, strict phone, address; minimum coverage .75'),
        bootstrap=dict(replicates=REPS,identity_seed=625814,material_seed=48392017,
            gleif='connected LEI component (all positive and negative edges)',vendor='source entity, candidate pool fixed',
            customer='source vendor entity, candidate pool fixed; same population as vendor names',material='gold material key'),
        rules_sha256=sha(rulespath),input_sha256=sha(rd/'inputs.json'),script_sha256=sha(Path(__file__)),duckdb_version=version,
        customer_reference='historical BGE name-only score, not a BGE record comparator',selection='recommendations use inherited dev only; check/full descriptive')
    dump(args.stage/'protocol.json',protocol)
    rows=json.loads((rd/'inputs.json').read_text());raw=np.load(rd/'scores/bge_large-raw.npy');cos=np.load(rd/'scores/granite-raw.npy')
    assert len(rows)==len(raw)==len(cos)
    scores={'bge':np.exp(-np.logaddexp(0,-raw.astype(float))),'C':np.maximum(0,cos)}
    vendor={r['record_id']:r for r in csv.DictReader((root/'round3/validation/vendors.csv').open())}
    assert all(r['split']=='validation' for r in vendor.values())
    cohorts=json.loads((rd/'vendor-cohorts.json').read_text())
    for r in rows:
        if r['task']=='gleif':assert r['link']==rules.alias_link(r['a'],r['b'])
        if r['task']=='vendors':r.update(cohorts[r['group']])
    # Core measures on identical explicitly normalized operands, no Python Jaro port.
    def norm(text):return ' '.join(rules.legal_name_tokens(text))
    queries=[dict(i=i,a=norm(r['a']),b=norm(r['b'])) for i,r in enumerate(rows)]
    qpath=args.stage/'jw-input.json';dump(qpath,queries)
    jw=sql(args,f'SELECT i, jaro_winkler_similarity(a,b) AS jw FROM read_json_auto({literal(qpath)}) ORDER BY i;')
    scores['JW']=np.array([x['jw'] for x in jw]);scores['max']=np.maximum(scores['C'],scores['JW']);scores['mean']=(scores['C']+scores['JW'])/2
    scores['type_rules']=scores['mean'].copy()
    for i,r in enumerate(rows):
        if r['task'].startswith('materials'):
            a,b=rules.tokens(r['a']),rules.tokens(r['b'])
            scores['type_rules'][i]=scores['C'][i] if not a and not b else .5*scores['C'][i]+.5*rules.agreement(a,b)
    groups=defaultdict(list)
    for i,r in enumerate(rows):groups[(r['task'],r['group'])].append(i)
    collapsed=[];cs={m:[] for m in METHODS}
    for (task,_),ix in groups.items():
        if task not in ('vendors','gleif'):continue
        collapsed.append(rows[ix[0]])
        for m in METHODS:cs[m].append(float(max(scores[m][ix])))
    cs={m:np.array(v) for m,v in cs.items()}
    # Customer-like contact proxy uses exactly the existing vendor candidate population.
    cr=[];fields=[]
    for i,r in enumerate(collapsed):
        if r['task']!='vendors':continue
        a,b=[vendor[x] for x in r['group'].split(':')[1:]]
        address=lambda v:' '.join(v[k] for k in ('street','house_no','postal_code','city','country') if v[k])
        rr=dict(r);rr['historical_index']=i;cr.append(rr)
        for kind in ('company_name','email','phone','address'):
            x,y=(a['name'],b['name']) if kind=='company_name' else (address(a),address(b)) if kind=='address' else (a[kind],b[kind])
            fields.append(dict(i=len(fields),record=len(cr)-1,kind=kind,a=x,b=y,region_a=a['country'],region_b=b['country']))
    texts=sorted({v[k] for v in fields for k in ('a','b') if v[k].strip()})
    known=dict(zip(json.loads((rd/'scores/granite-texts.json').read_text()),np.load(rd/'scores/granite-vectors.npy')))
    extra=args.stage/'granite-extra.npz'
    if extra.exists():
        z=np.load(extra);known.update(zip(z['texts'].tolist(),z['vectors']))
    missing=[t for t in texts if t not in known]
    if missing:
        import torch
        from transformers import AutoModel,AutoTokenizer
        torch.set_num_threads(8);torch.set_num_interop_threads(1)
        path=root/'round4/models/granite';tok=AutoTokenizer.from_pretrained(path,local_files_only=True)
        model=AutoModel.from_pretrained(path,local_files_only=True,trust_remote_code=False,dtype=torch.float32,attn_implementation='eager').eval()
        with torch.inference_mode():
            for i in range(0,len(missing),32):
                ts=missing[i:i+32];inp=tok(ts,padding=True,truncation=True,max_length=512,return_tensors='pt')
                vec=torch.nn.functional.normalize(model(**inp).last_hidden_state[:,0],p=2,dim=1).numpy()
                known.update(zip(ts,vec))
                np.savez(extra,texts=np.array([t for t in texts if t in known]),vectors=np.array([known[t] for t in texts if t in known]))
                print('extra Granite texts',min(i+32,len(missing)),len(missing),flush=True)
        del model
    fp=args.stage/'contact-fields.json';dump(fp,fields)
    values=sql(args,f'''SELECT i,jaro_winkler_similarity(lower(nfc_normalize(trim(a))),lower(nfc_normalize(trim(b)))) AS jw,
      email_is_valid(a,'regex') AS email_a,email_is_valid(b,'regex') AS email_b,
      phonenumber_parse(a,region_a) AS phone_a,phonenumber_parse(b,region_b) AS phone_b
      FROM read_json_auto({literal(fp)}) ORDER BY i;''')
    postal_dir=Path(sql(args,"SELECT current_setting('anofox_tab_postal_data_path') AS path;")[0]['path']).expanduser()
    parse=postal_parser(postal_dir);parsed={};partpairs=[]
    if parse:
        for r in fields:
            if r['kind']=='address':
                a,b=parse(r['a']),parse(r['b']);parsed[r['i']]=(a,b)
                for key in sorted(set(a)|set(b)):
                    if key in ('house_number','road','city','state','postcode','country','unit','level','staircase','entrance','house'):
                        partpairs.append(dict(i=len(partpairs),field=r['i'],key=key,a=a.get(key,''),b=b.get(key,'')))
    pp=args.stage/'postal-parts.json';dump(pp,partpairs)
    partvals=sql(args,f'SELECT i,jaro_winkler_similarity(a,b) AS jw FROM read_json_auto({literal(pp)}) ORDER BY i;') if partpairs else []
    pm=defaultdict(list)
    for r,v in zip(partpairs,partvals):pm[r['field']].append((r,v['jw']))
    byrecord=defaultdict(list)
    for r,v in zip(fields,values):
        missing=not r['a'].strip() or not r['b'].strip();co=None if missing else max(0,float(np.dot(known[r['a']].astype(float),known[r['b']].astype(float))))
        j=v['jw'];kind=r['kind'];status='ok';typed=None
        if missing:status='missing'
        elif kind=='company_name':
            ix=cr[r['record']]['historical_index'];j=cs['JW'][ix];typed=(co+j)/2
        elif kind=='email':
            if not v['email_a'] or not v['email_b'] or r['a'].count('@')!=1 or r['b'].count('@')!=1:status='invalid'
            else:
                def em(s):a,b=s.strip().rsplit('@',1);return a+'@'+b.lower()
                typed=float(em(r['a'])==em(r['b']))
        elif kind=='phone':
            a,b=v['phone_a'],v['phone_b']
            if not a['valid'] or not b['valid']:status='invalid'
            else:typed=float(tuple(a[k] for k in ('country_code','national_number','extension'))==tuple(b[k] for k in ('country_code','national_number','extension')))
        else:
            if not parse or not pm[r['i']]:status='unavailable'
            else:
                pairs=pm[r['i']];strict={'house_number','postcode','unit','level','staircase','entrance','house'}
                conflict=any(z['key'] in strict and z['a'] and z['b'] and z['a']!=z['b'] for z,_ in pairs)
                parts=[(jw if z['key'] in ('road','city','state') else float(z['a']==z['b'])) if z['a'] and z['b'] else 0 for z,jw in pairs]
                typed=0. if conflict else (co+float(np.mean(parts)))/2
        byrecord[r['record']].append(dict(kind=kind,status=status,C=co,JW=None if missing else j,
            max=None if missing else max(co,j),mean=None if missing else (co+j)/2,type_rules=typed))
    customer_scores={m:[] for m in METHODS};coverage=[]
    for i,r in enumerate(cr):
        fs=byrecord[i];coverage.append(sum(f['type_rules'] is not None for f in fs)/4)
        for m in METHODS:
            if m=='bge':score=float(cs[m][r['historical_index']])
            else:
                vs=[f[m] for f in fs if f[m] is not None];score=float(np.mean(vs)) if vs else None
                if m=='type_rules' and coverage[-1]<.75:score=None
            customer_scores[m].append(score)
    dump(args.stage/'customer-components.json',dict(rows=cr,fields=fields,components=dict(byrecord),coverage=coverage,scores=customer_scores))
    # Audit-only regression probes; these do not implement a product detector.
    audit=sql(args,"""WITH t AS (SELECT CASE WHEN i<15 THEN '+49 351 5075690' ELSE '2025-01-02' END AS v FROM range(20) x(i))
      SELECT avg(CASE WHEN regexp_full_match(v,'[0-9]{4}-[0-9]{2}-[0-9]{2}') THEN 0.0 WHEN (phonenumber_parse(v,'DE')).valid THEN 1.0 ELSE 0.0 END) AS all_nonmissing,
      avg(CASE WHEN regexp_full_match(v,'[0-9]{4}-[0-9]{2}-[0-9]{2}') THEN NULL WHEN (phonenumber_parse(v,'DE')).valid THEN 1.0 ELSE 0.0 END) AS eligible_only FROM t;""")
    assert audit[0]['all_nonmissing']==.75 and audit[0]['eligible_only']==1.
    assert not (rules.tokens('Steel valve DN 20 PN 16') & rules.tokens('Steel valve DN 40 PN 25'))
    assert sha(rulespath)==protocol['rules_sha256']
    out=dict(protocol=protocol,audit=dict(phone_15_dates_5=audit[0],postal_available=bool(parse),
        input_rows=len(rows),identity_pairs=len(collapsed),customer_proxy_pairs=len(cr),customer_field_statuses={k:sum(f['status']==k for fs in byrecord.values() for f in fs) for k in ('ok','missing','invalid','unavailable')},
        no_blind_inputs=True),results={})
    for part in ('dev','check','full'):
        result={};partok=lambda r:part=='full' or r['partition']==part
        for task in ('gleif','vendors'):
            cohs=('visible_link','no_visible_link','alias_all','all') if task=='gleif' else ('all','EN','DE','other')
            for co in cohs:
                ix=[]
                for i,r in enumerate(collapsed):
                    if r['task']!=task or not partok(r):continue
                    if task=='gleif' and co!='all' and r['label'] and (r['rename'] or co in ('visible_link','no_visible_link') and r['link']!=co):continue
                    if task=='vendors' and co!='all' and r['cohort']!=co:continue
                    ix.append(i)
                result[task+'/'+co]=bootstrap([collapsed[i] for i in ix],{m:cs[m][ix] for m in METHODS})
        for co in ('EN','DE','EN_cross','DE_cross'):
            ix=[i for i,r in enumerate(rows) if r['task']=='materials' and partok(r) and (r['cohort']+('_cross' if r['cross_language'] else ''))==co]
            if ix:
                result['materials_pairs/'+co]=bootstrap([rows[i] for i in ix],{m:scores[m][ix] for m in METHODS},48392017)
                result['materials_top1/'+co]=top1([rows[i] for i in ix],{m:scores[m][ix] for m in METHODS})
        ix=[i for i,r in enumerate(cr) if partok(r)];scored=[i for i in ix if all(customer_scores[m][i] is not None for m in METHODS)]
        result['customer_proxy/scored']=bootstrap([cr[i] for i in scored],{m:np.array([customer_scores[m][i] for i in scored]) for m in METHODS})
        # Full-population conservative AUC: abstention loses all comparisons,
        # including against another abstention; scored AUC remains separately visible.
        full=bootstrap([cr[i] for i in ix],{m:np.array([customer_scores[m][i] if customer_scores[m][i] is not None else (-2 if cr[i]['label'] else 2) for i in ix]) for m in METHODS})
        result['customer_proxy/abstentions_as_misses']=full
        result['customer_proxy/coverage']=dict(n=len(ix),scored=len(scored),abstained=len(ix)-len(scored),
            abstained_positives=sum(cr[i]['label'] for i in ix if i not in set(scored)),minimum=.75,
            distribution={str(c):sum(coverage[i]==c for i in ix) for c in sorted(set(coverage))})
        out['results'][part]=result;print('metrics',part,flush=True)
    out['input_hashes']={str(p.relative_to(root)):sha(p) for p in (rd/'inputs.json',rd/'scores/bge_large-raw.npy',rd/'scores/granite-raw.npy',rulespath,root/'round3/validation/vendors.csv')}
    args.output.parent.mkdir(exist_ok=True,parents=True);dump(args.output,out)
    dump(args.stage/'field-pair-scores.json',dict(rows=rows,scores={m:s.tolist() for m,s in scores.items()}))
    print('wrote',args.output,flush=True)
if __name__=='__main__':main()
