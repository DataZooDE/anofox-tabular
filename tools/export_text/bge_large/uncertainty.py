"""Descriptive 95% intervals; do not alter the frozen point-estimate gates.

Wilson intervals use material queries as units. AUC intervals use DeLong's
placement variance and pair-level independence; shared entities mean these
intervals are descriptive, not entity-cluster-adjusted guarantees.
"""
import math
from collections import defaultdict
from quality import collapse

Z = 1.959963984540054


def wilson(successes, n):
    p = successes / n
    denominator = 1 + Z * Z / n
    centre = (p + Z * Z / (2 * n)) / denominator
    radius = Z * math.sqrt(p * (1 - p) / n + Z * Z / (4 * n * n)) / denominator
    return dict(n=n, successes=successes, confidence=0.95, method='Wilson score',
                low=max(0., centre-radius), high=min(1., centre+radius))


def auc_interval(items):
    positive = [s for r, s in items if r['label']]
    negative = [s for r, s in items if not r['label']]
    m, n = len(positive), len(negative)
    vp = [sum((p > q) + .5 * (p == q) for q in negative)/n for p in positive]
    vn = [sum((p > q) + .5 * (p == q) for p in positive)/m for q in negative]
    value = sum(vp)/m
    def variance(values):
        mean = sum(values)/len(values)
        return sum((x-mean)**2 for x in values)/(len(values)-1) if len(values)>1 else None
    a, b = variance(vp), variance(vn)
    se = math.sqrt(a/m+b/n) if a is not None and b is not None else None
    return dict(n=m+n, positive=m, negative=n, confidence=.95,
                method='DeLong normal, pair-level independence',
                low=max(0., value-Z*se) if se is not None else None,
                high=min(1., value+Z*se) if se is not None else None,
                caveat='Pairs may share entities; not cluster adjusted. Zero estimated variance does not prove perfect population AUC.')


def intervals(rows, scores, gates):
    pairs = collapse(rows, scores)
    result = {}
    for gate in gates:
        name = gate['metric']
        task, cohort, metric = name.split('.')
        if task == 'material':
            cohort = {'EN_to_DE':'EN_cross', 'DE_to_EN':'DE_cross'}.get(cohort, cohort)
            language = cohort.split('_')[0]
            values = [(r,s) for r,s in pairs if r['task']=='materials' and r['cohort']==language
                      and (not cohort.endswith('_cross') or r.get('cross_language'))]
            groups = defaultdict(list)
            for r,s in values: groups[r['group']].append((r,s))
            if metric == 'recall50':
                successes = sum(any(r['label'] for r,s in group) for group in groups.values())
            else:
                successes = sum(sorted(group,key=lambda x:(-x[1],x[0]['id']))[0][0]['label'] for group in groups.values())
            result[name] = wilson(successes,len(groups))
        else:
            values = [(r,s) for r,s in pairs if r['task']==('vendors' if task=='vendor' else 'gleif')]
            if task == 'gleif': values = [(r,s) for r,s in values if not r.get('rename')]
            elif cohort != 'all':
                field, value = cohort.split(':') if ':' in cohort else ('cohort',cohort)
                values = [(r,s) for r,s in values if r.get(field)==value]
            result[name] = auc_interval(values)
    return result
