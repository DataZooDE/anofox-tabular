# /// script
# requires-python = ">=3.11"
# ///
"""Offline threshold sweep over stored pairs; final-component pair metrics.

Edge rule (design section 5): edge iff record_status = 'ok' AND record_score >= t
AND veto_reason IS NULL. Union-find over edges; cluster_id = smallest binary id.
Metrics use bench/text/dedupe/reference.py over FINAL cluster membership.
"""
import csv
import json
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'bench/text/dedupe'))
from reference import Row, pair_counts  # noqa: E402

RUNS = ROOT / 'bench/text/dedupe/selection/runs'
DATA = ROOT / 'test/data/text/dedupe_dev'
THRESHOLDS = [round(0.50 + 0.01 * i, 2) for i in range(51)]


def truth_rows(part, cohort):
    with (DATA / f'{part}_{cohort}.csv').open(newline='') as handle:
        return {r['row_id']: r for r in csv.DictReader(handle)}


def load_pairs(unit, k):
    path = RUNS / unit / f'k{k}' / 'pairs.csv'
    with path.open(newline='') as handle:
        pairs = list(csv.DictReader(handle))
    out = []
    for p in pairs:
        if p['record_status'] != 'ok' or p['veto_reason']:
            continue
        out.append((p['a'], p['b'], float(p['record_score'])))
    return out


def clusters_at(population, pairs, t):
    parent = {i: i for i in population}

    def root(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x
    for a, b, score in pairs:
        if score >= t:
            ra, rb = root(a), root(b)
            if ra != rb:
                if ra < rb:
                    parent[rb] = ra
                else:
                    parent[ra] = rb
    # cluster_id = smallest id in component (binary order); relabel roots
    label = {}
    for i in population:
        r = root(i)
        label[r] = min(label.get(r, i), i)
    return {i: label[root(i)] for i in population}


def evaluate(part, cohort, language, report, pairs, t):
    rows = truth_rows(part, cohort)
    language_rows = {rid: r for rid, r in rows.items()
                     if r['language'] == language and r['report_only'] == ('true' if report else 'false')}
    labels = clusters_at(set(language_rows), pairs, t)
    ref = [Row(rid, r['entity_id'], labels[rid], execution=part, language=r['language']) for rid, r in language_rows.items()]
    counts = pair_counts(ref)
    return counts, labels, ref


def entity_bootstrap(ref, replicates=1000, seed=20261223):
    """Resample truth entities with replacement and recompute precision/recall.
    Every copy keeps its execution; a copy's row id is prefixed with its draw
    index so a row drawn twice is a distinct copy in the same execution."""
    import random
    r = random.Random(seed)
    by_entity = defaultdict(list)
    for row in ref:
        by_entity[row.entity].append(row)
    entities = sorted(by_entity)
    precisions, recalls = [], []
    for _ in range(replicates):
        rows = [row.__replace__(id=(j, row.id)) for j, e in enumerate(r.choice(entities) for _ in entities) for row in by_entity[e]]
        counts = pair_counts(rows)
        if counts.precision is not None:
            precisions.append(counts.precision)
        if counts.recall is not None:
            recalls.append(counts.recall)

    def interval(values):
        if not values:
            return None
        values.sort()
        return [values[int(0.025 * len(values))], values[int(0.975 * len(values)) - 1]]
    return {'precision': interval(precisions), 'recall': interval(recalls), 'replicates': replicates, 'entities': len(entities)}


def parse_unit(name):
    part, cohort, rest = name.split('_', 2)
    report = rest.endswith('_report')
    language = rest.replace('_report', '')
    return part, cohort, language, report


CORE = [(c, l) for c in ('customers', 'vendors', 'materials') for l in ('EN', 'DE')]
FLOORS = {'precision': 0.95, 'recall': 0.85}
MARGIN_BAND = 0.001


def unit_name(part, cohort, language):
    return f'{part}_{cohort}_{language}'


def grid_points(part, ks=(5, 10, 20, 50), thresholds=THRESHOLDS):
    """All (k, t) with pooled core counts, language slices and per-unit counts."""
    points = []
    for k in ks:
        units = [u for u in CORE if (RUNS / unit_name(part, *u) / f'k{k}' / 'pairs.csv').exists()]
        if len(units) != len(CORE):
            raise SystemExit(f'{part}: k={k} is missing core units {[u for u in CORE if u not in units]}')
        loaded = {u: load_pairs(unit_name(part, *u), k) for u in units}
        for t in thresholds:
            per_unit = {}
            for u in units:
                cohort, language = u
                counts, labels, ref = evaluate(part, cohort, language, False, loaded[u], t)
                per_unit[u] = dict(counts=counts, ref=ref)
            overall = sum_counts(per_unit[u]['counts'] for u in units)
            by_lang = {lang: sum_counts(per_unit[u]['counts'] for u in units if u[1] == lang) for lang in ('EN', 'DE')}
            points.append(dict(block_k=k, threshold=t, overall=overall, by_language=by_lang, per_unit=per_unit))
    return points


def sum_counts(counts_list):
    from reference import Counts
    counts_list = list(counts_list)  # generators would be exhausted by the first sum
    return Counts(sum(c.tp for c in counts_list), sum(c.fp for c in counts_list), sum(c.fn for c in counts_list))


def passes(point):
    o = point['overall']
    if o.precision is None or o.recall is None:
        return False
    if o.precision < FLOORS['precision'] or o.recall < FLOORS['recall']:
        return False
    for lang in ('EN', 'DE'):
        c = point['by_language'][lang]
        if c.tp + c.fp + c.fn == 0:
            continue  # no pairs in that language for this partition
        if c.precision is None or c.recall is None or c.precision < FLOORS['precision'] or c.recall < FLOORS['recall']:
            return False
    for entry in point.get('per_unit', {}).values():
        c = entry['counts']
        if c.precision is None or c.recall is None:
            return False
        if c.precision < FLOORS['precision'] or c.recall < FLOORS['recall']:
            return False
    return True


def worst_floor_margin(point):
    slices = [point['overall']]
    for lang in ('EN', 'DE'):
        c = point['by_language'][lang]
        if c.tp + c.fp + c.fn > 0:
            slices.append(c)
    for entry in point.get('per_unit', {}).values():
        slices.append(entry['counts'])
    if any(c.precision is None or c.recall is None for c in slices):
        return None
    return min(
        min((c.precision - FLOORS['precision']) / 0.05,
            (c.recall - FLOORS['recall']) / 0.15)
        for c in slices
    )


def choose(points):
    """Selection v2: meet floors globally, per language, and per core cohort;
    maximize normalized worst-floor margin min((P-0.95)/0.05, (R-0.85)/0.15)
    with a 0.001 band favoring smaller block_k, then higher margin, then
    higher threshold."""
    ok = [p for p in points if passes(p)]
    if not ok:
        return None
    margins = {id(p): worst_floor_margin(p) for p in ok}
    max_margin = max(margins.values())

    def key(p):
        m = margins[id(p)]
        in_band = 0 if (max_margin - m) <= MARGIN_BAND else 1
        return (in_band, p['block_k'], -m, -p['threshold'])

    return sorted(ok, key=key)[0], len(ok)


def json_point(p):
    def c(x):
        return dict(tp=x.tp, fp=x.fp, fn=x.fn, precision=x.precision, recall=x.recall)
    out = dict(block_k=p['block_k'], threshold=p['threshold'], overall=c(p['overall']),
               by_language={l: c(v) for l, v in p['by_language'].items()}, passes_floors=passes(p))
    if p.get('per_unit'):
        out['per_unit'] = {f'{u[0]}_{u[1]}': c(v['counts']) for u, v in sorted(p['per_unit'].items())}
        out['worst_floor_margin'] = worst_floor_margin(p)
    return out


def report_slices(part, chosen):
    """Per-unit and challenge-slice counts at the chosen configuration."""
    out = {}
    for u in CORE:
        name = unit_name(part, *u)
        if not (RUNS / name / f'k{chosen["block_k"]}').exists():
            continue
        pairs = load_pairs(name, chosen['block_k'])
        counts, labels, ref = evaluate(part, u[0], u[1], False, pairs, chosen['threshold'])
        rows = truth_rows(part, u[0])
        slices = {}
        for challenge in sorted({r['challenge'] for r in rows.values()}):
            sub = [Row(r.id, r.entity, r.cluster, language=r.language) for r in ref if rows[r.id]['challenge'] == challenge]
            sc = pair_counts(sub)
            slices[challenge] = dict(tp=sc.tp, fp=sc.fp, fn=sc.fn, precision=sc.precision, recall=sc.recall)
        out[name] = dict(counts=dict(tp=counts.tp, fp=counts.fp, fn=counts.fn, precision=counts.precision, recall=counts.recall),
                         bootstrap=entity_bootstrap(ref), slices=slices)
    return report_only(part, chosen, out)


def report_only(part, chosen, out):
    for path in sorted(RUNS.glob(f'{part}_*_report')):
        name = path.name
        _, cohort, language, _ = parse_unit(name)
        pairs = load_pairs(name, chosen['block_k'])
        counts, labels, ref = evaluate(part, cohort, language, True, pairs, chosen['threshold'])
        out[name] = dict(report_only=True, counts=dict(tp=counts.tp, fp=counts.fp, fn=counts.fn, precision=counts.precision, recall=counts.recall))
    return out


def pooled_bootstrap(part, chosen, replicates=1000, seed=20261223):
    """Entity bootstrap over the pooled core executions (overall, EN, DE).
    Entities are resampled across all units; copies stay in their unit's execution."""
    import random
    r = random.Random(seed)
    refs = []
    for u in CORE:
        name = unit_name(part, *u)
        if (RUNS / name / f'k{chosen["block_k"]}').exists():
            _, _, ref = evaluate(part, u[0], u[1], False, load_pairs(name, chosen['block_k']), chosen['threshold'])
            refs.extend(row.__replace__(execution=name) for row in ref)
    by_entity = defaultdict(list)
    for row in refs:
        by_entity[(row.execution, row.entity)].append(row)
    entities = sorted(by_entity)
    out = {k: [] for k in ('overall', 'EN', 'DE')}
    for _ in range(replicates):
        rows = [row.__replace__(id=(j, row.id)) for j, e in enumerate(r.choice(entities) for _ in entities) for row in by_entity[e]]
        c = pair_counts(rows)
        if c.precision is not None and c.recall is not None:
            out['overall'].append((c.precision, c.recall))
        for lang in ('EN', 'DE'):
            c = pair_counts(rows, language=lang)
            if c.precision is not None and c.recall is not None:
                out[lang].append((c.precision, c.recall))

    def interval(values):
        if not values:
            return None
        return [[sorted(v[i] for v in values)[int(0.025 * len(values))], sorted(v[i] for v in values)[int(0.975 * len(values)) - 1]] for i in range(2)]
    return {k: dict(precision_recall_95=interval(v), replicates=replicates, entities=len(entities)) for k, v in out.items()}


def main():
    import sys
    part = sys.argv[1] if len(sys.argv) > 1 else 'select'
    points = grid_points(part)
    chosen_result = choose(points)
    best, n_ok = chosen_result if chosen_result is not None else (None, 0)
    grid = [json_point(p) for p in points]
    result = dict(partition=part, selection_version='v2', floors=FLOORS, thresholds=THRESHOLDS,
                  block_k=[5, 10, 20, 50], grid=grid, configurations_passing=n_ok,
                  chosen=json_point(best) if best else None,
                  rule='meet floors (P>=0.95, R>=0.85) globally, in EN/DE, and per core cohort; maximize normalized worst-floor margin min((P-0.95)/0.05, (R-0.85)/0.15) with a 0.001 band favoring smaller k, then higher margin, then higher threshold',
                  metric='bench/text/dedupe/reference.py pair_counts over final cluster membership (choose(n,2))')
    if best:
        result['slices'] = report_slices(part, json_point(best))
        result['overall_bootstrap'] = pooled_bootstrap(part, best)
    out = ROOT / 'bench/text/dedupe/selection' / f'{part}_grid.json'
    out.write_text(json.dumps(result, indent=1, sort_keys=True) + '\n')
    print(json.dumps({k: result[k] for k in ('configurations_passing', 'chosen')}, indent=1))


if __name__ == '__main__':
    main()
