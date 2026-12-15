#!/usr/bin/env python3
"""Heldout5 preparation/exam. Independent state; heldout4 artifacts stay frozen.

Only --split dev is authorized during preparation. Missing H5 floors fail closed.
"""
from __future__ import annotations
import argparse
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import sys
import heldout4 as h4
from heldout4 import (atomic, digest, read_json, ExamRun, load_module, build_pairs,
    attach_pair_keys, auc, material_metrics, hit_parity, sql_tools, extension_vectors,
    hf_vectors, mapping, matrices, vendor_retrieval, gemma_worker, comparison)
import scoring_rules as rules
import numpy as np

HERE, ROOT = h4.HERE, h4.ROOT
MODEL, REVISION, COHORTS = h4.MODEL, h4.REVISION, h4.COHORTS
ENTRIES = ('text_embed_granite_h5', 'text_map_to_catalogue_h5')
RULES_SHA = '7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511'
MATERIAL_METRICS = tuple(f'materials.{g}.{c}.recall_at_1' for g in ('original','messy') for c in COHORTS)
VISIBLE_METRIC = 'gleif.visible_link.auc'
REQUIRED = {ENTRIES[0]: (*MATERIAL_METRICS, 'vendors.all.auc', VISIBLE_METRIC), ENTRIES[1]: MATERIAL_METRICS}


def prepared_gates(raw):
    """Never reuse H4 floors, infer a floor, or accept a partial set of H5 gates."""
    result, missing = {}, []
    for entry, metrics in REQUIRED.items():
        value = raw.get(entry, {})
        floors = value.get('floors', {})
        result[entry] = dict(value, floors={name: floors.get(name) for name in metrics})
        if set(floors) - set(metrics):
            raise ValueError('unsupported H5 floor metric: ' + entry)
        for name in metrics:
            floor = floors.get(name)
            if isinstance(floor, bool) or not isinstance(floor, (int, float)) or not math.isfinite(floor) or not 0 <= floor <= 1:
                missing.append(entry + '/' + name)
                result[entry]['floors'][name] = None
        if floors and (value.get('model') != MODEL or value.get('revision') != REVISION):
            raise ValueError('H5 model/revision must match the pinned Granite model')
    return result, missing


def numeric_scores(args, data, mode='tversky'):
    if digest(HERE / 'scoring_rules.py') != RULES_SHA:
        raise ValueError('frozen rules changed')
    cat = [rules.tokens(' | '.join(c[k] for k in ('canonical_en','canonical_de') if c[k])) for c in data['catalogue']]
    return np.asarray([[rules.tversky(r['description'], c, .25) for c in cat] for r in data['materials']])


def identity_metrics(pairs, scores):
    result = h4.identity_metrics(pairs, scores)
    for link in ('visible_link', 'no_visible_link'):
        subset = [(p,s) for p,s in zip(pairs,scores,strict=True) if p['task']=='gleif' and
                  (not p['label'] or (not p['rename'] and rules.alias_link(p['a'],p['b'])==link))]
        collapsed = {}
        for p, score in subset:
            if p['group'] not in collapsed or score > collapsed[p['group']]['score']:
                collapsed[p['group']] = dict(p, score=score)
        rows = list(collapsed.values())
        positives = [p['score'] for p in rows if p['label']]
        negatives = [p['score'] for p in rows if not p['label']]
        m = dict(value=auc(positives, negatives) if positives and negatives else None,
                 n=len(rows), keys=len({p['key'] for p in rows}), positive=len(positives), negative=len(negatives))
        result[f'gleif.{link}.auc'] = m
    return result


def validate_reserved_design(materials, vendors, truth, gleif):
    """README design counts only; no fixture contents are embedded in the code."""
    expected = {'original': [(300, 100), (300, 100), (300, 200), (300, 200)],
                'messy': [(120, 77), (120, 75), (120, 92), (120, 94)]}
    for group, counts in expected.items():
        for cohort, (n, keys) in zip(COHORTS, counts, strict=True):
            rows = [r for r in materials if r['material_no'] and r['group'] == group and r['cohort'] == cohort]
            if (len(rows), len({r['material_no'] for r in rows})) != (n, keys):
                raise ValueError('documented material denominator mismatch: ' + group + '/' + cohort)
    if len(materials) != 1740 or sum(not r['material_no'] for r in materials) != 60:
        raise ValueError('documented no-match denominator mismatch')
    if len(vendors) != 521 or len({r['entity_id'] for r in truth}) != 400:
        raise ValueError('documented vendor denominator mismatch')
    if (sum(r['is_match'] == 'true' and r['is_rename'] != 'true' for r in gleif),
        sum(r['is_match'] == 'true' and r['is_rename'] == 'true' for r in gleif),
        sum(r['is_match'] != 'true' for r in gleif)) != (60, 154, 214):
        raise ValueError('documented GLEIF denominator mismatch')


def load_data(args):
    sources = {}
    def read(path, csv_file=False):
        path = Path(path)
        if args.split == 'dev' and 'heldout' in str(path.resolve()).lower():
            raise ValueError('reserved fixture forbidden')
        sources[path.name] = digest(path)
        if csv_file:
            with path.open(newline='') as stream:
                return list(csv.DictReader(stream))
        return read_json(path, args.split)
    r3 = args.spike / 'spike/text/round3'
    if args.split == 'dev':
        data = read(args.spike / 'spike/text/round4/r4b/dev-confirm.json')
        if sources['dev-confirm.json'] != '674b4b34523b1ab91e6580097b54fbb90b98ad044c54b4e9319ec8e641607809':
            raise ValueError('confirmation snapshot changed')
        catalogue, materials = data['truth']['catalogue'], data['truth']['materials']
        identity = read(r3 / 'inputs.json')
        vendors, gleif = identity['truth']['vendors'], identity['truth']['pairs']
        truth = read(r3 / 'validation/vendors_truth.csv', True)
        hard = read(r3 / 'validation/vendors_hard_negatives.csv', True)
        if any(r['split'] != 'validation' for r in vendors + gleif + hard):
            raise ValueError('round-3 validation only')
        pairs = build_pairs(args.spike, vendors, truth, hard, gleif)
        if pairs != [p for p in identity['pairs'] if p['task'] in ('vendors', 'gleif')]:
            raise ValueError('pair construction differs from frozen validation feed')
    else:
        def fixture(name):
            return read(args.fixtures / name, True)
        catalogue = fixture('materials_catalogue.csv')
        materials = fixture('materials_messy_heldout5.csv')
        cases = fixture('materials_cases_heldout5.csv')
        spec = fixture('materials_spec_heldout5_truth.csv')
        vendors = fixture('vendors_heldout5.csv')
        truth = fixture('vendors_heldout5_truth.csv')
        hard = fixture('vendors_heldout5_hard_negatives.csv')
        gleif = fixture('gleif_de_pairs_heldout5.csv')
        if any(r['split'] != 'heldout5' for r in materials + vendors + gleif + hard):
            raise ValueError('reserved split mismatch')
        ids = {r['record_id'] for r in materials}
        messy_ids = {r['record_id'] for r in spec}
        if len(ids) != len(materials) or ids != {r['record_id'] for r in cases} or not messy_ids <= ids or len(messy_ids) != len(spec):
            raise ValueError('case/spec truth coverage mismatch')
        for r in materials:
            r['group'] = 'messy' if r['record_id'] in messy_ids else 'original'
            r['cohort'] = (r['language'] + '_to_' + ('DE' if r['language'] == 'EN' else 'EN')
                           if r['cross_language'] == 'true' else 'same_' + r['language'])
        validate_reserved_design(materials, vendors, truth, gleif)
        pairs = build_pairs(args.spike, vendors, truth, hard, gleif)
    if {r['record_id'] for r in vendors} != {r['record_id'] for r in truth}:
        raise ValueError('vendor truth coverage mismatch')
    attach_pair_keys(pairs, truth, gleif)
    catalogue = sorted(catalogue, key=lambda r: r['material_no'])
    if len({r['material_no'] for r in catalogue}) != len(catalogue):
        raise ValueError('catalogue keys must be unique')
    records = []
    def add(id, text, kind='passage'):
        records.append(dict(record_id=id, text=text, kind=kind))
    for c in catalogue:
        add('cat:' + c['material_no'], ' | '.join(c[k] for k in ('canonical_en', 'canonical_de') if c[k]))
    for r in materials:
        add('mat:' + r['record_id'], r['description'], 'query')
    for r in vendors:
        add('vendor:' + r['record_id'], ' | '.join(r[k] for k in ('name', 'street', 'house_no', 'postal_code', 'city') if r[k]))
    for i, p in enumerate(pairs):
        add(f'pair:{i}:a', p['a'], 'query')
        add(f'pair:{i}:b', p['b'], 'passage')
    return dict(records=records, materials=materials, catalogue=catalogue, pairs=pairs,
                vendors=vendors, vendor_truth=truth, sources=sources)


def verdict(gates, values, parity):
    rows = []
    for entry in ENTRIES:
        for name, floor in gates[entry]['floors'].items():
            metric = values.get(entry, {}).get(name, {})
            value = metric.get('value')
            ok = value is not None and math.isfinite(value) and floor is not None and value >= floor
            rows.append(dict(entry=entry, metric=name, floor=floor, result=value if value is not None and math.isfinite(value) else None,
                             n=metric.get('n', 0), keys=metric.get('keys', 0), passed=ok))
    passed = (bool(rows) and all(r['passed'] for r in rows)
              and {'vectors', 'dense', 'mapping'} <= parity.keys()
              and all(p['passed'] for p in parity.values()))
    return dict(verdict='BLOCKED' if any(r['floor'] is None for r in rows) else 'PASS' if passed else 'FAIL', floors=rows, parity=parity, metrics=values)


def write_report(path, report):
    atomic(path, report)
    lines = [f"# {report['verdict']}", '', '## Floors', '',
             '| Entry / metric | Floor | Result | n | Unique keys | Pass |', '|---|---:|---:|---:|---:|---|']
    for r in report['floors']:
        lines.append(f"| {r['entry']} / {r['metric']} | {r['floor']} | {r['result']} | {r['n']} | {r['keys']} | {'PASS' if r['passed'] else 'FAIL'} |")
    lines += ['', '## Parity', '', '```json', json.dumps(report['parity'], indent=2), '```', '', '## Comparison', '',
              'Reported only; computed after the Granite verdict was written.', '',
              '| Pipeline / metric | Result | n | Unique keys |', '|---|---:|---:|---:|']
    for pipeline, metrics in report.get('comparison', {}).get('metrics', {}).items():
        for name, m in metrics.items():
            lines.append(f"| {pipeline} / {name} | {m['value']} | {m['n']} | {m['keys']} |")
    lines += ['', 'Report-only Granite identity diagnostics:', '',
              '| Metric | Result | n | Unique keys |', '|---|---:|---:|---:|']
    for name in ('gleif.visible_link.auc', 'gleif.no_visible_link.auc', 'gleif.alias.auc', 'gleif.rename.auc', 'gleif.all.auc'):
        m = report.get('metrics', {}).get(ENTRIES[0], {}).get(name)
        if m:
            lines.append(f"| {name} | {m['value']} | {m['n']} | {m['keys']} |")
    lines += ['', '## Not run', ''] + ['- ' + s for s in report.get('not_run', [])]
    if report.get('development_check'):
        lines += ['', '## Development reproduction', '', '```json', json.dumps(report['development_check'], indent=2), '```']
    lines += ['', 'Material keys count distinct gold catalogue IDs. Identity keys count source-query entities for vendors '
              'and connected LEI components for GLEIF. Groups are never pooled. No-match requests are excluded from recall.', '']
    path.with_suffix('.md').write_text('\n'.join(lines))


def evaluate(args, data, records, hf, ggml, mapped, gates):
    hd, hp = matrices(data, records, hf)
    gd, gp = matrices(data, records, ggml)
    numbers = numeric_scores(args, data)
    keys = [c['material_no'] for c in data['catalogue']]
    hits = np.asarray([keys.index(r['match_id']) for r in mapped])
    cosine = np.sum(hf * ggml, axis=1) / (np.linalg.norm(hf, axis=1) * np.linalg.norm(ggml, axis=1))
    parity = dict(vectors=dict(passed=bool((cosine >= .999).all()), n=len(cosine), minimum_cosine=float(cosine.min()),
                              failures=int((cosine < .999).sum())),
                  dense=hit_parity(hd, gd.argmax(axis=1)), mapping=hit_parity(hd + .75 * numbers, hits))
    for name in ('dense', 'mapping'):
        for diff in parity[name]['differences']:
            row = data['materials'][diff['index']]
            diff.update(request_id=row['record_id'], group=row['group'], cohort=row['cohort'],
                        hf_key=keys[diff['hf']], extension_key=keys[diff['extension']])
    values = {ENTRIES[0]: dict(material_metrics(data, gd.argmax(axis=1)), **identity_metrics(data['pairs'], gp)),
              ENTRIES[1]: material_metrics(data, hits)}
    result = verdict(gates, values, parity)
    result['hf_metrics'] = dict(dense=dict(material_metrics(data, hd.argmax(axis=1)), **identity_metrics(data['pairs'], hp)),
                                mapping=material_metrics(data, (hd + .75 * numbers).argmax(axis=1)))
    result['vendor_retrieval_report_only'] = vendor_retrieval(data, records, ggml)
    result['excluded_no_match'] = sum(not r['material_no'] for r in data['materials'])
    if args.split == 'dev':
        # Independently compare actual mapper outputs with the portable reference.
        expected = np.asarray([[rules.tversky_score(hd[i,j], r['description'],
                       ' | '.join(c[k] for k in ('canonical_en','canonical_de') if c[k]), .25, .75)
                       for j,c in enumerate(data['catalogue'])] for i,r in enumerate(data['materials'])])
        exact = int(np.sum(expected.argmax(axis=1) == hits))
        delta = max(abs(m['match_score']-float(expected[i,hits[i]])) for i,m in enumerate(mapped))
        # Round 7 reused confirmation outcomes, not H4 or H5 observations.
        correct = ([224,239,239,236], [223,237,238,233])
        checks = []
        for group, counts in zip(('original','messy'),correct):
            for cohort, ncorrect in zip(COHORTS,counts):
                metric = f'materials.{group}.{cohort}.recall_at_1'
                observed = values[ENTRIES[1]][metric]
                checks.append(dict(metric=metric, expected=ncorrect/240, result=observed['value'],
                                   passed=observed['n']==240 and observed['correct']==ncorrect))
        result['development_check'] = dict(passed=exact==1920 and delta<=1e-6 and all(c['passed'] for c in checks),
                            mapping_identical=exact, mapping_n=len(mapped), maximum_score_delta=delta, metrics=checks)

    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--split', choices=['dev', 'heldout5'], default='dev')
    p.add_argument('--go', action='store_true')
    p.add_argument('--resume', action='store_true')
    p.add_argument('--spike', type=Path, default=ROOT.parent / 'anofox-tabular-text-spike')
    p.add_argument('--fixtures', type=Path, default=ROOT / '.cache/text-heldout5-840f39b')
    p.add_argument('--build', type=Path, default=ROOT / 'build/release')
    p.add_argument('--source', type=Path, default=Path.home() / '.cache/anofox-text-embed/granite/source')
    p.add_argument('--dev-vectors', type=Path, help='Reuse only HF checkpoints with identical development feed')
    p.add_argument('--worker-verdict', type=Path, help=argparse.SUPPRESS)
    p.add_argument('--worker', action='store_true', help=argparse.SUPPRESS)
    p.add_argument('--worker-input', type=Path, help=argparse.SUPPRESS)
    p.add_argument('--worker-output', type=Path, help=argparse.SUPPRESS)
    args = p.parse_args()
    if hasattr(os, 'sched_getaffinity'):
        os.sched_setaffinity(0, sorted(os.sched_getaffinity(0))[:8])
    if args.worker:
        gemma_worker(args)
        return 0
    if args.split == 'heldout5' and not args.go:
        p.error('reserved exam requires --split heldout5 --go')
    if args.split != 'dev' and args.dev_vectors is not None:
        p.error('--dev-vectors cannot be used for the reserved exam')
    args.extension = args.build / 'extension/anofox_tabular/anofox_tabular.duckdb_extension'
    output = ROOT / 'bench/text' / ('granite-heldout5.json' if args.split == 'heldout5' else 'granite-h5-exam-dev.json')
    gates, missing = prepared_gates(read_json(ROOT / 'bench/text/gates.json'))
    if args.split != 'dev' and missing:
        raise RuntimeError('H5 floors not frozen/complete; refused before marker or fixture access: ' + ', '.join(missing))
    if digest(HERE / 'scoring_rules.py') != RULES_SHA:
        raise ValueError('frozen scoring rules changed')
    with ExamRun(output, args.resume) as run:
        meta = sql_tools().run_sql(args.build / 'duckdb', args.extension,
                    "SELECT current_setting('anofox_tab_text_embed_model') AS model;", 8)
        if meta != [{'model': MODEL}]:
            raise ValueError('Granite default required')
        data = load_data(args)
        # Embed each exact text/kind once. IDs map back to these unique vectors.
        unique = {}
        indices = []
        for r in data['records']:
            key = (r['text'], r['kind'])
            if key not in unique:
                unique[key] = len(unique)
            indices.append(unique[key])
        records = [dict(record_id=str(i), text=k[0], kind=k[1]) for k, i in unique.items()]
        manifest = dict(split=args.split, sources=data['sources'], extension=digest(args.extension),
                        program=digest(Path(__file__)), gates={e: gates[e] for e in ENTRIES},
                        dependencies={name: digest(HERE / name) for name in ('granite_reference.py', 'source.json', 'uv.lock', 'heldout4.py', 'scoring_rules.py')},
                        feed_sha256=hashlib.sha256(json.dumps(records, sort_keys=True).encode()).hexdigest())
        run.bind(manifest)
        if args.dev_vectors:
            reuse_dev_vectors(run, args.dev_vectors, manifest, len(records))
        hf = hf_vectors(args, run, records)[indices]
        ggml = extension_vectors(args, run, records)[indices]
        mapped = mapping(args, run, data)
        result = run.once('score', lambda: evaluate(args, data, data['records'], hf, ggml, mapped, gates))
        result['gates_missing'] = missing
        result['rule'] = dict(beta=.25, weight=.75, sha256=RULES_SHA, alias_gate=VISIBLE_METRIC)
        result['provenance'] = manifest
        result['unique_text_kind_vectors'] = len(records)
        result.update(split=args.split, threads=8, sources=data['sources'], comparison={},
                      not_run=['EmbeddingGemma 2 comparison pending', 'Quantized models, rerankers, calibrated rejection thresholds'])
        if args.split == 'dev':
            result['not_run'].append('Reserved heldout5 exam and all reserved fixtures')
        write_report(output, result)
        if not missing:
            try:
                result['comparison'] = comparison(args, run, data, data['records'])
                result['not_run'].remove('EmbeddingGemma 2 comparison pending')
            except Exception as exc:
                result['comparison'] = dict(status='NOT RUN / incomplete', error_type=type(exc).__name__)
                result['not_run'][0] = 'EmbeddingGemma 2 comparison incomplete; see local execution log'
                print('Comparison failed:', type(exc).__name__, file=sys.stderr)
        else:
            result['not_run'][0] = 'Comparison deferred until H5 floors are frozen'
        write_report(output, result)
        print(result['verdict'], output.relative_to(ROOT), flush=True)
        return 0 if (result['development_check']['passed'] and all(x['passed'] for x in result['parity'].values()) if args.split=='dev' else result['verdict']=='PASS') else 1


def reuse_dev_vectors(run, source, manifest, count):
    # HF model/reference unchanged; extension vectors must be freshly generated
    # after the scoring implementation changed the extension binary hash.
    old = read_json(source / 'manifest.json', split='dev')
    if manifest['split']!='dev' or any(old.get(k)!=manifest[k] for k in ('split','sources','feed_sha256')):
        raise ValueError('incompatible development HF checkpoints')
    for start in range(0,count,128):
        name = f'hf-{start}.json'
        if not (run.directory/name).exists():
            atomic(run.directory/name, read_json(source/name, split='dev'))


if __name__ == '__main__':
    raise SystemExit(main())
