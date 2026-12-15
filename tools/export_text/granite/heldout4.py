#!/usr/bin/env python3
"""Single-use Granite exam. Default is development; reserved data needs --go.

Run with the locked Granite uv project. See EXAM.md for recovery semantics.
Nothing imports or reads reserved fixtures until main has acquired the exam guard.
"""
from __future__ import annotations

import argparse
import csv
import fcntl
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import subprocess
import sys

os.environ['OPENBLAS_NUM_THREADS'] = '1'
os.environ['MKL_NUM_THREADS'] = '1'
os.environ['OMP_NUM_THREADS'] = '8'
os.environ['HF_HUB_OFFLINE'] = '1'
import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
ENTRIES = ('text_embed_granite', 'text_map_to_catalogue')
COHORTS = ('EN_to_DE', 'DE_to_EN', 'same_EN', 'same_DE')
MODEL = 'granite-embedding-278m-multilingual'
REVISION = 'a9cb5338491faf32b73dd17b714a31821c021bbf'
NUMERIC_SHA = 'f1c0d874b33963aaa0e267b77ac1b63c1435b7a20b07866103e2a3bf8d7712bd'


def atomic(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_suffix(path.suffix + '.tmp')
    with temp.open('w') as stream:
        json.dump(value, stream, ensure_ascii=False, indent=2, allow_nan=False)
        stream.write('\n')
        stream.flush()
        os.fsync(stream.fileno())
    os.replace(temp, path)
    fd = os.open(path.parent, os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def sync_directory(path):
    fd = os.open(path, os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def read_json(path, split=None):
    path = Path(path)
    if split == 'dev' and any('heldout' in p.lower() for p in path.resolve().parts):
        raise ValueError('reserved path forbidden in development mode')
    return json.loads(path.read_text())


class ExamRun:
    """Persistent exclusive claim, process lock, immutable checkpoints.

    A fresh invocation never reuses a marker. Explicit resume can continue vector
    preparation. Once-only operations have a durable started claim; an ambiguous
    interruption is terminal unless their completed checkpoint already exists.
    """
    def __init__(self, report, resume=False):
        self.report = Path(report)
        self.marker = self.report.with_suffix('.exclusive')
        self.directory = self.report.with_suffix('.cache')
        self.resume = resume
        self.fd = None

    def __enter__(self):
        if self.report.exists():
            raise RuntimeError('verdict already exists; exam cannot run again')
        self.marker.parent.mkdir(parents=True, exist_ok=True)
        flags = os.O_RDWR | (0 if self.resume else os.O_CREAT | os.O_EXCL)
        try:
            self.fd = os.open(self.marker, flags, 0o600)
            fcntl.flock(self.fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as exc:
            if self.fd is not None:
                os.close(self.fd)
                self.fd = None
            raise RuntimeError('exclusive exam marker exists, missing for resume, or process active') from exc
        if self.report.exists():
            self.__exit__(None, None, None)
            raise RuntimeError('verdict already exists')
        os.fsync(self.fd)
        sync_directory(self.marker.parent)
        self.directory.mkdir(exist_ok=True)
        return self

    def __exit__(self, *args):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None

    def bind(self, manifest):
        path = self.directory / 'manifest.json'
        if path.exists():
            if read_json(path) != manifest:
                raise ValueError('resume inputs, gates, program or model changed')
        else:
            atomic(path, manifest)

    def cache(self, name, operation):
        path = self.directory / (name + '.json')
        if not path.exists():
            atomic(path, operation())
        return read_json(path)

    def once(self, name, operation):
        path = self.directory / (name + '.json')
        if path.exists():
            return read_json(path)
        claim = self.directory / (name + '.started')
        try:
            fd = os.open(claim, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        except FileExistsError as exc:
            raise RuntimeError('uncertain scoring operation; refusing a second scoring: ' + name) from exc
        os.fsync(fd)
        os.close(fd)
        sync_directory(claim.parent)
        atomic(path, operation())
        return read_json(path)


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def build_pairs(spike, vendors, truth, hard, gleif):
    """Reuse the exact frozen round-3 builder, injecting in-memory rows only."""
    builder = spike / 'spike/text/round3/harness/dataset.py'
    if digest(builder) != '57261f5168067565c050e7b3acd0e52e9e95f33f9792a1f701a173e1f313dff1':
        raise ValueError('frozen round-3 pair builder changed')
    dataset = load_module('exam_round3_dataset', builder)
    tables = {'vendors.csv': vendors, 'vendors_truth.csv': truth,
              'vendors_hard_negatives.csv': hard, 'gleif_de_pairs.csv': gleif,
              'materials_catalogue.csv': [], 'materials_messy.csv': []}
    # The upstream function accepts only validation/heldout. Its read adapter is
    # replaced, so no upstream path or split selection can read another dataset.
    dataset.read = lambda root, name, split=None: tables[name]
    lexical = dataset.lexical
    dataset.lexical = lambda q, d, k: lexical(q, d, k) if q and d else []
    return dataset.build(Path('.'), 'validation')


def attach_pair_keys(pairs, vendors_truth, gleif):
    entities = {r['record_id']: r['entity_id'] for r in vendors_truth}
    parents = {}
    def find(k):
        parents.setdefault(k, k)
        if parents[k] != k:
            parents[k] = find(parents[k])
        return parents[k]
    for r in gleif:
        find(r['lei'])
        if r['other_lei']:
            parents[find(r['other_lei'])] = find(r['lei'])
    components = {r['pair_id']: find(r['lei']) for r in gleif}
    for p in pairs:
        p['key'] = (entities[p['group'].split(':')[1]] if p['task'] == 'vendors'
                    else components[p['group'].split(':')[-1]])


def validate_reserved_design(materials, vendors, truth, gleif):
    """README design counts only; no fixture contents are embedded in the code."""
    expected = {'original': [(300, 100), (300, 100), (300, 200), (300, 200)],
                'messy': [(120, 78), (120, 77), (120, 88), (120, 85)]}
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
        sum(r['is_match'] != 'true' for r in gleif)) != (30, 44, 74):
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
        materials = fixture('materials_messy_heldout4.csv')
        cases = fixture('materials_cases_heldout4.csv')
        spec = fixture('materials_spec_heldout4_truth.csv')
        vendors = fixture('vendors_heldout4.csv')
        truth = fixture('vendors_heldout4_truth.csv')
        hard = fixture('vendors_heldout4_hard_negatives.csv')
        gleif = fixture('gleif_de_pairs_heldout4.csv')
        if any(r['split'] != 'heldout4' for r in materials + vendors + gleif + hard):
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


def auc(positive, negative):
    negative = np.sort(negative)
    if not len(positive) or not len(negative):
        raise ValueError('AUC requires both labels')
    low = np.searchsorted(negative, positive, side='left')
    high = np.searchsorted(negative, positive, side='right')
    return float(((low + high) / 2).sum() / (len(positive) * len(negative)))


def identity_metrics(pairs, scores):
    collapsed = {}
    for p, score in zip(pairs, scores, strict=True):
        old = collapsed.get(p['group'])
        if old is None or old['score'] < score:
            collapsed[p['group']] = dict(p, score=float(score))
    result = {}
    for task, cohort in [('vendors', 'all'), ('gleif', 'alias'), ('gleif', 'rename'), ('gleif', 'all')]:
        rows = [r for r in collapsed.values() if r['task'] == task and
                (cohort == 'all' or not r['label'] or bool(r['rename']) == (cohort == 'rename'))]
        if not rows:
            continue
        pos = [r['score'] for r in rows if r['label']]
        neg = [r['score'] for r in rows if not r['label']]
        result[f'{task}.{cohort}.auc'] = dict(value=auc(pos, neg), n=len(rows),
              keys=len({r['key'] for r in rows}), positive=len(pos), negative=len(neg))
    return result


def material_metrics(data, winners):
    keys = [c['material_no'] for c in data['catalogue']]
    result = {}
    for group in ('original', 'messy'):
        for cohort in (*COHORTS, 'all'):
            indices = [i for i, r in enumerate(data['materials']) if r['material_no'] and r['group'] == group
                       and (cohort == 'all' or r['cohort'] == cohort)]
            correct = sum(keys[int(winners[i])] == data['materials'][i]['material_no'] for i in indices)
            result[f'materials.{group}.{cohort}.recall_at_1'] = dict(
                value=correct / len(indices) if indices else None, n=len(indices), correct=correct,
                keys=len({data['materials'][i]['material_no'] for i in indices}))
    return result


def hit_parity(reference, winners, gap=.002):
    reference = np.asarray(reference)
    winners = np.asarray(winners, dtype=int)
    order = np.argsort(-reference, axis=1, kind='stable')
    best = order[:, 0]
    margins = reference[np.arange(len(best)), best] - reference[np.arange(len(best)), order[:, 1]]
    deficits = reference[np.arange(len(best)), best] - reference[np.arange(len(best)), winners]
    same = winners == best
    near = ~same & (margins <= gap) & (deficits <= gap)
    outside = ~same & ~near
    return dict(passed=not bool(outside.any()), n=len(best), identical=int(same.sum()),
                near_ties=int(near.sum()), outside=int(outside.sum()),
                differences=[dict(index=int(i), hf=int(best[i]), extension=int(winners[i]),
                                  hf_gap=float(margins[i]), hf_deficit=float(deficits[i]))
                             for i in np.flatnonzero(~same)])


def verdict(gates, values, parity):
    rows = []
    for entry in ENTRIES:
        for name, floor in gates[entry]['floors'].items():
            metric = values.get(entry, {}).get(name, {})
            value = metric.get('value')
            ok = value is not None and math.isfinite(value) and value >= floor
            rows.append(dict(entry=entry, metric=name, floor=floor, result=value if value is not None and math.isfinite(value) else None,
                             n=metric.get('n', 0), keys=metric.get('keys', 0), passed=ok))
    passed = (bool(rows) and all(r['passed'] for r in rows)
              and {'vectors', 'dense', 'mapping'} <= parity.keys()
              and all(p['passed'] for p in parity.values()))
    return dict(verdict='PASS' if passed else 'FAIL', floors=rows, parity=parity, metrics=values)


def write_report(path, report):
    atomic(path, report)
    lines = [f"# {report['verdict']}", '', '## Floors', '',
             '| Entry / metric | Floor | Result | n | Unique keys | Pass |', '|---|---:|---:|---:|---:|---|']
    for r in report['floors']:
        lines.append(f"| {r['entry']} / {r['metric']} | {r['floor']:.9f} | {r['result']} | {r['n']} | {r['keys']} | {'PASS' if r['passed'] else 'FAIL'} |")
    lines += ['', '## Parity', '', '```json', json.dumps(report['parity'], indent=2), '```', '', '## Comparison', '',
              'Reported only; computed after the Granite verdict was written.', '',
              '| Pipeline / metric | Result | n | Unique keys |', '|---|---:|---:|---:|']
    for pipeline, metrics in report.get('comparison', {}).get('metrics', {}).items():
        for name, m in metrics.items():
            lines.append(f"| {pipeline} / {name} | {m['value']} | {m['n']} | {m['keys']} |")
    lines += ['', 'Report-only Granite identity diagnostics:', '',
              '| Metric | Result | n | Unique keys |', '|---|---:|---:|---:|']
    for name in ('gleif.rename.auc', 'gleif.all.auc'):
        m = report.get('metrics', {}).get(ENTRIES[0], {}).get(name)
        if m:
            lines.append(f"| {name} | {m['value']} | {m['n']} | {m['keys']} |")
    lines += ['', '## Not run', ''] + ['- ' + s for s in report.get('not_run', [])]
    if report.get('development_check'):
        lines += ['', '## Development reproduction', '', '```json', json.dumps(report['development_check'], indent=2), '```']
    lines += ['', 'Material keys count distinct gold catalogue IDs. Identity keys count source-query entities for vendors '
              'and connected LEI components for GLEIF. Groups are never pooled. No-match requests are excluded from recall.', '']
    path.with_suffix('.md').write_text('\n'.join(lines))


def sql_tools():
    return load_module('exam_sql', ROOT / 'tools/check_text_catalogue_parity.py')


def extension_vectors(args, run, records):
    sql = sql_tools()
    result = []
    for start in range(0, len(records), 128):
        batch = records[start:start + 128]
        def compute():
            query = 'CREATE TEMP TABLE feed(i INTEGER,t VARCHAR,k VARCHAR);\n' + sql.inserts('feed', [(i, r['text'], r['kind']) for i, r in enumerate(batch)])
            query += '\nSELECT i,text_embed(t) AS v FROM feed ORDER BY i;'
            rows = sql.run_sql(args.build / 'duckdb', args.extension, query, 8)
            if [r['i'] for r in rows] != list(range(len(batch))):
                raise ValueError('vector output order mismatch')
            return [r['v'] for r in rows]
        result.extend(run.cache(f'ggml-{start}', compute))
        print('extension vectors', len(result), '/', len(records), flush=True)
    return np.asarray(result, dtype=np.float64)


def hf_vectors(args, run, records):
    import torch
    from granite_reference import load, encode
    torch.set_num_threads(8)
    torch.set_num_interop_threads(1)
    model = tokenizer = None
    result = []
    for start in range(0, len(records), 128):
        batch = records[start:start + 128]
        def compute():
            nonlocal model, tokenizer
            if model is None:
                model, tokenizer = load(args.source)
            return [r['normalized'] for r in encode(model, tokenizer, batch)]
        result.extend(run.cache(f'hf-{start}', compute))
    return np.asarray(result, dtype=np.float64)


def mapping(args, run, data):
    sql = sql_tools()
    cats = [(c['material_no'], ' | '.join(c[k] for k in ('canonical_en', 'canonical_de') if c[k])) for c in data['catalogue']]
    def compute():
        query = ('CREATE TEMP TABLE requests(i INTEGER,t VARCHAR);\nCREATE TEMP TABLE catalogue(id VARCHAR,t VARCHAR);\n'
                 + sql.inserts('requests', [(i, r['description']) for i, r in enumerate(data['materials'])]) + '\n'
                 + sql.inserts('catalogue', cats)
                 + "\nSELECT i,match_id,match_score,match_runner_up_id,match_runner_up_score,match_score_method FROM text_map_to_catalogue('requests','t','catalogue','id','t',numbers:=true) ORDER BY i;")
        rows = sql.run_sql(args.build / 'duckdb', args.extension, query, 8)
        if [r['i'] for r in rows] != list(range(len(data['materials']))):
            raise ValueError('mapping output coverage mismatch')
        if any(r['match_score_method'] != 'embedding+numbers' for r in rows):
            raise ValueError('mapping score method mismatch')
        return rows
    return run.once('mapping', compute)


def numeric_scores(args, data, mode='jaccard'):
    path = args.spike / 'spike/text/round4/r4b/numeric.py'
    if digest(path) != NUMERIC_SHA:
        raise ValueError('frozen number rules changed')
    numeric = load_module('exam_numeric', path)
    cat = [numeric.tokens(' | '.join(c[k] for k in ('canonical_en', 'canonical_de') if c[k])) for c in data['catalogue']]
    return np.asarray([[numeric.agreement(numeric.tokens(r['description']), c, mode) for c in cat] for r in data['materials']])


def matrices(data, records, vectors):
    if vectors.shape != (len(records), 768) or not np.isfinite(vectors).all() or not np.allclose(np.linalg.norm(vectors, axis=1), 1, atol=1e-5):
        raise ValueError('invalid normalized vectors')
    by_id = {r['record_id']: v for r, v in zip(records, vectors, strict=True)}
    dense = np.asarray([by_id['mat:' + r['record_id']] for r in data['materials']]) @ np.asarray([by_id['cat:' + c['material_no']] for c in data['catalogue']]).T
    scores = [float(by_id[f'pair:{i}:a'] @ by_id[f'pair:{i}:b']) for i in range(len(data['pairs']))]
    return dense, scores


def vendor_retrieval(data, records, vectors):
    by_id = {r['record_id']: v for r, v in zip(records, vectors, strict=True)}
    vendors = sorted(data['vendors'], key=lambda r: r['record_id'])
    entities = {r['record_id']: r['entity_id'] for r in data['vendor_truth']}
    matrix = np.asarray([by_id['vendor:' + r['record_id']] for r in vendors])
    scores = matrix @ matrix.T
    strata = {c: [] for c in ('all', 'DE', 'EN', 'other')}
    for i, row in enumerate(vendors):
        candidates = [j for j, r in enumerate(vendors) if j != i and r['country'] == row['country']]
        gold = {j for j in candidates if entities[vendors[j]['record_id']] == entities[row['record_id']]}
        if not gold:
            continue
        ranked = sorted(candidates, key=lambda j: (-scores[i, j], vendors[j]['record_id']))
        rank = min(ranked.index(j) + 1 for j in gold)
        language = 'DE' if row['country'] in ('DE', 'AT', 'CH') else 'EN' if row['country'] in ('GB', 'US') else 'other'
        for group in ('all', language):
            strata[group].append((rank, entities[row['record_id']]))
    return {f'vendors.{cohort}.recall_at_{k}': dict(value=sum(r <= k for r, _ in rows) / len(rows),
            n=len(rows), keys=len({key for _, key in rows}))
            for cohort, rows in strata.items() if rows for k in (1, 10)}


def evaluate(args, data, records, hf, ggml, mapped, gates):
    hd, hp = matrices(data, records, hf)
    gd, gp = matrices(data, records, ggml)
    numbers = numeric_scores(args, data)
    keys = [c['material_no'] for c in data['catalogue']]
    hits = np.asarray([keys.index(r['match_id']) for r in mapped])
    cosine = np.sum(hf * ggml, axis=1) / (np.linalg.norm(hf, axis=1) * np.linalg.norm(ggml, axis=1))
    parity = dict(vectors=dict(passed=bool((cosine >= .999).all()), n=len(cosine), minimum_cosine=float(cosine.min()),
                              failures=int((cosine < .999).sum())),
                  dense=hit_parity(hd, gd.argmax(axis=1)), mapping=hit_parity(hd + .5 * numbers, hits))
    for name in ('dense', 'mapping'):
        for diff in parity[name]['differences']:
            row = data['materials'][diff['index']]
            diff.update(request_id=row['record_id'], group=row['group'], cohort=row['cohort'],
                        hf_key=keys[diff['hf']], extension_key=keys[diff['extension']])
    values = {ENTRIES[0]: dict(material_metrics(data, gd.argmax(axis=1)), **identity_metrics(data['pairs'], gp)),
              ENTRIES[1]: material_metrics(data, hits)}
    result = verdict(gates, values, parity)
    result['hf_metrics'] = dict(dense=dict(material_metrics(data, hd.argmax(axis=1)), **identity_metrics(data['pairs'], hp)),
                                mapping=material_metrics(data, (hd + .5 * numbers).argmax(axis=1)))
    result['vendor_retrieval_report_only'] = vendor_retrieval(data, records, ggml)
    result['excluded_no_match'] = sum(not r['material_no'] for r in data['materials'])
    if args.split == 'dev':
        floors = read_json(ROOT / 'bench/text/granite-floors.json', 'dev')
        checks = []
        for r in floors['rows']:
            entry = ENTRIES[r['pipeline'] != 'dense']
            observed = values[entry][r['metric']]['value']
            checks.append(dict(metric=r['metric'], pipeline=r['pipeline'], expected=r['development_estimate'],
                               result=observed, passed=abs(observed - r['development_estimate']) <= 1e-12))
        baseline = read_json(ROOT / 'bench/text/catalogue-granite-parity.json', 'dev')
        expected = {r['request_id']: r['match_id'] for r in baseline['records']}
        exact = sum(expected[r['record_id']] == m['match_id'] for r, m in zip(data['materials'], mapped, strict=True))
        result['development_check'] = dict(passed=all(r['passed'] for r in checks) and exact == 1920,
                                          mapping_identical=exact, mapping_n=len(mapped), metrics=checks)
    return result


def gemma_worker(args):
    """Runs only in the spike's existing environment, after verdict publication."""
    runtime = load_module('exam_gemma_runtime', args.spike / 'spike/text/round4/r4b/embeddinggemma2/runtime.py')
    import sqlite3
    published = read_json(args.worker_verdict)
    if published.get('verdict') not in ('PASS', 'FAIL'):
        raise RuntimeError('comparison worker requires a published Granite verdict')
    records = read_json(args.worker_input)
    formatted = [runtime.format_text('A', r) for r in records]
    # The existing spike cache is keyed by exact formatted text. Read-only;
    # comparison-only vectors never enter Granite's verdict.
    cache = {}
    db_path = runtime.R / 'vectors.sqlite'
    with sqlite3.connect(db_path.as_uri() + '?mode=ro', uri=True) as db:
        for text in dict.fromkeys(formatted):
            row = db.execute('SELECT vec FROM vectors WHERE text=?', (text,)).fetchone()
            if row:
                cache[text] = np.frombuffer(row[0], dtype=np.float32)
    missing = list(dict.fromkeys(t for t in formatted if t not in cache))
    if missing:
        model, tokenizer = runtime.load()
        for start in range(0, len(missing), 32):
            batch = missing[start:start + 32]
            vectors, _ = runtime.encode(batch, model, tokenizer)
            cache.update(zip(batch, vectors))
    atomic(args.worker_output, [cache[t].tolist() for t in formatted])


def comparison(args, run, data, records):
    # The verdict is durable before even loading the comparison's model code.
    if not run.report.exists():
        raise RuntimeError('Granite verdict must be published before comparison')
    root = args.spike / 'spike/text/round4/r4b/embeddinggemma2'
    selection_document = read_json(root / 'selection.json')
    for name in ('runtime.py', 'embed.py'):
        if digest(root / name) != selection_document['hashes']['r4b/embeddinggemma2/' + name]:
            raise ValueError('frozen comparison script changed')
    selection = selection_document['selected']
    if (selection['prompt'], selection['mode'], selection['weight']) != ('A', 'coverage', .5):
        raise ValueError('comparison selection changed')
    # Verify existing download ledger pins to the frozen Google revision.
    ledger = read_json(root / 'downloads.json')
    for item in ledger:
        if item['path'].startswith('google/'):
            if '/f9972ac22e696a105c482202646979e33e4b5a1e/' not in item['url'] or digest(root / item['path']) != item['sha256']:
                raise ValueError('comparison checkpoint mismatch')
    def compute():
        inp, out = run.directory / 'gemma-input.json', run.directory / 'gemma-output.json'
        atomic(inp, records)
        subprocess.run(['uv', 'run', '--no-project', '--python', str(root / '.venv/bin/python'),
                        str(Path(__file__)), '--worker', '--spike', str(args.spike),
                        '--worker-input', str(inp), '--worker-output', str(out), '--worker-verdict', str(run.report)], check=True)
        return read_json(out)
    vectors = run.cache('gemma-vectors', compute)
    # Spike renormalizes fp32 vectors in float64 for Gemma's dimensional projections.
    v = np.asarray(vectors, dtype=np.float64)
    v /= np.linalg.norm(v, axis=1, keepdims=True)
    dense, pairs = matrices(data, records, v)
    return dict(model='google/embeddinggemma-2', prompt='A', number_mode='coverage', weight=.5,
                affects_verdict=False, metrics=dict(dense=dict(material_metrics(data, dense.argmax(axis=1)),
                **identity_metrics(data['pairs'], pairs)), numbers=material_metrics(data, (dense + .5 * numeric_scores(args, data, 'coverage')).argmax(axis=1))))


def reuse_dev_vectors(run, source, manifest, count):
    old = read_json(source / 'manifest.json', split='dev')
    for key in ('split', 'sources', 'extension', 'feed_sha256'):
        if old.get(key) != manifest[key] or manifest['split'] != 'dev':
            raise ValueError('incompatible development vector checkpoint')
    for backend in ('hf', 'ggml'):
        for start in range(0, count, 128):
            name = f'{backend}-{start}.json'
            dest = run.directory / name
            if not dest.exists():
                atomic(dest, read_json(source / name, split='dev'))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--split', choices=['dev', 'heldout4'], default='dev')
    p.add_argument('--go', action='store_true')
    p.add_argument('--resume', action='store_true')
    p.add_argument('--spike', type=Path, default=ROOT.parent / 'anofox-tabular-text-spike')
    p.add_argument('--fixtures', type=Path, default=ROOT / 'test/data/text')
    p.add_argument('--build', type=Path, default=ROOT / 'build/release')
    p.add_argument('--source', type=Path, default=Path.home() / '.cache/anofox-text-embed/granite/source')
    p.add_argument('--dev-vectors', type=Path, help='Reuse compatible development HF/ggml checkpoints only')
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
    if args.split == 'heldout4' and not args.go:
        p.error('reserved exam requires --split heldout4 --go')
    if args.split != 'dev' and args.dev_vectors is not None:
        p.error('--dev-vectors cannot be used for the reserved exam')
    args.extension = args.build / 'extension/anofox_tabular/anofox_tabular.duckdb_extension'
    output = ROOT / 'bench/text' / ('granite-heldout4.json' if args.split == 'heldout4' else 'granite-exam-dev.json')
    with ExamRun(output, args.resume) as run:
        gates = read_json(ROOT / 'bench/text/gates.json')
        for entry in ENTRIES:
            if gates[entry]['model'] != MODEL or gates[entry]['revision'] != REVISION or gates[entry]['parity']['fp32_cosine_min'] != .999 or gates[entry]['parity']['hf_score_gap_max'] != .002:
                raise ValueError('unsupported gate protocol')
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
                        dependencies={name: digest(HERE / name) for name in ('granite_reference.py', 'source.json', 'uv.lock')},
                        feed_sha256=hashlib.sha256(json.dumps(records, sort_keys=True).encode()).hexdigest())
        run.bind(manifest)
        if args.dev_vectors:
            reuse_dev_vectors(run, args.dev_vectors, manifest, len(records))
        hf = hf_vectors(args, run, records)[indices]
        ggml = extension_vectors(args, run, records)[indices]
        mapped = mapping(args, run, data)
        result = run.once('score', lambda: evaluate(args, data, data['records'], hf, ggml, mapped, gates))
        result['provenance'] = manifest
        result['unique_text_kind_vectors'] = len(records)
        result.update(split=args.split, threads=8, sources=data['sources'], comparison={},
                      not_run=['EmbeddingGemma 2 comparison pending', 'Quantized models, rerankers, calibrated rejection thresholds'])
        if args.split == 'dev':
            result['not_run'].append('Reserved heldout4 exam and all reserved fixtures')
        write_report(output, result)
        try:
            result['comparison'] = comparison(args, run, data, data['records'])
            result['not_run'].remove('EmbeddingGemma 2 comparison pending')
        except Exception as exc:
            result['comparison'] = dict(status='NOT RUN / incomplete', error_type=type(exc).__name__)
            result['not_run'][0] = 'EmbeddingGemma 2 comparison incomplete; see local execution log'
            print('Comparison failed:', type(exc).__name__, file=sys.stderr)
        write_report(output, result)
        print(result['verdict'], output.relative_to(ROOT), flush=True)
        return 0 if result['verdict'] == 'PASS' and result.get('development_check', {}).get('passed', True) else 1


if __name__ == '__main__':
    raise SystemExit(main())
