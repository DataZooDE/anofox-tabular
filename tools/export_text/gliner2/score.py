"""Exact and one-to-one byte-IoU>=0.5 F1; validation-only floor freezing."""
import argparse
import csv
import json
import math
from pathlib import Path
from reference import write, sha, LABELS

def keys(s):return s['label'],s['start'],s['end']
def surface(text,s):return text.encode()[s['start']:s['end']]
def overlap(a,b):
    inter=max(0,min(a['end'],b['end'])-max(a['start'],b['start']))
    union=max(a['end'],b['end'])-min(a['start'],b['start'])
    return inter/union if union else 0

def count_matches(pred,gold,relaxed):
    edges=[[j for j,g in enumerate(gold) if p['label']==g['label'] and (overlap(p,g)>=.5 if relaxed else keys(p)==keys(g))] for p in pred]
    matched={}
    def augment(i,seen):
        for j in edges[i]:
            if j in seen:continue
            seen.add(j)
            if j not in matched or augment(matched[j],seen):matched[j]=i;return True
        return False
    return sum(augment(i,set()) for i in range(len(pred)))

def metrics(rows,predictions):
    lexicon={(s['label'],surface(r['text'],s)) for r in rows if r['split']=='validation' for s in r['spans']}
    result=[]
    for split,cohort in [('validation','all'),('heldout','all'),('heldout','unseen_surface')]:
        for language in ['all','EN','DE']:
            for label in ['all']+LABELS:
                group=[r for r in rows if r['split']==split and (language=='all' or r['language']==language)]
                tp=[0,0];npred=ngold=0
                for r in group:
                    def keep(s):return (label=='all' or s['label']==label) and (cohort=='all' or (s['label'],surface(r['text'],s)) not in lexicon)
                    ps=[s for s in predictions.get(r['record_id'],[]) if keep(s)]
                    gs=[s for s in r['spans'] if keep(s)]
                    npred+=len(ps);ngold+=len(gs)
                    for i in range(2):tp[i]+=count_matches(ps,gs,bool(i))
                for i,kind in enumerate(['exact','relaxed']):
                    result.append(dict(split=split,cohort=cohort,language=language,label=label,kind=kind,tp=tp[i],predicted=npred,expected=ngold,precision=tp[i]/npred if npred else 0,recall=tp[i]/ngold if ngold else 0,f1=2*tp[i]/(npred+ngold) if npred+ngold else 0))
    return result

def weaknesses(rows,pred):
    out={}
    def unit_context(r,s,prefixes):
        # Select the surface context, but score the unmodified annotated span.
        # Held-out Stk ends before a sentence period; validation Stk. includes it.
        return s['label']=='unit' and any(r['text'].encode()[s['start']:].startswith(p) for p in prefixes)
    slices=[
        ('german_Stk_St','DE',lambda r,s:unit_context(r,s,(b'Stk.',b'St.'))),
        ('german_Stk','DE',lambda r,s:unit_context(r,s,(b'Stk.',))),
        ('german_St','DE',lambda r,s:unit_context(r,s,(b'St.',))),
        ('german_Stck','DE',lambda r,s:unit_context(r,s,(b'Stck.',))),
        ('DN_dimensions_DE','DE',lambda r,s:s['label']=='dimension' and 'DN' in s['text']),
        ('DN_dimensions_EN','EN',lambda r,s:s['label']=='dimension' and 'DN' in s['text'])]
    for name,language,predicate in slices:
        examples=[];n=exact=relaxed=0
        for r in rows:
            if r['split']!='heldout' or r['language']!=language:continue
            for s in r['spans']:
                if not predicate(r,s):continue
                n+=1
                hits=[p for p in pred.get(r['record_id'],[]) if p['label']==s['label']]
                ok=any(keys(p)==keys(s) for p in hits);exact+=ok
                relaxed+=any(overlap(p,s)>=.5 for p in hits)
                if not ok and len(examples)<8:examples.append(dict(record_id=r['record_id'],gold=s,predictions=[p for p in hits if overlap(p,s)>0]))
        out[name]=dict(expected=n,exact=exact,relaxed=relaxed,exact_recall=exact/n if n else None,relaxed_recall=relaxed/n if n else None,examples=examples)
    return out

def main():
    p=argparse.ArgumentParser();p.add_argument('--notes',type=Path,required=True);p.add_argument('--predictions',type=Path,nargs='+',required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--freeze',type=Path);p.add_argument('--sql',type=Path)
    a=p.parse_args();rows=[json.loads(s) for s in a.notes.read_text().splitlines()]
    preds={r['record_id']:r['spans'] for f in a.predictions for r in json.loads(f.read_text())}
    if a.sql and set(preds)!={r['record_id'] for r in rows}:raise ValueError('SQL report requires one prediction row for every fixture note')
    scores=metrics(rows,preds)
    if a.freeze:
        valids={r['record_id'] for r in rows if r['split']=='validation'}
        if set(preds)-valids:raise ValueError('Refuse to freeze from predictions containing held-out IDs')
        if set(preds)!=valids:raise ValueError('Require all validation predictions before freezing')
        floors={r['language']:math.floor((r['f1']-.05)*100)/100 for r in scores if r['split']=='validation' and r['cohort']=='all' and r['label']=='all' and r['kind']=='exact' and r['language']!='all'}
        write(a.freeze,dict(text_extract=dict(source='validation only; exact F1 minus 0.05, rounded down to hundredths',fixture_sha256=sha(a.notes),prediction_sha256=[sha(f) for f in a.predictions],threshold=.5,exact_f1_min=floors,fp32_probability_max_error=1e-4,fp32_decoded_spans_identical=True,q8_heldout_f1_max_drop_per_language=.01,q8_prediction_agreement_min=.98)))
    result=dict(metrics=scores,weaknesses=weaknesses(rows,preds))
    if a.sql:
        import duckdb
        con=duckdb.connect()
        sql=a.sql.read_text().replace("'test/data/text/order_notes.jsonl'", "'"+str(a.notes).replace("'","''")+"'")
        con.execute(sql)
        con.execute('CREATE TABLE predictions(record_id VARCHAR,label VARCHAR,start BIGINT,"end" BIGINT)')
        records=[(rid,s['label'],s['start'],s['end']) for rid,spans in preds.items() for s in spans]
        if records:con.executemany('INSERT INTO predictions VALUES (?,?,?,?)',records)
        cursor=con.execute("SELECT * FROM score_span_predictions('predictions')")
        result['fixture_sql']=[dict(zip([c[0] for c in cursor.description],r)) for r in cursor.fetchall()]
        for sqlrow in result['fixture_sql']:
            if sqlrow['cohort'] not in ('all','unseen_surface'):continue
            ours=next(r for r in scores if r['split']=='heldout' and r['language']=='all' and r['label']=='all' and r['kind']=='exact' and r['cohort']==sqlrow['cohort'])
            assert abs(ours['f1']-sqlrow['f1'])<1e-12
    write(a.output,result)
    for r in scores:
        if r['label']=='all' and r['language']!='all':print(r['split'],r['cohort'],r['language'],r['kind'],round(r['f1'],6),r['tp'],r['predicted'],r['expected'])

if __name__=='__main__':main()
