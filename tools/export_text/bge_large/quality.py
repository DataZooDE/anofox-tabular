"""Quality scoring and an immutable validation-only gate freeze."""
import json
from collections import defaultdict
from pathlib import Path
from download import sha


def auc(labels,scores):
    positives=sum(labels);negatives=len(labels)-positives
    if not positives or not negatives: return None
    # Average-rank equivalent, explicitly giving ties half credit.
    ordered=sorted(zip(scores,labels));win=0.;lower_neg=0;i=0
    while i<len(ordered):
        j=i+1
        while j<len(ordered) and ordered[j][0]==ordered[i][0]: j+=1
        pos=sum(x[1] for x in ordered[i:j]);neg=j-i-pos
        win+=pos*(lower_neg+neg*.5);lower_neg+=neg;i=j
    return win/(positives*negatives)


def f1(labels,scores,threshold):
    tp=sum(y==1 and s>=threshold for y,s in zip(labels,scores))
    fp=sum(y==0 and s>=threshold for y,s in zip(labels,scores))
    fn=sum(y==1 and s<threshold for y,s in zip(labels,scores))
    return 2*tp/(2*tp+fp+fn) if 2*tp+fp+fn else 0.


def collapse(rows,scores):
    groups=defaultdict(list)
    for r,s in zip(rows,scores): groups[(r['task'],r['group'])].append((r,s))
    collapsed=[]
    for (task,_),items in groups.items():
        if task in ('vendors','gleif'):
            r=items[0][0];collapsed.append((r,max(s for _,s in items)))
        else: collapsed.extend(items)
    return collapsed


def evaluate(rows,scores,thresholds=None):
    if len(rows)!=len(scores): raise ValueError('prediction count mismatch')
    thresholds=thresholds or {}
    result={}
    pairs=collapse(rows,scores)
    for task in ('vendors','gleif','materials','materials_no_match'):
        items=[(r,s) for r,s in pairs if r['task']==task]
        if not items: continue
        cohorts={'all':items}
        for c in sorted({r['cohort'] for r,_ in items}): cohorts[c]=[(r,s) for r,s in items if r['cohort']==c]
        if task=='vendors':
            for field in ('country','language'):
                for name in sorted({r.get(field) for r,_ in items if r.get(field)}):
                    cohorts[field+':'+name]=[(r,s) for r,s in items if r.get(field)==name]
        if task=='gleif':
            cohorts['rename']=[(r,s) for r,s in items if r.get('rename') or not r['label']]
            cohorts['other_alias']=[(r,s) for r,s in items if not r.get('rename')]
        if task.startswith('materials'):
            cohorts['cross']=[(r,s) for r,s in items if r.get('cross_language')]
            for lang in ('EN','DE'):
                cohorts[lang+'_cross']=[(r,s) for r,s in items if r.get('cross_language') and r['cohort']==lang]
        result[task]={}
        for cohort,values in cohorts.items():
            if not values: continue
            if task in ('vendors','gleif'):
                labels=[r['label'] for r,_ in values];pred=[s for _,s in values]
                result[task][cohort]=dict(n=len(values),positive=sum(labels),auc=auc(labels,pred))
                if task in thresholds: result[task][cohort]['f1']=f1(labels,pred,thresholds[task])
            else:
                groups=defaultdict(list)
                for r,s in values: groups[r['group']].append((r,s))
                best=[sorted(v,key=lambda x:(-x[1],x[0]['id']))[0][0]['label'] for v in groups.values()]
                result[task][cohort]=dict(n=len(groups),top1=sum(best)/len(best),
                    candidate_recall=sum(any(r['label'] for r,_ in v) for v in groups.values())/len(groups))
    return result



def freeze(path,report):
    if report['split']!='validation': raise ValueError('validation only')
    existing=json.loads(path.read_text()) if path.exists() else {}
    if 'text_match' in existing: raise FileExistsError('text_match floors already exist')
    root=Path(__file__).resolve().parents[3]
    existing['text_match']=json.loads((root/'bench/text/gates.json').read_text())['text_match']
    path.write_text(json.dumps(existing,indent=2)+'\n')
