"""Pure v2 assessment. No fixture discovery or model inference."""
import math
from collections import defaultdict
from quality import evaluate


def attach_groups(materials,cases,kind_groups):
    by_id={r['record_id']:r['kind'] for r in cases}
    if len(by_id)!=len(cases) or set(by_id)!={r['record_id'] for r in materials}:
        raise ValueError('Cases must match material IDs exactly, without duplicates')
    if any(kind not in kind_groups for kind in by_id.values()):raise ValueError('Unknown cases.kind; do not infer group from text')
    return [dict(r,material_group=kind_groups[by_id[r['record_id']]]) for r in materials]


def parity(rows,scores,score_limit=.001,swap_limit=.002):
    if len(rows)!=len(scores) or len({r['id'] for r in rows})!=len(rows):raise ValueError('Invalid score IDs/count')
    if any(not math.isfinite(s) for s in scores) or any(not math.isfinite(r['score']) for r in rows):raise ValueError('Nonfinite score')
    maximum=max((abs(r['score']-s) for r,s in zip(rows,scores)),default=0.)
    groups=defaultdict(list)
    for r,s in zip(rows,scores):
        if r['task']=='materials':groups[r['group']].append((r,s))
    first=[];swaps=[];violations=[];identical=0
    for group,items in groups.items():
        expected=sorted(items,key=lambda x:(-x[0]['score'],x[0]['id']))
        actual=sorted(items,key=lambda x:(-x[1],x[0]['id']))
        position={r['id']:i for i,(r,s) in enumerate(actual)}
        identical += [r['id'] for r,s in expected]==[r['id'] for r,s in actual]
        if expected[0][0]['id']!=actual[0][0]['id']:first.append(group)
        for i,(a,_) in enumerate(expected):
            for b,_ in expected[i+1:]:
                if position[a['id']] > position[b['id']]:
                    gap=abs(a['score']-b['score'])
                    entry=dict(group=group,a=a['id'],b=b['id'],hf_gap=gap)
                    swaps.append(entry)
                    if gap>swap_limit:violations.append(entry)
    return dict(passed=maximum<=score_limit and not first and not violations,
                max_score_error=maximum,score_limit=score_limit,swap_limit=swap_limit,
                queries=len(groups),identical_complete_rankings=identical,
                identical_first_hits=len(groups)-len(first),first_hit_failures=first,
                inversions=swaps,disallowed_inversions=violations)


def assess_v2(rows,scores,gate):
    metrics=evaluate(rows,scores);checks=[];unavailable=[]
    def check(name,value,floor,n):checks.append(dict(metric=name,value=value,floor=floor,n=n,passed=value is not None and value>=floor))
    for cohort,m in metrics.get('vendors',{}).items():
        if m['auc'] is None:
            unavailable.append(dict(cohort=cohort,**m));continue
        check('vendor.'+cohort+'.auc',m['auc'],gate['vendor']['auc_min'],m['n'])
    if not any(x['metric']=='vendor.all.auc' for x in checks):check('vendor.all.auc',None,gate['vendor']['auc_min'],0)
    alias=metrics.get('gleif',{}).get('other_alias',{})
    check('gleif.alias.auc',alias.get('auc'),gate['gleif']['alias_auc_min'],alias.get('n',0))
    materials={}
    for group,floors in gate['material']['same_language_top1_min'].items():
        materials[group]={}
        for kind,cross in [('same_language',False),('cross',True)]:
            selected=[(r,s) for r,s in zip(rows,scores) if r['task']=='materials' and r['material_group']==group and bool(r['cross_language'])==cross]
            result=evaluate([r for r,s in selected],[s for r,s in selected]).get('materials',{})
            materials[group][kind]=result
            if not cross:
                for lang,floor in floors.items():
                    m=result.get(lang,{})
                    check(f'material.{group}.{lang}.top1',m.get('top1'),floor,m.get('n',0))
    return dict(gates=checks,all_gates_pass=all(x['passed'] for x in checks),materials=materials,
                vendors=metrics.get('vendors',{}),gleif=metrics.get('gleif',{}),unavailable_auc_cohorts=unavailable)
