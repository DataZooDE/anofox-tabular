"""Task-16 research features: repaired address evidence and SAP short texts."""
import argparse,json,hashlib,csv
from collections import defaultdict
from pathlib import Path
import numpy as np
from practice import load,dump,read,module,token_score
from rules16 import address_evidence,address_conflicts,attributes,attribute_conflicts,attribute_tokens
spike=module('spike')

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--data',type=Path,required=True);ap.add_argument('--stage',type=Path,required=True)
    ap.add_argument('--spike-root',type=Path,required=True);ap.add_argument('--duckdb',type=Path,required=True);ap.add_argument('--extension',type=Path,required=True)
    a=ap.parse_args();a.stage.mkdir(parents=True,exist_ok=True);old=a.stage.parent/'task15'
    assert 'heldout' not in str(a.data)
    files=['README.md','material_pairs.csv','material_pair_cases.csv','materials_catalogue.csv','materials_messy.csv','material_mapping_cases.csv','exclusions.csv','material_text_families.csv']
    manifest={line.split()[1].split('/')[-1]:line.split()[0] for line in (a.data/'SHA256SUMS').read_text().splitlines()}
    hashes={f:hashlib.sha256((a.data/f).read_bytes()).hexdigest() for f in files}
    assert all(v==manifest[k] for k,v in hashes.items());dump(a.stage/'input-hashes.json',hashes)
    assert spike.sql(a,'SELECT version() AS version;')[0]['version']=='v2.0.1'
    oldpairs=load(old/'pairs.json');oldf=load(old/'features.json');address=[r for r in oldpairs if r['kind']=='address']
    postal=Path(spike.sql(a,"SELECT current_setting('anofox_tab_postal_data_path') AS path;")[0]['path']).expanduser();parse=spike.postal_parser(postal);assert parse
    partpairs=[];repaired=[]
    keys=('house_number','road','city','state','postcode','country','unit','level','staircase','entrance','house')
    for r in address:
        ea,eb=address_evidence(r['a']),address_evidence(r['b'])
        pa,pb=parse(r['a'],ea.get('country')),parse(r['b'],eb.get('country'))
        # Strict parts require independent explicit text evidence, not a parser label.
        for parsed,evidence in ((pa,ea),(pb,eb)):
            for k in ('house_number','postcode','unit','level','staircase','entrance'):
                parsed.pop(k,None)
                if k in evidence:parsed[k]=evidence[k]
        fs=dict(oldf['features'][str(r['i'])]);fs['conflict']=int(bool(address_conflicts(ea,eb)))
        ix=len(repaired);repaired.append(dict(**r,features=fs,evidence_a=ea,evidence_b=eb,conflicts=address_conflicts(ea,eb)))
        for k in sorted(set(pa)|set(pb)):
            if k in keys:partpairs.append(dict(i=ix,key=k,a=pa.get(k,''),b=pb.get(k,'')))
    p=a.stage/'address-parts.json';dump(p,partpairs)
    vals=spike.sql(a,f'SELECT i,key,a,b,jaro_winkler_similarity(a,b) AS jw FROM read_json_auto({spike.literal(p)});')
    groups=defaultdict(list)
    for v in vals:groups[v['i']].append(v)
    for i,vs in groups.items():repaired[i]['features']['A']=float(np.mean([v['jw'] if v['key'] in ('road','city','state') and v['a'] and v['b'] else float(v['a']==v['b']) if v['a'] and v['b'] else 0 for v in vs]))
    dump(a.stage/'address.json',repaired);print('address repaired',len(repaired),flush=True)
    cases={r['pair_id']:r for r in read(a.data/'material_pair_cases.csv')};pairs=[]
    for r in read(a.data/'material_pairs.csv'):
        c=cases[r['pair_id']];assert r['split']=='development_v3'
        pairs.append(dict(id=r['pair_id'],a=r['left_text'],b=r['right_text'],label=int(r['is_match']=='true'),
          partition='diagnostic' if c['report_only']=='true' else 'dev',cluster=c['left_matnr'],right_cluster=c['right_matnr'],
          cohort=c['language'],difficulty=r['difficulty']))
    catalogue=read(a.data/'materials_catalogue.csv');requests=read(a.data/'materials_messy.csv')
    texts=sorted({r[k] for r in pairs for k in ('a','b')} | {r['description'] for r in requests} | {r[k] for r in catalogue for k in ('canonical_en','canonical_de') if r[k]})
    cache=a.stage/'vectors.npz';known={}
    if cache.exists():
        z=np.load(cache);known.update(zip(z['texts'].tolist(),z['vectors']))
    missing=[t for t in texts if t not in known]
    if missing:
        import torch
        from transformers import AutoModel,AutoTokenizer
        torch.set_num_threads(8);torch.set_num_interop_threads(1)
        path=a.spike_root/'round4/models/granite';tok=AutoTokenizer.from_pretrained(path,local_files_only=True)
        model=AutoModel.from_pretrained(path,local_files_only=True,dtype=torch.float32,attn_implementation='eager').eval()
        with torch.inference_mode():
            for start in range(0,len(missing),32):
                ts=missing[start:start+32];inp=tok(ts,padding=True,truncation=True,max_length=512,return_tensors='pt')
                vv=torch.nn.functional.normalize(model(**inp).last_hidden_state[:,0],p=2,dim=1).numpy();known.update(zip(ts,vv))
                np.savez(cache,texts=np.array(list(known)),vectors=np.array(list(known.values())))
                if start%320==0:print('Granite materials',min(start+32,len(missing)),len(missing),flush=True)
        del model
    rules=spike.load_rules(a.spike_root/'round6/scoring_rules.py');norm=[];tokens={}
    for i,r in enumerate(pairs):
        aa,bb=rules.name_tokens(r['a']),rules.name_tokens(r['b']);tokens[i]=(aa,bb)
        norm.append(dict(i=i,a=' '.join(aa),b=' '.join(bb)))
        aa,bb=attributes(r['a']),attributes(r['b'])
        r['attributes_a']={k:sorted(v) for k,v in aa.items()};r['attributes_b']={k:sorted(v) for k,v in bb.items()}
        r['conflicts']=attribute_conflicts(aa,bb)
        # Reuse the shared NUMBER token normalization, with explicit typed
        # attribute evidence added for grade/elastomer and strict conflicts.
        nt_a=rules.tokens(r['a'].casefold().replace('viton','fkm'))|attribute_tokens(aa)
        nt_b=rules.tokens(r['b'].casefold().replace('viton','fkm'))|attribute_tokens(bb)
        n=len(nt_a&nt_b)/len(nt_a|nt_b) if nt_a or nt_b else 0.
        r['features']=dict(C=min(1,max(0,float(np.dot(known[r['a']].astype(float),known[r['b']].astype(float))))),N=n)
    p=a.stage/'normalized.json';dump(p,norm)
    vals=spike.sql(a,f'SELECT i,jaro_winkler_similarity(a,b) AS jw FROM read_json_auto({spike.literal(p)}) ORDER BY i;')
    for v in vals:pairs[v['i']]['features']['JW']=v['jw']
    cross=[dict(i=i,l=l,r=r,a=av,b=bv) for i,(aa,bb) in tokens.items() for l,av in enumerate(aa) for r,bv in enumerate(bb)]
    p=a.stage/'token-cross.json';dump(p,cross)
    vals=spike.sql(a,f'SELECT i,l,r,jaro_winkler_similarity(a,b) AS jw FROM read_json_auto({spike.literal(p)});');groups=defaultdict(list)
    for v in vals:groups[v['i']].append(v)
    for i,vs in groups.items():pairs[i]['features']['ME']=token_score(vs,len(tokens[i][0]),len(tokens[i][1]))
    dump(a.stage/'materials.json',pairs);print('material pair features complete',flush=True)
    # Mapping is a diagnostic of the unchanged #165 rule, not weight-selection data.
    descriptions=[dict(key=r['material_no'],text=r[k]) for r in catalogue for k in ('canonical_en','canonical_de') if r[k]]
    vec=np.array([known[r['text']] for r in descriptions],dtype=np.float64)
    nums=[rules.tokens(r['text']) for r in descriptions];mapping=[]
    for r in requests:
        c=vec@known[r['description']].astype(float);q=rules.tokens(r['description'])
        ns=np.array([rules.tversky(q,t,.25) for t in nums]) if q else np.zeros(len(nums));scores=c+.75*ns
        def rank(v):
            best={}
            for desc,score in zip(descriptions,v):best[desc['key']]=max(best.get(desc['key'],-float('inf')),float(score))
            return sorted(best,key=lambda k:(-best[k],k))
        pure,full=rank(c),rank(scores);target=r['material_no']
        mapping.append(dict(id=r['record_id'],cluster=target,cohort=r['language']+('_cross' if r['cross_language']=='true' else ''),
                            cosine_top1=int(pure[0]==target),top1=int(full[0]==target),cosine_recall50=int(target in pure[:50])))
    dump(a.stage/'mapping.json',mapping);print('mapping diagnostic complete',flush=True)

if __name__=='__main__':main()
