"""Frozen round-3 pair and E5 input definitions, operating on supplied rows only."""
import itertools
import re
import unicodedata
from sklearn.feature_extraction.text import TfidfVectorizer

LEGAL={'gmbh','co','kg','ag','mbh','und','gesellschaft','für','haftung','beschränkter','mit','se','ug','haftungsbeschränkt','e','v','k','gbr','ohg'}

def row(task,id,a,b,label,cohort,group,**extra):
    return dict(task=task,id=id,a=a,b=b,label=int(label),cohort=cohort,group=group,limit=512,policy='half',**extra)

def identity_pairs(vendors,truth,hard,gleif):
    vendors=sorted(vendors,key=lambda r:r['record_id'])
    entities={r['record_id']:r['entity_id'] for r in truth}
    texts=[' '.join(r[k] for k in ('name','street','house_no','postal_code','city')) for r in vendors]
    pairs=set()
    for i,j in itertools.combinations(range(len(vendors)),2):
        if entities[vendors[i]['record_id']]==entities[vendors[j]['record_id']]:pairs.add((i,j))
    vectorizer=TfidfVectorizer(analyzer='char_wb',ngram_range=(3,3),lowercase=True,norm='l2')
    docs=vectorizer.fit_transform(texts)
    similarity=(vectorizer.transform(texts)@docs.T).toarray()
    for i,scores in enumerate(similarity):
        nearest=sorted(range(len(texts)),key=lambda j:(-scores[j],j))
        negatives=[j for j in nearest if entities[vendors[i]['record_id']]!=entities[vendors[j]['record_id']]][:3]
        for j in negatives:pairs.add(tuple(sorted((i,j))))
    for group in sorted({r['group_id'] for r in hard}):
        members={r['entity_id'] for r in hard if r['group_id']==group}
        indices=[i for i,r in enumerate(vendors) if entities[r['record_id']] in members]
        for i,j in itertools.combinations(indices,2):
            if entities[vendors[i]['record_id']]!=entities[vendors[j]['record_id']]:pairs.add((i,j))
    result=[]
    language=lambda country:{'DE':'DE','AT':'DE','CH':'DE','GB':'EN','US':'EN'}.get(country,'other')
    for i,j in sorted(pairs):
        a,b=vendors[i],vendors[j];label=entities[a['record_id']]==entities[b['record_id']]
        languages=[language(x['country']) for x in (a,b)]
        cohort=languages[0] if languages[0]==languages[1] else 'cross'
        group=f"vendor:{a['record_id']}:{b['record_id']}"
        result.extend([row('vendors',group+':ab',texts[i],texts[j],label,cohort,group),row('vendors',group+':ba',texts[j],texts[i],label,cohort,group)])
    for r in sorted(gleif,key=lambda r:r['pair_id']):
        group='gleif:'+r['pair_id']
        for direction,a,b in [('ab',r['legal_name'],r['variant_name']),('ba',r['variant_name'],r['legal_name'])]:
            result.append(row('gleif',group+':'+direction,a,b,r['is_match']=='true','und',group,rename=r['is_rename']=='true'))
    return result

def embedding_feed(catalogue,materials,vendors,gleif):
    records=[]
    def add(key,text,kind='passage'):records.append(dict(record_id=key,text=text,kind=kind))
    for r in catalogue:add('cat:'+r['material_no'],' | '.join(r[k] for k in ('canonical_en','canonical_de') if r[k]))
    for r in materials:add('mat:'+r['record_id'],r['description'],'query')
    for r in vendors:add('vendor:'+r['record_id'],' | '.join(r[k] for k in ('name','street','house_no','postal_code','city') if r[k]))
    for r in gleif:
        for side in ('legal_name','variant_name'):add(r['pair_id']+':'+side,r[side])
    assert len({r['record_id'] for r in records})==len(records)
    return records

def overlap_counts(pairs):
    def tokens(text):return set(re.findall(r'\w+',unicodedata.normalize('NFKC',text).casefold()))
    rows=[]
    for r in pairs:
        shared=tokens(r['legal_name'])&tokens(r['variant_name'])
        rows.append(dict(positive=r['is_match']=='true',rename=r['is_rename']=='true',zero_token_overlap=not shared,zero_without_legal_form_tokens=not(shared-LEGAL)))
    result={}
    for name,items in [('all',rows),('rename',[r for r in rows if r['positive'] and r['rename']]),('alias',[r for r in rows if r['positive'] and not r['rename']]),('negative',[r for r in rows if not r['positive']])]:
        result[name]=dict(n=len(items),zero_token_overlap=sum(r['zero_token_overlap'] for r in items),zero_without_legal_form_tokens=sum(r['zero_without_legal_form_tokens'] for r in items))
    return result
