"""Development-only fixed-weight grid selection. No product implementation.

Input is an explicit dev feature matrix, never a fixture glob. All components are
precomputed without labels; folds only evaluate fixed constants, not learned models.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import numpy as np


def grid(size, total=20):
    if size == 1:
        return [(total,)]
    return [(v,) + tail for v in range(total + 1) for tail in grid(size - 1, total - v)]


def validate(rows, names):
    if not rows or not 1 <= len(names) <= 5 or len(set(names)) != len(names):
        raise ValueError('require rows and 1..5 unique components')
    ids = set()
    for row in rows:
        if row.get('partition') != 'dev':
            raise ValueError('development rows only; check/boundary/exam rows forbidden')
        if not row.get('cluster') or not row.get('cohort') or row.get('label') not in (0, 1):
            raise ValueError('require cluster, cohort and binary label')
        if not row.get('id') or row['id'] in ids:
            raise ValueError('require unique pair IDs')
        ids.add(row['id'])
        for name in names:
            value = row.get('features', {}).get(name)
            if not isinstance(value, (int, float)) or not math.isfinite(value) or not 0 <= value <= 1:
                raise ValueError(f'feature {name} must be finite in [0,1]')


def folds(rows, repeats=5, count=3, seed=16214):
    if repeats < 2 or count < 2:
        raise ValueError('require >=2 repeats and folds')
    keys = sorted({r['cluster'] for r in rows})
    cohorts = sorted({r['cohort'] for r in rows})
    if len(keys) < count:
        raise ValueError('insufficient groups for requested folds')
    rng = np.random.default_rng(seed)
    result = []
    for repeat in range(repeats):
        for attempt in range(1000):
            order = rng.permutation(keys)
            plan = {str(key): i % count for i, key in enumerate(order)}
            if all({r['label'] for r in rows if r['cohort'] == cohort and plan[r['cluster']] == fold} == {0, 1}
                   for cohort in cohorts for fold in range(count)):
                result.append(plan)
                break
        else:
            raise ValueError('cannot construct class-supported grouped folds; no row-level fallback')
    return result


def auc(labels, scores):
    positives = scores[labels == 1]
    negatives = scores[labels == 0]
    return float(((positives[:, None] > negatives) + .5 * (positives[:, None] == negatives)).mean())


def se(repeat_values):
    return float(np.std(repeat_values, ddof=1) / math.sqrt(len(repeat_values)))


def simplicity(weights):
    # Fewer components, then half-unit, tenth-unit, twentieth-unit constants.
    return (sum(w > 0 for w in weights), sum(w % 10 != 0 for w in weights),
            sum(w % 2 != 0 for w in weights), tuple(-w for w in weights))


def one_se_choice(means, errors, weights, admitted):
    best = min(admitted, key=lambda i: (-means[i], simplicity(weights[i])))
    eligible = [i for i in admitted if means[i] >= means[best] - errors[best] - 1e-12]
    chosen = min(eligible, key=lambda i: simplicity(weights[i]))
    return best, eligible, chosen


def select(rows, names, repeats=5, count=3, seed=16214, prediction_factory=None, positive_weights_only=False):
    validate(rows, names)
    plans = folds(rows, repeats, count, seed)
    cohorts = sorted({r['cohort'] for r in rows})
    x = np.array([[r['features'][n] for n in names] for r in rows])
    y = np.array([r['label'] for r in rows])
    weights = grid(len(names))
    # Scores are functions of fixed features, identical in every fold. No fit on
    # either training or validation fold, nor full-population AUC for selection.
    predictions = x @ (np.array(weights).T / 20)
    values = np.empty((len(weights), repeats, count, len(cohorts)))
    for repeat, plan in enumerate(plans):
        for fold in range(count):
            if prediction_factory is not None:
                predictions = prediction_factory(weights, repeat, fold)
                if predictions.shape != (len(rows), len(weights)) or not np.isfinite(predictions).all():
                    raise ValueError('invalid fixed-grid prediction matrix')
            for co, cohort in enumerate(cohorts):
                ix = np.array([i for i, r in enumerate(rows) if r['cohort'] == cohort and plan[r['cluster']] == fold])
                for candidate in range(len(weights)):
                    values[candidate, repeat, fold, co] = auc(y[ix], predictions[ix, candidate])
    rv = values.mean(axis=(2, 3))
    means = rv.mean(axis=1)
    errors = np.array([se(v) for v in rv])
    evidence, admitted = [], []
    for i, weight in enumerate(weights):
        inc = {}
        for component, w in enumerate(weight):
            if not w or sum(v > 0 for v in weight) == 1:
                continue
            # Compare against best same-support-or-smaller alternative without
            # this component; do not smuggle in a previously absent component.
            alternatives = [j for j, other in enumerate(weights) if other[component] == 0
                            and all(not v or weight[k] > 0 for k, v in enumerate(other))]
            baseline = min(alternatives, key=lambda j: (-means[j], simplicity(weights[j])))
            delta = rv[i] - rv[baseline]
            inc[names[component]] = dict(mean_gain=float(delta.mean()), paired_se=se(delta),
                                         without_weights=dict(zip(names, (v / 20 for v in weights[baseline]))))
        evidence.append(inc)
        # Owner excludes a plain mean as the selected rule. Retain its grid
        # result as an ablation, but do not select a uniform multi-component mix.
        active = [v for v in weight if v]
        uniform_mean = len(active) > 1 and len(set(active)) == 1
        if not uniform_mean and (not positive_weights_only or all(v>0 for v in weight)) and all(v['mean_gain'] > v['paired_se'] + 1e-12 for v in inc.values()):
            admitted.append(i)
    # A failed component-benefit gate is a reportable design gap, never a reason
    # to force positive weights or silently change the admission rule.
    no_admissible = not admitted
    if no_admissible:
        admitted = [i for i,w in enumerate(weights) if (not positive_weights_only or all(v>0 for v in w)) and len(set(v for v in w if v))>1]
    best, eligible, chosen = one_se_choice(means, errors, weights, admitted)
    def summary(i):
        return dict(weights=dict(zip(names, (v / 20 for v in weights[i]))), mean_auc=float(means[i]),
                    se=float(errors[i]), repeat_auc=rv[i].tolist(), inclusion=evidence[i],
                    admitted=i in admitted, one_se_eligible=i in eligible,
                    cohort_auc={co:float(values[i, :, :, c].mean()) for c, co in enumerate(cohorts)})
    hard = [i for i, r in enumerate(rows) if r.get('hard_negative') and r['label'] == 0]
    hard_report = dict(n=len(hard), definition='input tag fixed before selection; diagnostic only')
    if hard:
        hs = predictions[hard, chosen]
        hard_report.update(selected_score_quantiles=np.quantile(hs, [0, .5, .9, 1]).tolist(),
                           component_quantiles={n:np.quantile(x[hard, j], [0, .5, .9, 1]).tolist() for j,n in enumerate(names)},
                           at_or_above_09=int((hs >= .9).sum()), threshold_09='diagnostic, not a match decision')
    return dict(status='no admissible weights; candidate is diagnostic only' if no_admissible else 'tooling rehearsal; not frozen weights', selected=summary(chosen), best=summary(best),
                grid=[summary(i) for i in range(len(weights))], hard_negatives=hard_report,
                protocol=dict(step=.05, repeats=repeats, folds=count, seed=seed, objective='equal macro cohort fold AUC',
                              uniform_mixtures='plain mean is an ablation only, excluded from selection by owner decision',
                              standard_error='SD of repeat-mean AUC / sqrt(repeats); conditional split variability, not population CI',
                              component_admission='paired improvement over best reduced-support grid > one paired repeat SE',
                              one_se='best admitted mean minus its repeat SE; then sparsity, half/tenth/0.05 roundness, component order',
                              group_policy='input cluster stays wholly in one fold; caller must attest cluster provenance'),
                support={co:dict(n=sum(r['cohort']==co for r in rows), positives=sum(r['label'] for r in rows if r['cohort']==co)) for co in cohorts},
                fold_assignments=plans)


def record(fields):
    """Research contract oracle, not the product record implementation."""
    filled = [f for f in fields if f['filled']]
    compared = sum(f['score'] is not None and f['status'] == 'ok' for f in filled)
    result = dict(score=None, compared=compared, coverage=compared/len(fields) if fields else 0)
    if len(filled) < 2:
        return dict(result, status='insufficient')
    for status in ('invalid', 'ambiguous', 'unavailable', 'too_long'):
        if any(f['status'] == status for f in filled):
            return dict(result, status=status)
    if compared != len(filled):
        raise ValueError('filled fields need usable scores or explicit invalid status')
    if any(not math.isfinite(f['weight']) or f['weight'] <= 0 for f in filled):
        raise ValueError('included record fields require positive fixed weights')
    result['score'] = sum(f['weight']*f['score'] for f in filled)/sum(f['weight'] for f in filled)
    return dict(result, status='ok')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--input', type=Path, required=True)
    ap.add_argument('--output', type=Path, required=True)
    ap.add_argument('--components', nargs='+', default=['C', 'JW'])
    args = ap.parse_args()
    if any('heldout' in part.lower() for part in args.input.resolve().parts):
        raise ValueError('exam path forbidden before open/hash')
    payload = args.input.read_bytes()
    data = json.loads(payload)
    if data.get('scope') != 'development-only':
        raise ValueError('explicit development-only manifest required')
    result = select(data['rows'], args.components)
    result['input_sha256'] = hashlib.sha256(payload).hexdigest()
    result['selector_sha256'] = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    result['provenance'] = data.get('provenance', {})
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False) + '\n')


if __name__ == '__main__':
    main()
