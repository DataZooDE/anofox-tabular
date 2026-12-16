"""Proposal from the spent H4 exam, not a heldout5 evaluator.

Only git metadata/README and the frozen names-only alias rule can see H5.
No model loading, extension execution, gate writing, or reserved-score reader.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import re
import subprocess

import numpy as np
import floors as base

SEED, CHECK_SEED, REPLICATES = 20261215, 20261216, 20_000
DESIGN_COMMIT = '840f39b'
COHORTS = base.COHORTS
KIND = dict(reformatted='a', equivalent='b', omitted='c', extra_number='d')
APPROXIMATIONS = {
    'materials': 'Uniform source-key draws with replacement, then uniform within-key requests; source pools can be ragged. '
                 'Target multiplicities are the most even layout, including original same-language 100 keys once/100 twice. '
                 'This ignores association between a source key’s multiplicity and difficulty.',
    'messy': 'Exactly 30 slots per kind, randomly assigned across the most-even key slots. If the sampled key lacks '
             'the requested kind, draw only from that key’s other messy requests in the same cohort; report fallback rates.',
    'vendor': 'Draw H4 source-query clusters uniformly with replacement until 201 positive pairs are accumulated. '
              'Keep each selected cluster’s negatives, including negative-only draws. Randomly trim positives in the last '
              'cluster to 201. Negative count and duplicate-group count vary; the 135259 full-universe H5 negatives are NOT '
              'the frozen top-three/hard-negative evaluation pool. This scaling does not reconstruct 400 entities or exactly 60 groups.',
    'alias': 'Pool H4 and Round-3 validation visible-link positives and all negatives, with source-qualified connected-LEI '
             'components. Compare positives and negatives across the pooled source sets. Draw components with replacement, '
             'sharing labels until quotas fill; random final-component trimming gives 32 visible positives and 214 negatives. '
             'This conservative empirical alternative assumes comparable score scales across sources and is not a formal coverage guarantee.',
    'joint': 'Dense and Tversky share request draws within each group/cohort. Groups, cohorts, vendors and aliases are '
             'independent for joint simulation; real cross-cohort shared-key dependence is not reconstructed.'
}


def checked_path(path):
    path = Path(path)
    for p in (path, path.resolve()):
        if any(re.search(r'heldout(?:[1235-9]|$)', part.lower()) for part in p.parts):
            raise ValueError('reserved input forbidden; H5 access is names-only via fixed git projection')
    return path


def read_json(path):
    return json.loads(checked_path(path).read_text())


def sha(path):
    return hashlib.sha256(checked_path(path).read_bytes()).hexdigest()


def load_rules(spike, hashes):
    path = spike / 'spike/text/round6/scoring_rules.py'
    old = spike / 'spike/text/round7/prior-module.py'
    freeze = read_json(spike / 'spike/text/round6/rule-freeze.json')
    if sha(old) != freeze['hashes']['scoring_rules.py'] or not path.read_bytes().startswith(old.read_bytes()):
        raise ValueError('frozen round6 alias rule prefix changed')
    hashes['frozen_round6_prefix'] = sha(old)
    hashes['round6/scoring_rules.py'] = sha(path)
    spec = importlib.util.spec_from_file_location('h5_frozen_rules', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def design(repo, rules):
    """H5 boundary: two fixed git blobs, no arbitrary data path or model scores."""
    def blob(name):
        if name not in ('test/data/text/README.md', 'test/data/text/gleif_de_pairs_heldout5.csv'):
            raise ValueError('only design documentation and names-only alias classification allowed')
        return subprocess.check_output(['git', 'show', f'{DESIGN_COMMIT}:{name}'], cwd=repo).decode()
    doc = blob('test/data/text/README.md')
    section = doc.split('## Reserved heldout5 matching gate', 1)[1]
    material = {}
    direction = {'EN -> DE': 'EN_to_DE', 'DE -> EN': 'DE_to_EN', 'same EN': 'same_EN', 'same DE': 'same_DE'}
    for line in section.splitlines():
        fields = [x.strip() for x in line.strip('|').split('|')]
        if len(fields) == 4 and fields[0] in ('original', 'messy_specification') and fields[1] in direction:
            group = 'messy' if fields[0] == 'messy_specification' else 'original'
            material[f'{group}.{direction[fields[1]]}'] = dict(n=int(fields[2]), keys=int(fields[3]))
    if len(material) != 8:
        raise ValueError('documented target cohorts not found')
    match = re.search(r'\|\s*400\s*\|\s*521\s*\|\s*60\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|', section)
    if not match:
        raise ValueError('documented vendor counts not found')
    # Only names enter alias_link. Source labels select aliases, as in the
    # frozen task definition. LEIs, truth links and all other fields are ignored.
    projected = [(r['legal_name'], r['variant_name'], r['is_match'], r['is_rename'])
                 for r in csv.DictReader(io.StringIO(blob('test/data/text/gleif_de_pairs_heldout5.csv')))]
    aliases = [(a, b) for a, b, label, rename in projected if label == 'true' and rename != 'true']
    visible = sum(rules.alias_link(a, b) == 'visible_link' for a, b in aliases)
    negative = sum(label != 'true' for _, _, label, _ in projected)
    if len(aliases) != 60 or negative != 214:
        raise ValueError('documented alias/negative counts differ')
    return dict(commit=DESIGN_COMMIT, materials=material, vendor_positive=int(match[1]),
                vendor_full_universe_negative=int(match[2]), alias_positive=len(aliases),
                visible_link_positive=visible, no_visible_link_positive=len(aliases)-visible,
                alias_negative=negative, alias_name_rule='round6-v1 alias_link; names only, no model',
                readme_sha256=hashlib.sha256(doc.encode()).hexdigest(),
                alias_projection_sha256=hashlib.sha256(json.dumps(projected).encode()).hexdigest())


def verify_baseline(winners, catalogue_ids, mapped):
    if len(winners) != len(mapped) or any(row['i'] != i or row['match_id'] != catalogue_ids[int(w)]
                                       for i, (w, row) in enumerate(zip(winners, mapped))):
        raise ValueError('Round7 Jaccard baseline does not reproduce every exam winner')


def alias_auc(rows, link):
    p = [r['score'] for r in rows if r['label'] and (link == 'all' or r['link'] == link)]
    n = [r['score'] for r in rows if not r['label']]
    return base.auc(p, n)


def alias_clusters(rows):
    groups = {}
    for r in rows:
        if r['label'] and r['link'] != 'visible_link':
            continue
        key = (r['source'], r['key'])
        groups.setdefault(key, ([], []))[0 if r['label'] else 1].append(r['score'])
    return [groups[k] for k in sorted(groups)]


def load_reference(repo, spike, fixtures, rules, hashes):
    def read(path, label):
        hashes[label] = sha(path)
        return read_json(path)
    exam = read(repo / 'bench/text/granite-heldout4.json', 'exam_report')
    data = read(spike / 'spike/text/round5/spent.json', 'spent_input')
    r7 = read(spike / 'spike/text/round7/results/spent/materials.json', 'round7_spent_results')
    complete = read(spike / 'spike/text/round7/results/spent/complete.json', 'round7_spent_complete')
    selection = read(spike / 'spike/text/round7/selection.json', 'round7_selection')
    if (selection['beta'], selection['weight']) != (.25, .75):
        raise ValueError('owner Tversky settings do not match saved results')
    if complete['input_sha256'] != hashlib.sha256(json.dumps(data, sort_keys=True).encode()).hexdigest():
        raise ValueError('spent snapshot hash mismatch')
    cache = repo / 'bench/text/granite-heldout4.cache'
    manifest = read(cache / 'manifest.json', 'exam_manifest')
    mapped = read(cache / 'mapping.json', 'exam_mapping')
    cat = sorted(data['truth']['catalogue'], key=lambda x: x['material_no'])
    ids = [r['material_no'] for r in cat]
    verify_baseline(r7['baseline']['winners'], ids, mapped)
    unique, indices = {}, []
    for row in data['feed']['records']:
        key = (row['text'], row['kind'])
        if key not in unique:
            unique[key] = len(unique)
        indices.append(unique[key])
    records = [dict(record_id=str(i), text=k[0], kind=k[1]) for k, i in unique.items()]
    if hashlib.sha256(json.dumps(records, sort_keys=True).encode()).hexdigest() != manifest['feed_sha256']:
        raise ValueError('exam vector feed does not match spent snapshot')
    vectors = []
    for start in range(0, len(unique), 128):
        vectors.extend(read(cache / f'ggml-{start}.json', f'exam_ggml_{start}'))
    v = np.asarray(vectors, dtype=np.float64)
    if v.shape != (len(unique), 768) or not np.isfinite(v).all():
        raise ValueError('invalid cached vectors')
    by_id = {r['record_id']: value for r, value in zip(data['feed']['records'], v[indices], strict=True)}
    materials = data['truth']['materials']
    dense = np.asarray([by_id['mat:' + r['record_id']] for r in materials]) @ np.asarray([by_id['cat:' + i] for i in ids]).T
    # Verify both saved numeric pipelines against the same spent exam vectors;
    # these computations never receive any H5 material inputs.
    qt = [rules.tokens(r['description']) for r in materials]
    ct = [rules.tokens(' | '.join(c[k] for k in ('canonical_en', 'canonical_de') if c[k])) for c in cat]
    for label, beta, weight in [('baseline', 1., .5), ('tversky', .25, .75)]:
        numbers = np.array([[rules.tversky(q, c, beta) for c in ct] for q in qt])
        winners = (dense + weight * numbers).argmax(axis=1)
        if winners.tolist() != r7[label]['winners']:
            raise ValueError(f'{label} saved winners differ from exam-vector recomputation')
    spec_path = fixtures / 'materials_spec_heldout4_truth.csv'
    hashes['h4_spec_truth'] = sha(spec_path)
    if hashes['h4_spec_truth'] != exam['sources'][spec_path.name]:
        raise ValueError('H4 specification sidecar changed')
    with spec_path.open() as stream:
        specification = {r['record_id']: r for r in csv.DictReader(stream)}
    spec_kind = next(k for k in specification[next(iter(specification))] if k in ('kind', 'spec_kind', 'perturbation'))
    rows = []
    for i, r in enumerate(materials):
        if not r['material_no']:
            continue
        rows.append(dict(key=r['material_no'], group=r['group'], cohort=r['cohort'],
                         kind=KIND[specification[r['record_id']][spec_kind]] if r['group'] == 'messy' else '',
                         dense=int(ids[int(dense[i].argmax())] == r['material_no']),
                         numbers=int(ids[r7['tversky']['winners'][i]] == r['material_no']),
                         baseline=int(ids[r7['baseline']['winners'][i]] == r['material_no'])))
    old = {(r['entry'], r['metric']): r for r in exam['floors']}
    for group in ('original', 'messy'):
        for cohort in COHORTS:
            selected = [r for r in rows if r['group'] == group and r['cohort'] == cohort]
            metric = f'materials.{group}.{cohort}.recall_at_1'
            for field, entry in [('dense', 'text_embed_granite'), ('baseline', 'text_map_to_catalogue')]:
                if np.mean([r[field] for r in selected]) != old[(entry, metric)]['result']:
                    raise ValueError('saved exam cohort metric mismatch')
    scores = {p['id']: float(by_id[f'pair:{i}:a'] @ by_id[f'pair:{i}:b']) for i, p in enumerate(data['pairs'])}
    collapsed = base.collapse_pairs(data['pairs'], scores)
    vendors = [r for r in collapsed if r['task'] == 'vendors']
    vp, vn = [r['score'] for r in vendors if r['label']], [r['score'] for r in vendors if not r['label']]
    if base.auc(vp, vn) != old[('text_embed_granite', 'vendors.all.auc')]['result']:
        raise ValueError('vendor exam AUC mismatch')
    vendor_groups = {}
    for r in vendors:
        vendor_groups.setdefault(r['key'], ([], []))[0 if r['label'] else 1].append(r['score'])
    aliases = [dict(source='h4', key=r['key'], label=r['label'], score=r['score'],
                    link=rules.alias_link(r['a'], r['b']) if r['label'] else None)
               for r in collapsed if r['task'] == 'gleif' and (not r['label'] or not r['rename'])]
    if alias_auc(aliases, 'all') != old[('text_embed_granite', 'gleif.alias.auc')]['result']:
        raise ValueError('all-alias exam AUC mismatch')
    if sum(r['label'] and r['link'] == 'visible_link' for r in aliases) != 17 or alias_auc(aliases, 'visible_link') != 1.:
        raise ValueError('visible-link H4 reference differs from owner evidence')
    validation = read(spike / 'spike/text/round3/inputs.json', 'round3_inputs')
    val_scores = read(spike / 'spike/text/round4/r4b/identity/granite/scores.json', 'round3_granite_scores')
    parents = {}
    def find(k):
        parents.setdefault(k, k)
        if parents[k] != k:
            parents[k] = find(parents[k])
        return parents[k]
    for p in validation['truth']['pairs']:
        if p['split'] != 'validation':
            raise ValueError('validation-only alias pooling')
        if p['other_lei']:
            parents[find(p['other_lei'])] = find(p['lei'])
        else:
            find(p['lei'])
    components = {p['pair_id']: find(p['lei']) for p in validation['truth']['pairs']}
    val_pairs = base.collapse_pairs([p for p in validation['pairs'] if p['task'] == 'gleif'], {r['id']: r['score'] for r in val_scores})
    val_aliases = [dict(source='round3', key=components[r['group'].split(':')[-1]], label=r['label'], score=r['score'],
                       link=rules.alias_link(r['a'], r['b']) if r['label'] else None)
                   for r in val_pairs if not r['label'] or not r['rename']]
    pooled = aliases + val_aliases
    diagnostics = {source: dict(positive=sum(r['label'] for r in rr), negative=sum(not r['label'] for r in rr),
        visible_positive=sum(r['label'] and r['link'] == 'visible_link' for r in rr),
        visible_auc=alias_auc(rr, 'visible_link'), no_visible_auc=alias_auc(rr, 'no_visible_link'),
        all_alias_auc=alias_auc(rr, 'all')) for source, rr in [('h4', aliases), ('round3', val_aliases), ('pooled', pooled)]}
    return rows, [vendor_groups[k] for k in sorted(vendor_groups)], alias_clusters(pooled), old, diagnostics, dict(
        baseline_winners_identical=len(mapped), dense_cohorts_identical=8, vendor_auc=base.auc(vp, vn),
        tversky_winners_verified=len(mapped), cached_vectors=len(unique), no_match_excluded=60)


def bootstrap_original(rows, cohort, rng, replicates=REPLICATES):
    keys = sorted({r['key'] for r in rows})
    pools = [[[r['dense'], r['numbers']] for r in rows if r['key'] == key] for key in keys]
    width = max(map(len, pools))
    array = np.zeros((len(keys), width, 2), dtype=np.int64)
    for i, pool in enumerate(pools):
        array[i, :len(pool)] = pool
    lengths = np.array(list(map(len, pools)))
    mult = base.multiplicities(300, 100 if '_to_' in cohort else 200)
    selected = rng.integers(len(keys), size=(replicates, len(mult)))
    slots = np.repeat(selected, mult, axis=1)
    requests = (rng.random(slots.shape) * lengths[slots]).astype(np.int64)
    return array[slots, requests].sum(axis=1) / 300


def draw_vendor(clusters, quota, rng):
    if quota <= 0 or not any(p for p, _ in clusters) or not any(n for _, n in clusters):
        raise ValueError('vendor reference needs both labels and a positive quota')
    positive, negative, draws = [], [], 0
    while len(positive) < quota:
        p, n = clusters[int(rng.integers(len(clusters)))]
        draws += 1
        negative.extend(n)
        positive.extend(rng.permutation(p)[:quota-len(positive)].tolist())
    if not negative:
        raise ValueError('empty negative replicate; do not silently discard')
    return positive, negative, draws


def simulate(rows, vendor, aliases, target, seed, replicates=REPLICATES):
    rng = np.random.default_rng(seed)
    series, specs, fallback = {}, {}, {}
    for group in ('original', 'messy'):
        for cohort in COHORTS:
            subset = [r for r in rows if r['group'] == group and r['cohort'] == cohort]
            design_row = target['materials'][f'{group}.{cohort}']
            if group == 'original':
                values = bootstrap_original(subset, cohort, rng, replicates)
            else:
                values, fallback[cohort] = base.bootstrap_messy(subset, design_row['keys'], rng, replicates)
            for i, pipeline in enumerate(('dense', 'tversky')):
                key = (pipeline, f'materials.{group}.{cohort}.recall_at_1')
                series[key] = values[:, i]
                specs[key] = base.prepare_floor(values[:, i], design_row['n'])
    print(f'seed {seed}: material bootstrap complete', flush=True)
    rng = np.random.default_rng(np.random.SeedSequence([seed, 1]))
    values, negative_counts, cluster_counts = [], [], []
    for _ in range(replicates):
        p, n, draws = draw_vendor(vendor, target['vendor_positive'], rng)
        values.append(base.auc(p, n)); negative_counts.append(len(n)); cluster_counts.append(draws)
    key = ('dense', 'vendors.all.auc')
    series[key] = np.asarray(values)
    specs[key] = base.prepare_floor(series[key], counts=(np.full(replicates, target['vendor_positive']), np.asarray(negative_counts)))
    vendor_audit = dict(positive_per_replicate=target['vendor_positive'], negative_min=min(negative_counts),
                        negative_max=max(negative_counts), negative_mean=float(np.mean(negative_counts)),
                        cluster_draws_min=min(cluster_counts), cluster_draws_max=max(cluster_counts),
                        cluster_draws_mean=float(np.mean(cluster_counts)))
    print(f'seed {seed}: vendor bootstrap complete', flush=True)
    values = np.array([base.auc(*base.draw_component_pairs(aliases, target['visible_link_positive'], target['alias_negative'], rng))
                       for _ in range(replicates)])
    key = ('dense', 'gleif.visible_link.auc')
    series[key] = values
    specs[key] = base.prepare_floor(values, 2 * target['visible_link_positive'] * target['alias_negative'])
    print(f'seed {seed}: alias bootstrap complete', flush=True)
    return series, specs, fallback, vendor_audit


def summarize_joint(series, floors):
    result = {}
    for name, pipeline in [('all_18', None), ('dense', 'dense'), ('tversky', 'tversky')]:
        keys = [k for k in floors if pipeline is None or k[0] == pipeline]
        result[name] = base.joint_failure([series[k] for k in keys], [floors[k] for k in keys])
    return result


def report_rows(rows, old, diagnostics, target, series, check, floors):
    report = []
    for key, floor in floors.items():
        pipeline, metric = key
        if metric.startswith('materials.'):
            _, group, cohort, _ = metric.split('.')
            subset = [r for r in rows if r['group'] == group and r['cohort'] == cohort]
            field = 'dense' if pipeline == 'dense' else 'numbers'
            entry = 'text_embed_granite' if pipeline == 'dense' else 'text_map_to_catalogue'
            prior = old[(entry, metric)]
            reference = float(np.mean([r[field] for r in subset]))
            count = target['materials'][f'{group}.{cohort}']
            design_text = f"{count['n']} requests / {count['keys']} keys"
            source_n, source_keys = len(subset), len({r['key'] for r in subset})
            observed = reference
        elif metric.startswith('vendors.'):
            group, cohort = 'vendors', 'all'
            prior = old[('text_embed_granite', metric)]
            observed = reference = prior['result']
            design_text = '201 positive pairs / sampled negatives vary'
            source_n, source_keys = prior['n'], prior['keys']
        else:
            group, cohort = 'gleif', 'visible_link'
            prior = old[('text_embed_granite', 'gleif.alias.auc')]
            observed, reference = diagnostics['h4']['visible_auc'], diagnostics['pooled']['visible_auc']
            design_text = f"{target['visible_link_positive']} visible positives / {target['alias_negative']} negatives"
            source_n, source_keys = diagnostics['pooled']['visible_positive'] + diagnostics['pooled']['negative'], None
        report.append(dict(pipeline=pipeline, group=group, cohort=cohort, metric=metric,
                           old_floor=prior['floor'], old_floor_metric=prior['metric'],
                           h4_exam_observed=prior['result'], h4_current_rule_observed=observed,
                           reference_estimate=reference, reference_n=source_n, reference_keys=source_keys,
                           target_design=design_text, new_floor=floor,
                           calibration_failure=base.failure_probability(series[key], floor),
                           independent_failure=base.failure_probability(check[key], floor)))
    return report


def write_markdown(path, result):
    c = result['calibration']; j = result['joint_failure']; check = result['independent_joint_failure']
    d = result['alias_alternative']; t = result['design']
    lines = ['# Proposed floors for heldout5', '', '**Proposal only: nothing is frozen; gates.json is unchanged.**', '',
        'These thresholds ask whether Granite can repeat its last-exam level on fresh requests. They use the spent '
        'heldout4 exam, not the easier practice requests. Numeric mapping uses the owner’s Tversky rule '
        '`t = |Q∩C| / (|Q∩C| + |Q\\C| + 0.25|C\\Q|)`, score `cosine + 0.75t`. '
        'The approximations below were chosen by the orchestrator; the owner chose the last-exam reference, '
        'new pipeline and size-aware joint 5% objective.', '',
        f"**Common q = {c['q']!r}; calibration joint failure {j['all_18']:.3%}; independent check {check['all_18']:.3%}.** "
        f"Each uses 20,000 replicates, with seeds {SEED} and {CHECK_SEED}. The next quantile step yields "
        f"{c['next_failure_probability']:.3%}, above 5%. Floors were fixed before the independent check and were not retuned.", '',
        'The reference reflects observed failures, not an assurance of passing the next exam. '
        'In particular, messy DE→EN mapping is 89.17% under the new rule on H4, versus 90.00% in the Jaccard exam '
        'and 98.75% on practice data. Lower thresholds acknowledge this observed level; they do not demonstrate improved retrieval.', '',
        '| Pipeline | Group / cohort | Old floor | H4 exam observed | H4 with current rule | Reference estimate | H5 n / keys | New floor | Calibration failure | Independent failure |',
        '|---|---|---:|---:|---:|---:|---|---:|---:|---:|']
    for r in result['floors']:
        mark = ' †' if r['cohort'] == 'visible_link' else ''
        lines.append(f"| {r['pipeline']} | {r['group']} / {r['cohort']} | {r['old_floor']:.9f}{mark} | "
                     f"{r['h4_exam_observed']:.9f}{mark} | {r['h4_current_rule_observed']:.9f} | {r['reference_estimate']:.9f} | "
                     f"{r['target_design']} | {r['new_floor']:.9f} | {r['calibration_failure']:.3%} | {r['independent_failure']:.3%} |")
    lines += ['', '† The historical alias floor and exam value concern **all aliases**; the new gate concerns '
              '**visible_link only**, so they are not like-for-like. For mapping, the old exam column is Jaccard '
              '0.5 and the current-rule column is Tversky β=0.25, weight=0.75. Dense/vendor results do not depend on numbers.', '',
              '## Reference verification and target design', '',
              'Before using the new numeric outcomes, all 1,740 Round-7 Jaccard baseline winners matched the saved '
              'exam mapping checkpoint. All eight dense cohort values and the vendor AUC reproduce from the exam’s '
              '3,850 cached ggml vectors. Tversky winners also reproduce all 1,740 saved post-hoc outcomes from '
              'those vectors. Post-hoc H4 results are reference data, not evidence of fresh-data generalisation. '
              'No model was loaded or run.', '',
              f"H5 counts come from `git show {DESIGN_COMMIT}:test/data/text/README.md`. The frozen Round-6 "
              f"`alias_link` rule was applied only to name pairs from the same commit: **{t['visible_link_positive']} "
              f"visible-link positives**, **{t['no_visible_link_positive']} no-visible-link positives**, 60 aliases "
              'in total, and 214 negatives. No H5 materials/vendor payload, embeddings, ranking or model AUC was accessed or computed.', '',
              'Original cohorts retain 300 requests over 100 / 100 / 200 / 200 keys (EN→DE, DE→EN, same EN, same DE). '
              'Messy cohorts have 120 requests over 77 / 75 / 92 / 94 keys. No-match requests remain excluded. '
              'Vendors have 201 positive pairs; the README’s 135,259 negatives describe the full universe, '
              'not the evaluation pair sampler.', '',
              '## Non-degenerate visible-link alternative', '',
              f"H4 has AUC 1.0 on {d['h4']['visible_positive']} visible positives against {d['h4']['negative']} negatives. "
              'A pure empirical H4 bootstrap would always yield 1.0, with floor 1.0 and zero simulated failure. '
              'That would hide uncertainty from the small positive cohort and demand another perfect ranking.', '',
              f"Proposed alternative: pool those pairs with the Round-3 validation visible-link cohort "
              f"({d['round3']['visible_positive']} positives / {d['round3']['negative']} negatives, AUC {d['round3']['visible_auc']:.9f}). "
              f"The pooled reference has {d['pooled']['visible_positive']} positives / {d['pooled']['negative']} negatives and AUC "
              f"{d['pooled']['visible_auc']:.9f}. Its source-qualified LEI-component bootstrap supplies the alias floor in the table. "
              'This admits observed non-perfect rankings and is conservative relative to the degenerate H4-only floor, '
              'but it is not a distribution-free confidence guarantee. Cross-source positive/negative comparisons '
              'assume comparable Granite score scales; no scores are calibrated or shifted.', '',
              f"**Reported only, no floor:** H4 no-visible-link AUC {d['h4']['no_visible_auc']:.9f} "
              f"({d['h4']['positive']-d['h4']['visible_positive']} positives / {d['h4']['negative']} negatives); "
              f"H4 all-alias AUC {d['h4']['all_alias_auc']:.9f} (30 positives / 74 negatives). "
              'Their H5 scores were not computed.', '',
              '## Orchestrator-chosen approximations and calibration', '']
    lines += [f'- **{k}:** {v}' for k, v in APPROXIMATIONS.items()]
    lines += ['', 'Missing-kind fallback in the calibration simulations (the two pipelines share each draw):', '']
    for cohort, audit in result['messy_fallback'].items():
        lines.append(f"- {cohort}: {audit['fallback_requests']:,}/{audit['total_requests']:,} = {audit['fallback_rate']:.3%}; "
                     f"{audit['keys_once']} keys once / {audit['keys_twice']} twice per simulated cohort.")
    v = result['vendor_scaling']
    lines += ['', f"Vendor replicates retain exactly 201 positives and {v['negative_min']}–{v['negative_max']} negatives "
              f"(mean {v['negative_mean']:.2f}); source-cluster draws range from {v['cluster_draws_min']} to {v['cluster_draws_max']}. "
              'No model is used to infer H5’s negative-pool size.', '',
              'The a10/a12 common-quantile search is reused: maximize q subject to a union failure rate ≤5% over all '
              '18 floors. Recall rounds down to 1/n; visible-link AUC rounds down to 1/(2×32×214). Vendor AUC uses '
              'the lower observed q order statistic on that replicate’s 1/(2 P N) lattice. Failure is strictly below '
              'the floor. All original/messy groups remain separate. The independent seed uses the same reference model '
              'and assumptions, but fresh draws and fixed thresholds. Sampling/model-transfer uncertainty remains; '
              'this is a conditional predictive simulation, not a population-wide 95% guarantee.', '',
              f"Entry-level joint rates: dense {j['dense']:.3%} calibration / {check['dense']:.3%} check; "
              f"Tversky {j['tversky']:.3%} / {check['tversky']:.3%}. Full source/tool hashes, q boundary evidence, "
              'per-floor rates and independent fallback counts are in [granite-floors-h5.json](granite-floors-h5.json).', '',
              'Parity remains per-text cosine ≥0.999 against HF fp32, and first-hit agreement except swaps whose '
              'HF gap is ≤0.002. This proposal does not execute parity or change runtime behavior. '
              'No build, commits, uploads or H5 model scoring were performed.', '',
              'Reproduce (reads spent H4/cache and allowed H5 names only):', '', '```sh',
              'OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1 uv run --frozen --project tools/export_text/granite python tools/export_text/granite/floors_h5.py',
              '```', '']
    path.write_text('\n'.join(lines))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', type=Path, default=Path(__file__).resolve().parents[3])
    parser.add_argument('--spike', type=Path)
    parser.add_argument('--fixtures', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    repo = args.repo.resolve()
    spike = args.spike or repo.parent / 'anofox-tabular-text-spike'
    fixtures = args.fixtures or repo.parent / 'anofox-tabular/test/data/text'
    output = args.output or repo / 'bench/text/granite-floors-h5.json'
    if output.name != 'granite-floors-h5.json':
        raise ValueError('only the new H5 proposal report may be written')
    checked_path(output)
    hashes = {'floors.py': sha(Path(base.__file__)), 'floors_h5.py': sha(Path(__file__))}
    rules = load_rules(spike, hashes)
    rows, vendor, aliases, old, diagnostics, verified = load_reference(repo, spike, fixtures, rules, hashes)
    print('H4 baseline/dense/vendor/reference verification passed', flush=True)
    target = design(repo, rules)
    series, specs, fallback, vendor_audit = simulate(rows, vendor, aliases, target, SEED)
    keys = list(series)
    if len(keys) != 18:
        raise ValueError('exactly 18 gated metrics required')
    selection = base.calibrate_quantile([series[k] for k in keys], [specs[k] for k in keys])
    floors = dict(zip(keys, selection['floors'], strict=True))
    check, _, check_fallback, check_vendor = simulate(rows, vendor, aliases, target, CHECK_SEED)
    result = dict(status='proposed only; not frozen', reference='spent heldout4 exam; post-hoc Tversky mapping; pooled visible-link exception',
                  attribution='Orchestrator chose labelled approximations; owner chose last-exam reference, Tversky pipeline and joint 5% objective.',
                  pipeline=dict(beta=.25, weight=.75, formula='cosine + 0.75 * intersection/(intersection + request_only + 0.25*catalogue_only)'),
                  calibration_seed=SEED, independent_seed=CHECK_SEED, identity_seed_rule='SeedSequence([seed,1])',
                  replicates=REPLICATES, numpy_version=np.__version__, design=target,
                  verification=verified, source_sha256=hashes, approximations=APPROXIMATIONS,
                  alias_alternative=diagnostics, alias_pure_h4_bootstrap=dict(floor=1., failure_probability=0., selected=False),
                  calibration=dict(selection, floor_order=[dict(pipeline=k[0], metric=k[1]) for k in keys],
                                   target_joint_failure=.05, check_used_for_selection=False),
                  joint_failure=summarize_joint(series, floors), independent_joint_failure=summarize_joint(check, floors),
                  floors=report_rows(rows, old, diagnostics, target, series, check, floors),
                  messy_fallback=fallback, independent_messy_fallback=check_fallback,
                  vendor_scaling=vendor_audit, independent_vendor_scaling=check_vendor,
                  replicate_sha256={label: hashlib.sha256(np.stack([s[k] for k in keys]).tobytes()).hexdigest()
                                    for label, s in [('calibration', series), ('independent', check)]})
    output.write_text(json.dumps(result, indent=2, allow_nan=False) + '\n')
    write_markdown(output.with_suffix('.md'), result)
    print(json.dumps(dict(q=selection['q'], calibration=result['joint_failure'], independent=result['independent_joint_failure'])), flush=True)


if __name__ == '__main__':
    main()
