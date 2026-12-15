"""Development-only predictive floor calculations; never evaluates a model.

Uses orchestrator-chosen approximations where the closed target design is unknown.
Every file read passes a path guard. Gate updates affect only the two proposals.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
from pathlib import Path

import numpy as np

SEED = 20261215
CHECK_SEED = 20261216
REPLICATES = 20_000
ATTRIBUTION = ('The orchestrator chose the approximations on 2026-12-15; '
               'the owner chose size-aware bounds and the joint 5% failure level.')
STATUS = 'proposed; frozen by commit before heldout4'
APPROXIMATIONS = {
    'messy': 'Most even multiplicities: n-k keys twice, 2k-n once. Randomly assign exactly 30 slots per kind. '
             'Draw within sampled key/kind; if absent, draw only from that key’s other messy requests in the same cohort.',
    'vendor': 'Scale validation source-query clusters by sampling until 60 positive-bearing (duplicate) cluster draws. '
              'Keep every selected cluster’s own positive and negative pairs, including negative-only clusters drawn '
              'before the 60th duplicate cluster. Pair counts vary; this is not an exact 400-entity/521-row reconstruction.',
    'gleif': 'Uniform LEI-component resampling with replacement until 30 alias positives and 74 negatives are filled. '
             'Retain both labels from each shared component draw while their quotas remain open. Only alias-bearing '
             'components supply positives; all validation negatives are eligible. Randomly permute and trim a component’s '
             'rows of each label at its quota; ignore that label after it is full. This approximates unknown target component incidence.',
    'joint': 'Dense and mapping share key/request draws within each group/cohort. Cohorts, groups and identity tasks '
             'are independent. The all-floor joint failure probability is approximate under this assumption.'
}
COHORTS = ('EN_to_DE', 'DE_to_EN', 'same_EN', 'same_DE')
CONFIRM_SHA256 = '674b4b34523b1ab91e6580097b54fbb90b98ad044c54b4e9319ec8e641607809'


def checked_path(path):
    path = Path(path)
    # Check lexical and resolved paths before opening; reject symlink aliases too.
    for candidate in (path, path.resolve()):
        if any('heldout' in part.lower() or 'v2-select' in part.lower()
               or 'dev-select' in part.lower() for part in candidate.parts):
            raise ValueError(f'forbidden development input/output path: {path}')
    return path


def read_json(path):
    return json.loads(checked_path(path).read_text())


def sha256(path):
    return hashlib.sha256(checked_path(path).read_bytes()).hexdigest()


def multiplicities(n, keys):
    """Balanced cluster sizes; orchestrator-chosen approximation for messy cohorts."""
    if not isinstance(n, int) or not isinstance(keys, int) or not 0 < keys <= n:
        raise ValueError('require integer n >= keys > 0')
    q, remainder = divmod(n, keys)
    return np.array([q] * (keys - remainder) + [q + 1] * remainder, dtype=np.int64)


def draw_requests(rng, outcomes, keys, count):
    """Draw requests within each sampled key, retaining paired pipeline outcomes.

    outcomes has key x request [x pipeline] axes. Return one success count per
    sampled key [and pipeline]. Only rectangular per-key pools are accepted here;
    silently padding sparse key/kind cells would change the empirical model.
    """
    outcomes = np.asarray(outcomes)
    keys = np.asarray(keys, dtype=np.int64)
    if outcomes.ndim not in (2, 3) or outcomes.shape[1] == 0 or count <= 0:
        raise ValueError('require key x request [x pipeline] outcomes and count > 0')
    indices = rng.integers(outcomes.shape[1], size=(*keys.shape, count))
    return outcomes[keys[..., None], indices].sum(axis=keys.ndim)


def lower_floor(values, denominator, quantile=.025):
    values = np.asarray(values, dtype=np.float64)
    if denominator <= 0 or values.size == 0 or not np.isfinite(values).all():
        raise ValueError('require finite replicates and a positive denominator')
    q = float(np.quantile(values, quantile, method='linear'))
    # Move one ULP to recover an exact lattice point after floating division.
    return float(np.floor(np.nextafter(q * denominator, np.inf)) / denominator)


def failure_probability(values, floor):
    return float(np.mean(np.asarray(values) < floor))


def joint_failure(values, thresholds):
    if len(values) != len(thresholds) or not values:
        raise ValueError('one threshold per jointly indexed replicate series required')
    return float(np.logical_or.reduce([np.asarray(v) < f for v, f in zip(values, thresholds)]).mean())


def prepare_floor(values, denominator=None, counts=None):
    """Sort once; retain each vendor order statistic's own AUC denominator."""
    values = np.asarray(values, dtype=np.float64)
    if values.ndim != 1 or not values.size or not np.isfinite(values).all():
        raise ValueError('require a finite, nonempty replicate vector')
    order = np.argsort(values, kind='stable')
    if (denominator is None) == (counts is None):
        raise ValueError('provide either a fixed denominator or paired AUC counts')
    if counts is not None:
        p, n = map(np.asarray, counts)
        if p.shape != values.shape or n.shape != values.shape or (p <= 0).any() or (n <= 0).any():
            raise ValueError('positive AUC counts must match replicates')
        return dict(values=values[order], denominators=(2 * p * n)[order])
    if denominator <= 0:
        raise ValueError('positive denominator required')
    return dict(values=values[order], denominator=denominator)


def floor_at_quantile(spec, q):
    if not 0 <= q <= 1:
        raise ValueError('quantile must be in [0, 1]')
    values = spec['values']
    if 'denominator' in spec:
        return lower_floor(values, spec['denominator'], q)
    index = int(np.floor(q * (len(values) - 1)))
    return lower_floor([values[index]], int(spec['denominators'][index]))


def calibrate_quantile(values, specs, target=.05):
    """Maximal feasible common q, with adjacent-float evidence at the boundary.

    Rounded floors and their union failure count are nondecreasing in q. Binary
    search therefore finds the closest attainable failure probability from below,
    not just a grid approximation to q. No check replicates enter this function.
    """
    if len(values) != len(specs) or not values or not 0 <= target < 1:
        raise ValueError('require paired replicate vectors/specs and a target in [0, 1)')

    def evaluate(q):
        floors = [floor_at_quantile(spec, q) for spec in specs]
        return floors, joint_failure(values, floors)

    low, high = 0., 1.
    low_floors, low_failure = evaluate(low)
    high_floors, high_failure = evaluate(high)
    if low_failure > target:
        raise ValueError('even q=0 exceeds target')
    if high_failure <= target:
        return dict(q=1., floors=high_floors, failure_probability=high_failure,
                    next_q=None, next_failure_probability=None, next_floors=None)
    while True:
        mid = low + (high - low) / 2
        if mid == low or mid == high:
            break
        floors, failure = evaluate(mid)
        if failure <= target:
            low, low_floors, low_failure = mid, floors, failure
        else:
            high, high_floors, high_failure = mid, floors, failure
    return dict(q=low, floors=low_floors, failure_probability=low_failure,
                next_q=high, next_failure_probability=high_failure, next_floors=high_floors)


def auc(positive, negative):
    positive, negative = np.asarray(positive), np.sort(np.asarray(negative))
    if positive.size == 0 or negative.size == 0:
        raise ValueError('AUC requires both labels')
    left = np.searchsorted(negative, positive, side='left')
    right = np.searchsorted(negative, positive, side='right')
    return float(((left + right) / 2).sum() / (positive.size * negative.size))


def auc_floor(values, positive_count, negative_count):
    # Half-credit ties give a lattice with step 1/(2 P N).
    return lower_floor(values, 2 * positive_count * negative_count)


def bootstrap_original(outcomes, cohort, rng, replicates=REPLICATES):
    """Two-stage bootstrap, paired across dense and mapping pipelines."""
    if cohort not in COHORTS:
        raise ValueError('unknown cohort')
    outcomes = np.asarray(outcomes)
    if outcomes.ndim != 3 or not np.isin(outcomes, [0, 1]).all():
        raise ValueError('require binary key x request x pipeline outcomes')
    outcomes = outcomes.astype(np.int64)
    mult = multiplicities(300, 100 if '_to_' in cohort else 200)
    keys = rng.integers(len(outcomes), size=(replicates, len(mult)))
    result = np.zeros((replicates, outcomes.shape[2]), dtype=np.int64)
    for count in np.unique(mult):
        result += draw_requests(rng, outcomes, keys[:, mult == count], int(count)).sum(axis=1)
    return result / 300


def load_materials(spike, mapping_path):
    spike = checked_path(spike)
    confirm_path = spike / 'dev-confirm.json'
    if sha256(confirm_path) != CONFIRM_SHA256:
        raise ValueError('frozen confirmation snapshot hash mismatch')
    confirm = read_json(confirm_path)
    mapping = read_json(mapping_path)
    if mapping['pipeline'] != 'granite-True-None--retrieval' or mapping['exact_hits'] != 1920:
        raise ValueError('require the confirmed Granite + numbers pipeline')
    if mapping['source_sha256']['dev-confirm.json'] != CONFIRM_SHA256:
        raise ValueError('mapping confirmation snapshot mismatch')
    rows = confirm['truth']['materials']
    if len(rows) != 1920 or any(r['dev_split'] != 'dev-confirm' for r in rows):
        raise ValueError('require the 1920 frozen confirmation requests')
    by_id = {r['request_id']: r for r in mapping['records']}
    if len(by_id) != 1920 or set(by_id) != {r['record_id'] for r in rows}:
        raise ValueError('mapping request IDs do not match confirmation')
    score_path = spike / 'embed/granite/dev-confirm/scores.npy'
    metadata_path = spike / 'embed/granite/dev-confirm/complete.json'
    metadata = read_json(metadata_path)
    if metadata['input_sha256'] != CONFIRM_SHA256:
        raise ValueError('dense confirmation snapshot mismatch')
    scores = np.load(checked_path(score_path), allow_pickle=False)
    catalogue = sorted(confirm['truth']['catalogue'], key=lambda r: r['material_no'])
    if scores.shape != (1920, len(catalogue)) or not np.isfinite(scores).all():
        raise ValueError('invalid dense score matrix')
    winners = np.asarray([r['material_no'] for r in catalogue])[scores.argmax(axis=1)]
    result = []
    for row, winner in zip(rows, winners):
        mapped = by_id[row['record_id']]
        if any(mapped[k] != row[k] for k in ('cohort', 'group')) or mapped['gold_id'] != row['material_no']:
            raise ValueError('mapping labels do not match confirmation')
        if mapped['spike_correct'] != mapped['extension_correct']:
            raise ValueError('mapping pipeline parity mismatch')
        result.append(dict(key=row['material_no'], cohort=row['cohort'], group=row['group'],
                           kind=row['perturbation'], dense=int(winner == row['material_no']),
                           numbers=int(mapped['spike_correct'])))
    paths = [confirm_path, mapping_path, score_path, metadata_path]
    return result, {str(p): sha256(p) for p in paths}


def collapse_pairs(rows, scores):
    """The frozen round-3 metric: max of the two orientation scores."""
    groups = {}
    for row in rows:
        groups.setdefault(row['group'], []).append(row)
    result = []
    for group in sorted(groups):
        pair = groups[group]
        if len(pair) != 2 or {r['id'].rsplit(':', 1)[-1] for r in pair} != {'ab', 'ba'}:
            raise ValueError('expected exactly two orientations per pair')
        if pair[0]['label'] != pair[1]['label']:
            raise ValueError('inconsistent orientation labels')
        result.append(dict(pair[0], score=max(scores[r['id']] for r in pair)))
    return result


def identity_estimates(spike):
    """Read validation pairs only. No target AUC design is inferred from totals."""
    inputs = spike.parent.parent / 'round3/inputs.json'
    scores_path = spike / 'identity/granite/scores.json'
    vendors_path = spike.parent.parent / 'round3/validation/vendors_truth.csv'
    data = read_json(inputs)
    if any(r['split'] != 'validation' for kind in ('vendors', 'pairs') for r in data['truth'][kind]):
        raise ValueError('require round-3 validation only')
    scores = {r['id']: r['score'] for r in read_json(scores_path)}
    with checked_path(vendors_path).open() as stream:
        entities = {r['record_id']: r['entity_id'] for r in csv.DictReader(stream)}
    parents = {}

    def find(key):
        parents.setdefault(key, key)
        if parents[key] != key:
            parents[key] = find(parents[key])
        return parents[key]

    for row in data['truth']['pairs']:
        if row['other_lei']:
            parents[find(row['other_lei'])] = find(row['lei'])
        else:
            find(row['lei'])
    components = {r['pair_id']: find(r['lei']) for r in data['truth']['pairs']}
    pairs = collapse_pairs([r for r in data['pairs'] if r['task'] in ('vendors', 'gleif')], scores)
    pools = {}
    result = []
    for task, cohort in [('vendors', 'all'), ('gleif', 'alias'), ('gleif', 'rename'), ('gleif', 'all')]:
        subset = [r for r in pairs if r['task'] == task and
                  (cohort == 'all' or not r['label'] or bool(r['rename']) == (cohort == 'rename'))]
        positives = [r['score'] for r in subset if r['label']]
        negatives = [r['score'] for r in subset if not r['label']]
        clusters = {entities[r['group'].split(':')[1]] if task == 'vendors'
                    else components[r['group'].split(':')[-1]] for r in subset}
        grouped = {key: ([], []) for key in sorted(clusters)}
        for r in subset:
            key = entities[r['group'].split(':')[1]] if task == 'vendors' else components[r['group'].split(':')[-1]]
            grouped[key][0 if r['label'] else 1].append(r['score'])
        pools[f'{task}.{cohort}'] = list(grouped.values())
        result.append(dict(task=task, cohort=cohort, development_estimate=auc(positives, negatives),
                           development_positive=len(positives), development_negative=len(negatives),
                           development_clusters=len(clusters), gated=cohort not in ('rename',) and
                           (task == 'vendors' or cohort == 'alias'),
                           cluster_policy='source-query entity conditional on fixed candidate pool'
                           if task == 'vendors' else 'connected LEI component'))
    return result, {str(p): sha256(p) for p in (inputs, scores_path, vendors_path)}, pools


def bootstrap_messy(rows, target_keys, rng, replicates=REPLICATES):
    keys = sorted({r['key'] for r in rows})
    mult = multiplicities(120, target_keys)
    all_pools = [[r for r in rows if r['key'] == key] for key in keys]
    width = max(map(len, all_pools))
    pools = np.zeros((len(keys), 4, width, 2), dtype=np.int64)
    lengths = np.zeros((len(keys), 4), dtype=np.int64)
    missing = np.zeros((len(keys), 4), dtype=bool)
    for i, candidates in enumerate(all_pools):
        for j, kind in enumerate('abcd'):
            pool = [r for r in candidates if r['kind'] == kind]
            missing[i, j] = not pool
            pool = pool or candidates
            lengths[i, j] = len(pool)
            pools[i, j, :len(pool)] = [[r['dense'], r['numbers']] for r in pool]
    selected = rng.integers(len(keys), size=(replicates, target_keys))
    slots = np.repeat(selected, mult, axis=1)
    kinds = rng.permuted(np.tile(np.repeat(np.arange(4), 30), (replicates, 1)), axis=1)
    requests = (rng.random(slots.shape) * lengths[slots, kinds]).astype(np.int64)
    values = pools[slots, kinds, requests].sum(axis=1) / 120
    fallback = missing[slots, kinds]
    return values, dict(fallback_requests=int(fallback.sum()), total_requests=replicates * 120,
                        fallback_rate=float(fallback.mean()),
                        fallback_per_kind={k: int((fallback & (kinds == j)).sum()) for j, k in enumerate('abcd')},
                        requested_per_kind=dict.fromkeys('abcd', replicates * 30),
                        keys_once=int((mult == 1).sum()), keys_twice=int((mult == 2).sum()))


def bootstrap_vendor(clusters, rng, replicates=REPLICATES, return_counts=False):
    """Negative-binomial stopping at 60 duplicate-bearing cluster draws.

    Conditional multinomial counts are equivalent to drawing clusters uniformly
    one at a time until the 60th positive-bearing cluster, without the ordering.
    No within-cluster pair resampling: every selected pair is retained.
    """
    positive = [i for i, (p, _) in enumerate(clusters) if p]
    negative_only = [i for i, (p, _) in enumerate(clusters) if not p]
    if not positive or not any(n for _, n in clusters):
        raise ValueError('vendor bootstrap requires positive and negative pairs')
    weights = np.zeros((replicates, len(clusters)), dtype=np.int64)
    weights[:, positive] = rng.multinomial(60, np.full(len(positive), 1 / len(positive)), size=replicates)
    if negative_only:
        failures = rng.negative_binomial(60, len(positive) / len(clusters), size=replicates)
        weights[:, negative_only] = rng.multinomial(failures, np.full(len(negative_only), 1 / len(negative_only)))
    p_counts = np.array([len(p) for p, _ in clusters])
    n_counts = np.array([len(n) for _, n in clusters])
    wins = np.zeros((len(clusters), len(clusters)))
    for i, (p, _) in enumerate(clusters):
        for j, (_, n) in enumerate(clusters):
            if p and n:
                x, y = np.asarray(p)[:, None], np.asarray(n)[None, :]
                wins[i, j] = (x > y).sum() + .5 * (x == y).sum()
    pc, nc = weights @ p_counts, weights @ n_counts
    if (nc == 0).any():
        raise ValueError('vendor replicate lacks negatives; do not silently discard')
    values = ((weights @ wins) * weights).sum(axis=1) / (pc * nc)
    # The denominator varies under the specified cluster scaling. Use an observed
    # lower order statistic, attainable under that replicate's retained pairs.
    index = np.argsort(values, kind='stable')[int(np.floor(.025 * (replicates - 1)))]
    floor = auc_floor([values[index]], int(pc[index]), int(nc[index]))
    audit = dict(positive_min=int(pc.min()), positive_max=int(pc.max()),
                        negative_min=int(nc.min()), negative_max=int(nc.max()),
                        positive_mean=float(pc.mean()), negative_mean=float(nc.mean()),
                        source_clusters=len(clusters), source_duplicate_clusters=len(positive),
                        target_duplicate_draws=60, floor=floor,
                        floor_positive=int(pc[index]), floor_negative=int(nc[index]),
                        quantile_method='lower observed order statistic; round down on its own 1/(2 P N) lattice')
    return (values, audit, (pc, nc)) if return_counts else (values, audit)


def bootstrap_alias(clusters, rng, replicates=REPLICATES):
    return np.array([auc(*draw_component_pairs(clusters, 30, 74, rng)) for _ in range(replicates)])


def draw_component_pairs(clusters, positive_count, negative_count, rng):
    """Share the sampled LEI component across labels until each quota is full."""
    if positive_count <= 0 or negative_count <= 0 or not any(p for p, _ in clusters) or not any(n for _, n in clusters):
        raise ValueError('require positive quotas and both labels in the component pool')
    positive, negative = [], []
    while len(positive) < positive_count or len(negative) < negative_count:
        p, n = clusters[int(rng.integers(len(clusters)))]
        if p and len(positive) < positive_count:
            positive.extend(rng.permutation(p)[:positive_count - len(positive)].tolist())
        if n and len(negative) < negative_count:
            negative.extend(rng.permutation(n)[:negative_count - len(negative)].tolist())
    return positive, negative


def material_report(rows, seed=SEED, replicates=REPLICATES):
    rng = np.random.default_rng(seed)
    report, series, audits = [], {}, {}
    for group in ('original', 'messy'):
        for cohort, messy_keys in zip(COHORTS, (78, 77, 88, 85)):
            subset = [r for r in rows if r['group'] == group and r['cohort'] == cohort]
            keys = sorted({r['key'] for r in subset})
            n = 300 if group == 'original' else 120
            target_keys = (100 if '_to_' in cohort else 200) if group == 'original' else messy_keys
            if len(subset) != 240:
                raise ValueError('unexpected confirmation cohort size')
            if group == 'original':
                pools = [[[r['dense'], r['numbers']] for r in subset if r['key'] == key] for key in keys]
                if len({len(p) for p in pools}) != 1:
                    raise ValueError('unexpected original confirmation multiplicities')
                values = bootstrap_original(np.asarray(pools), cohort, rng, replicates)
            else:
                values, audits[cohort] = bootstrap_messy(subset, target_keys, rng, replicates)
            for i, (pipeline, field) in enumerate((('dense', 'dense'), ('granite+numbers', 'numbers'))):
                metric = f'materials.{group}.{cohort}.recall_at_1'
                floor = lower_floor(values[:, i], n)
                report.append(dict(pipeline=pipeline, group=group, cohort=cohort, metric=metric,
                                   development_estimate=float(np.mean([r[field] for r in subset])),
                                   development_n=len(subset), development_keys=len(keys), target_n=n,
                                   target_keys=target_keys, floor=floor, gated=True,
                                   fail_probability=failure_probability(values[:, i], floor)))
                series[(pipeline, metric)] = values[:, i]
    return report, series, audits


def merge_gates(old, proposals):
    if set(proposals) != {'text_embed_granite', 'text_map_to_catalogue'}:
        raise ValueError('only the two Granite proposals may be updated')
    for key in proposals:
        if key in old and old[key].get('status') != STATUS:
            raise ValueError(f'refusing to overwrite non-proposed gate {key}')
    return {**old, **proposals}


def gate_proposals(result):
    proposals = {}
    for entry, pipeline in [('text_embed_granite', 'dense'), ('text_map_to_catalogue', 'granite+numbers')]:
        rows = [r for r in result['rows'] if r['pipeline'] == pipeline and r['gated']]
        proposals[entry] = dict(status=STATUS, model='granite-embedding-278m-multilingual',
            revision='a9cb5338491faf32b73dd17b714a31821c021bbf', pipeline=pipeline,
            floors={r['metric']: r['floor'] for r in rows},
            old_per_floor_025_floors={r['metric']: r['old_per_floor_025_floor'] for r in rows},
            per_floor_failure={r['metric']: r['fail_probability'] for r in rows},
            derivation='Common predictive quantile calibrated jointly across all 18 floors to the closest '
                       'attainable simulated union failure probability <= 5%, using 20000 cluster bootstrap replicates; '
                       'recall and fixed-count AUC rounded down to their attainable score lattice; '
                       'vendor variable-denominator AUC uses an observed lower order statistic.',
            seed=SEED, replicates=REPLICATES, approximations=APPROXIMATIONS,
            attribution=ATTRIBUTION, calibration=result['calibration'],
            messy_fallback=result['messy_fallback'],
            parity=dict(fp32_cosine_min=.999, first_hit='identical except swaps whose HF score gap is <= 0.002',
                        hf_score_gap_max=.002),
            failure_probability=result['joint_failure'][entry],
            combined_failure_probability=result['joint_failure']['all_gated'],
            independent_check_failure_probability=result['independent_check_joint_failure'][entry],
            independent_check_combined_failure_probability=result['independent_check_joint_failure']['all_gated'],
            report='bench/text/granite-floors.json', report_sha256=result['report_sha256'])
    return proposals


def write_markdown(path, result):
    lines = ['# Proposed Granite floors', '',
        '**Proposed, not frozen or approved.** No heldout4 file was opened, read or hashed. '
        'Design counts come only from the two fixture README files at main `13cefe5`. '
        + ATTRIBUTION, '',
        'Development materials are frozen **v2-confirm**, with 240 requests per group/cohort. '
        'Dense outcomes come from the spike; Granite + numbers matches the 1,920/1,920 PR #165 parity record. '
        'Identity metrics use round-3 validation pairs. No v2-select outcomes or new inference are used.', '',
        '| Pipeline | Group | Cohort / metric | Development estimate | Heldout4 n / keys | Floor at q | Per-floor failure (calibration) | Old 2.5% floor |',
        '|---|---|---|---:|---|---:|---:|---:|']
    for r in result['rows']:
        target = f"{r['target_n']} / {r['target_keys']}" if r['group'] in ('original', 'messy') else r['target_design']
        floor = f"{r['floor']:.9f}" if r['gated'] else 'report only'
        failure = f"{r['fail_probability']:.3%}" if r['gated'] else 'not gated'
        old_floor = f"{r['old_per_floor_025_floor']:.9f}" if r['gated'] else 'not gated'
        lines.append(f"| {r['pipeline']} | {r['group']} | {r['cohort']} / {'recall@1' if r['group'] in ('original', 'messy') else 'AUC'} | {r['development_estimate']:.9f} | {target} | {floor} | {failure} | {old_floor} |")
    j = result['joint_failure']
    check = result['independent_check_joint_failure']
    calibration = result['calibration']
    selected = calibration['selection']
    lines += ['', f"**Common quantile q = {calibration['common_quantile']!r}** "
              f"(quantile level {100 * calibration['common_quantile']:.9f}%). "
              f"**Calibration joint failure: {j['all_gated']:.3%}** across all 18 gated floors; "
              f"dense entry {j['text_embed_granite']:.3%}, mapping entry {j['text_map_to_catalogue']:.3%}. "
              f"The old per-floor 2.5% thresholds had joint failure {result['old_per_floor_025_joint_failure']['all_gated']:.3%}.", '',
              f"**Independent check joint failure: {check['all_gated']:.3%}** on 20,000 fresh replicates "
              f"with seed {CHECK_SEED}; dense entry {check['text_embed_granite']:.3%}, mapping entry "
              f"{check['text_map_to_catalogue']:.3%}. Floors were fixed before this check; its results were not used "
              'to select or adjust q. Per-floor check rates are in the JSON.', '',
              f"The monotone search selects the largest feasible floating-point q on [0,1]. Its adjacent next "
              f"q = {selected['next_q']!r} gives union failure {selected['next_failure_probability']:.3%}, "
              'above 5%; no closer feasible failure rate is available under the specified rounding rules. '
              'The union is computed on jointly indexed replicates, pairing pipelines within a cohort and '
              'assuming independent cohorts, groups and identity tasks. The 5% calibration is conditional on '
              'these approximations and the empirical development model, not a population-wide guarantee.', '',
              '## Method and orchestrator-chosen approximations', '',
              'NumPy PCG64 seed 20261215; 20,000 replicates. First resample development keys with replacement, '
              'then requests within each sampled key. Original directional cohorts use 100 keys × 3 requests; '
              'same-language cohorts use 100 × 1 and 100 × 2. No-match requests are excluded. '
              'Dense and mapping always use the same request draw. Failure means strictly below the floor.', '']
    lines += [f'- **{name}:** {description}' for name, description in APPROXIMATIONS.items()]
    lines += ['', 'Messy missing-kind fallback counts (both pipelines share each fallback):', '']
    for cohort, a in result['messy_fallback'].items():
        lines.append(f"- {cohort}: {a['fallback_requests']:,}/{a['total_requests']:,} ({a['fallback_rate']:.3%}); "
                     f"{a['keys_once']} keys once, {a['keys_twice']} twice per replicate. "
                     f"Fallback counts a/b/c/d: {' / '.join(str(a['fallback_per_kind'][k]) for k in 'abcd')}.")
    v = result['vendor_scaling']
    lines += ['', f"Vendor validation has {v['source_clusters']} source-query clusters, {v['source_duplicate_clusters']} "
              f"positive-bearing. Scaling to 60 duplicate draws gives {v['positive_min']}–{v['positive_max']} positive "
              f"and {v['negative_min']}–{v['negative_max']} negative pairs per replicate. No fixed heldout pair denominator "
              'is inferred from 400 entities / 60 duplicate groups / 521 rows.', '',
              'Recall uses the linear q quantile rounded down to 1/n. Alias AUC uses the same q rounded '
              'down to 1/(2 × 30 × 74), allowing half-credit ties. Vendor AUC uses the lower observed q order '
              f"statistic, on that replicate’s 1/{v['selected_floor_lattice_denominator']} lattice; "
              'its denominator varies under the specified scaling. The old 2.5% comparison uses the exact '
              'same calibration replicates and rounding rules. All AUCs collapse the two orientations by maximum score. '
              'Alias uses alias positives and all negatives; rename and all-pairs AUC are reported only as development estimates.', '',
              'These predictive plug-in bounds assume development outcomes represent future requests. They are not '
              'confidence bounds for the unknown population performance. Sparse empirical pools cannot generate unseen errors. '
              'Choosing q on calibration replicates can be optimistic; the separate '
              'seed check measures failure without retuning. Monte Carlo variation and the labelled '
              'design approximations remain. Material streams use each run’s seed directly, and identity streams '
              'use SeedSequence([seed, 1]).', '',
              'Parity is unchanged: per-text cosine ≥ 0.999 against HF fp32; first hit identical except swaps whose '
              'HF score gap is ≤ 0.002. Neither q8 registration nor other gate entries are changed.', '',
              'Exact values, fallback counts, development counts and source/tool hashes are in '
              '[granite-floors.json](granite-floors.json). Reproduce with:', '', '```sh',
              'OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 uv run --frozen --project tools/export_text/granite python tools/export_text/granite/floors.py --spike ../anofox-tabular-text-spike/spike/text/round4/r4b --mapping ../anofox-tabular-text-f/bench/text/catalogue-granite-parity.json --output bench/text/granite-floors.json --gates bench/text/gates.json',
              '```', '']
    checked_path(path).write_text('\n'.join(lines))


def simulate(rows, identity, pools, seed):
    report, series, audits = material_report(rows, seed=seed)
    specs = {(r['pipeline'], r['metric']): prepare_floor(series[(r['pipeline'], r['metric'])], r['target_n'])
             for r in report}
    rng = np.random.default_rng(np.random.SeedSequence([seed, 1]))
    vendor_values, vendor_audit, counts = bootstrap_vendor(pools['vendors.all'], rng, return_counts=True)
    alias_values = bootstrap_alias(pools['gleif.alias'], rng)
    for row in identity:
        metric = f"{row['task']}.{row['cohort']}.auc"
        gated = row['gated']
        value = vendor_values if row['task'] == 'vendors' else alias_values
        floor = vendor_audit['floor'] if row['task'] == 'vendors' else auc_floor(alias_values, 30, 74)
        design = '400 entities / 60 duplicate groups / 521 rows; pair n varies' if row['task'] == 'vendors' else {
            'alias': '30 positive + 74 negative / components approximated',
            'rename': '44 positive + 74 negative / components unknown',
            'all': '74 positive + 74 negative / components unknown'}[row['cohort']]
        report.append(dict(row, pipeline='dense', group=row['task'], metric=metric,
                           target_design=design, floor=floor if gated else None,
                           fail_probability=failure_probability(value, floor) if gated else None))
        if gated:
            series[('dense', metric)] = value
            specs[('dense', metric)] = prepare_floor(value, counts=counts) if row['task'] == 'vendors' else prepare_floor(value, 2 * 30 * 74)
    return report, series, specs, audits, vendor_audit


def joint_summary(report, series, floor_field='floor'):
    joint = {}
    for name, pipeline in [('text_embed_granite', 'dense'), ('text_map_to_catalogue', 'granite+numbers'), ('all_gated', None)]:
        selected = [r for r in report if r['gated'] and (pipeline is None or r['pipeline'] == pipeline)]
        joint[name] = joint_failure([series[(r['pipeline'], r['metric'])] for r in selected], [r[floor_field] for r in selected])
    return joint


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--spike', type=Path, required=True)
    parser.add_argument('--mapping', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--gates', type=Path)
    args = parser.parse_args()
    output = checked_path(args.output)
    if output.name == 'gates.json':
        raise ValueError('use --gates for the bounded gate update')
    rows, hashes = load_materials(args.spike, args.mapping)
    identity, identity_hashes, pools = identity_estimates(args.spike)
    hashes.update(identity_hashes)
    hashes[str(Path(__file__))] = sha256(Path(__file__))
    report, series, specs, audits, vendor_audit = simulate(rows, identity, pools, SEED)
    keys = [(r['pipeline'], r['metric']) for r in report if r['gated']]
    selected = calibrate_quantile([series[k] for k in keys], [specs[k] for k in keys])
    q = selected['q']
    for row in report:
        if not row['gated']:
            continue
        key = (row['pipeline'], row['metric'])
        row['old_per_floor_025_floor'] = row['floor']
        row['old_per_floor_025_failure'] = row['fail_probability']
        row['floor'] = floor_at_quantile(specs[key], q)
        row['fail_probability'] = failure_probability(series[key], row['floor'])
    joint = joint_summary(report, series)
    # The independent check is generated only after selection is complete. It
    # evaluates these fixed floors and never feeds back into the search.
    _, check_series, _, check_audits, check_vendor = simulate(rows, identity, pools, CHECK_SEED)
    for row in report:
        if row['gated']:
            row['check_failure_probability'] = failure_probability(check_series[(row['pipeline'], row['metric'])], row['floor'])
    check_joint = joint_summary(report, check_series)
    vendor_spec = specs[('dense', 'vendors.all.auc')]
    vendor_index = int(np.floor(q * (REPLICATES - 1)))
    for field in ('floor', 'floor_positive', 'floor_negative'):
        vendor_audit['old_per_floor_025_' + field] = vendor_audit.pop(field)
        check_vendor.pop(field)
    check_vendor.pop('quantile_method')
    vendor_audit['floor_at_q'] = floor_at_quantile(vendor_spec, q)
    vendor_audit['selected_floor_lattice_denominator'] = int(vendor_spec['denominators'][vendor_index])
    calibration = dict(target_joint_failure=.05, common_quantile=q, selection=selected,
                       floor_order=[dict(pipeline=k[0], metric=k[1]) for k in keys],
                       method='Binary search for the largest feasible floating-point q on [0,1]; '
                              'adjacent next_q has union failure above 5%, proving no closer feasible lattice step.',
                       independent_check_seed=CHECK_SEED, independent_check_identity_seed=[CHECK_SEED, 1],
                       independent_check_replicates=REPLICATES, check_used_for_selection=False)
    result = dict(status=STATUS, seed=SEED, identity_seed=[SEED, 1], replicates=REPLICATES,
                  design_documentation_commit='13cefe5', numpy_version=np.__version__,
                  sources_sha256=hashes, approximations=APPROXIMATIONS, attribution=ATTRIBUTION, rows=report,
                  messy_fallback=audits, vendor_scaling=vendor_audit, joint_failure=joint,
                  old_per_floor_025_joint_failure=joint_summary(report, series, 'old_per_floor_025_floor'),
                  calibration=calibration, independent_check_joint_failure=check_joint,
                  independent_check_messy_fallback=check_audits, independent_check_vendor_scaling=check_vendor)
    output.write_text(json.dumps(result, indent=2) + '\n')
    write_markdown(output.with_suffix('.md'), result)
    if args.gates:
        result['report_sha256'] = sha256(output)
        old = read_json(args.gates)
        updated = merge_gates(old, gate_proposals(result))
        checked_path(args.gates).write_text(json.dumps(updated, indent=2) + '\n')


if __name__ == '__main__':
    main()
