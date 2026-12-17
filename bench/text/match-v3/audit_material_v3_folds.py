"""Audit the preregistered no-entity/family-leakage folds before scoring."""
import csv, hashlib, io, json, subprocess
from collections import Counter
from pathlib import Path
from selection import folds
HERE=Path(__file__).resolve().parent
REPO='/home/jr/Projects/datazoo/anofox-tabular-text-e'
provenance={}
def read(commit,path):
    blob=subprocess.check_output(['git','-C',REPO,'show',f'{commit}:{path}'])
    provenance[f'{commit}:{path}']=hashlib.sha256(blob).hexdigest()
    return list(csv.DictReader(io.StringIO(blob.decode())))
parent={}
def find(x):
    parent.setdefault(x,x)
    if parent[x]!=x:parent[x]=find(parent[x])
    return parent[x]
def union(a,b):
    a,b=find(a),find(b)
    if a!=b:parent[max(a,b)]=min(a,b)
rows=[]
for r in read('0ee60b3','test/data/text/match_dev_v3/material_attributes.csv'):
    union('entity:'+r['MATNR'],'family:'+r['text_family_id'])
cache=Path.home()/'.cache/anofox-text-match-v3/task16/materials.json'
provenance[str(cache)]=hashlib.sha256(cache.read_bytes()).hexdigest()
for r in json.loads(cache.read_text()):
    a,b='entity:'+r['cluster'],'entity:'+r['right_cluster']
    union(a,b)
    rows.append(dict(source='v3',id=r['id'],entity=a,cohort=r['cohort'],label=r['label']))
for source,commit,folder in [('spent6','44c24e0','match_heldout6'),('spent7','123baaa','match_heldout7')]:
    prefix='test/data/text/'+folder+'/'
    materials={r['MATNR']:r for r in read(commit,prefix+'materials.csv')}
    cases={r['pair_id']:r for r in read(commit,prefix+'pair_cases.csv')}
    for r in materials.values():union('entity:'+r['MATNR'],'family:'+r['family_id'])
    for r in read(commit,prefix+'material_pairs.csv'):
        a,b='entity:'+r['left_id'],'entity:'+r['right_id']
        union(a,b)
        union(a,'family:'+cases[r['pair_id']]['family_id'])
        rows.append(dict(source=source,id=r['pair_id'],entity=a,cohort=cases[r['pair_id']]['language'],label=int(r['is_match']=='true')))
for r in rows:r['cluster']=find(r['entity'])
summary={s:dict(rows=sum(r['source']==s for r in rows),components=dict(Counter(r['cluster'] for r in rows if r['source']==s))) for s in ['v3','spent6','spent7']}
# Cross-language remains report-only, as declared; do not make it a gating cohort.
gated=[r for r in rows if r['cohort'] in ('EN','DE')]
result=dict(protocol='Union both endpoints of every pair plus explicit family membership; same entity IDs union across sources. No scoring or selection performed.',sources=provenance,populations=summary,total_components=len({r['cluster'] for r in gated}))
try:
    plans=folds(gated,repeats=5,count=3,seed=16214)
    for repeat,plan in enumerate(plans):
        for fold in range(3):
            train=[r for r in gated if plan[r['cluster']]!=fold]
            folds(train,repeats=5,count=3,seed=16214+1000+repeat*3+fold)
    result['nested_folds']='PASS'
except ValueError as e:result['nested_folds']='FAIL';result['reason']=str(e)
(HERE/'material-v3-fold-audit.json').write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result,indent=2))
