"""One-shot frozen gate. Inference checkpoints are immutable; rendering is separate."""
import argparse
import csv
import hashlib
import json
import math
import os
import subprocess
import sys
from pathlib import Path
import numpy as np
from gte_reference import HERE, PINS, sha, load, encode, verify
sys.path.insert(0, str(HERE.parent / 'e5'))
from phase2_reference import records_from_rows
from phase2_evaluate import score, metric_values

ROOT = HERE.parents[2]
STAGE = Path.home() / '.cache/anofox-text-embed/gte'
FILES = ('materials_catalogue.csv', 'materials_messy_heldout3.csv', 'vendors_heldout3.csv',
         'gleif_de_pairs_heldout3.csv', 'vendors_heldout3_truth.csv')
BACKENDS = ('hf', 'f32', 'q8', 'e5')


def canonical(value):
    return json.dumps(value, sort_keys=True, ensure_ascii=False, allow_nan=False, separators=(',', ':'))


def digest(value):
    return hashlib.sha256(canonical(value).encode()).hexdigest()


def atomic(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    pending = path.with_suffix('.tmp')
    with pending.open('w') as stream:
        stream.write(canonical(value) + '\n')
        stream.flush()
        os.fsync(stream.fileno())
    pending.replace(path)


def inputs(directory):
    """Explicit allowlist: no globs, directory traversal, or mixed-split reader."""
    rows = []
    for name in FILES:
        with (directory / name).open() as stream:
            rows.append(list(csv.DictReader(stream)))
    cat, materials, vendors, pairs, truth = rows
    for values in (materials, vendors, pairs):
        if not values or any(r.get('split') != 'heldout3' for r in values):
            raise ValueError('heldout3-only rows required')
    if {r['record_id'] for r in vendors} != {r['record_id'] for r in truth}:
        raise ValueError('vendor truth coverage mismatch')
    return records_from_rows(cat, materials, vendors, pairs, truth)


def exact_mcnemar(gte_only, baseline_only):
    n = gte_only + baseline_only
    return min(1.0, 2 * sum(math.comb(n, k) for k in range(min(gte_only, baseline_only) + 1)) / 2**n)


def paired(gte, baseline):
    if len(gte) != len(baseline) or not gte:
        raise ValueError('paired cohort missing or mismatched')
    a, b = np.asarray(gte) <= 10, np.asarray(baseline) <= 10
    only_a, only_b = int(np.sum(a & ~b)), int(np.sum(b & ~a))
    return dict(n=len(a), gte_only=only_a, e5_only=only_b, both=int(np.sum(a & b)),
                neither=int(np.sum(~a & ~b)), gte_value=float(a.mean()), e5_value=float(b.mean()),
                passed=only_a > only_b, exact_mcnemar_p=exact_mcnemar(only_a, only_b),
                p_value_role='information only; not a gate')


def assess(predictions, truth, gates):
    metrics = {b: score(predictions[b], truth, 384 if b == 'e5' else 768, True) for b in BACKENDS}
    flat = {b: metric_values(m) for b, m in metrics.items()}
    reference = {r['record_id']: r for r in predictions['hf']['records']}
    parity = {}
    for backend in ('f32', 'q8'):
        cosines = []
        ids_match = True
        for row in predictions[backend]['records']:
            ref = reference[row['record_id']]
            a, b = np.asarray(row['normalized'], dtype=np.float64), np.asarray(ref['normalized'], dtype=np.float64)
            cosines.append(float(a @ b / (np.linalg.norm(a) * np.linalg.norm(b))))
            ids_match &= row['ids'] == ref['ids']
        minimum = min(cosines)
        parity[backend] = dict(minimum_cosine=minimum, token_ids_equal=ids_match,
                               passed=minimum >= gates['fp32_cosine_min'] and ids_match)
    floors = []
    for key, floor in gates['floors'].items():
        task, cohort, metric = key.split('.')
        sample = metrics['f32'][task][cohort]
        n = sample.get('n', sample.get('positive', 0) + sample.get('negative', 0))
        values = {b: flat[b].get(key) for b in BACKENDS}
        floors.append(dict(metric=key, n=n, floor=floor, values=values,
                           passed={b: v is not None and v >= floor for b, v in values.items()}))
    baseline = metrics['e5']['samples']['materials']['DE_to_EN']
    pairs = {b: paired(metrics[b]['samples']['materials']['DE_to_EN'], baseline) for b in ('f32', 'q8')}
    drops = {k: flat['f32'][k] - v for k, v in flat['q8'].items() if k.endswith('recall_at_10')}
    fp32_pass = parity['f32']['passed'] and pairs['f32']['passed'] and all(r['passed']['f32'] for r in floors)
    q8_pass = parity['q8']['passed'] and pairs['q8']['passed'] and all(r['passed']['q8'] for r in floors) and max(drops.values()) <= .005
    for m in metrics.values():
        m.pop('samples')
    return dict(metrics=metrics, floors=floors, parity=parity, paired_improvement=pairs,
                fp32_passed=fp32_pass, q8=dict(passed=q8_pass, registered=False,
                per_cohort_recall10_drop=drops, maximum_drop=max(drops.values()), allowed_drop=.005))


def checked_records(data, records, dimension):
    values = data['records']
    if [r['record_id'] for r in values] != [r['record_id'] for r in records]:
        raise ValueError('checkpoint coverage/order mismatch')
    for row in values:
        v = np.asarray(row['normalized'])
        if v.shape != (dimension,) or not np.isfinite(v).all() or abs(np.linalg.norm(v)-1) > 1e-5:
            raise ValueError('invalid checkpoint vector')
        if not row['ids'] or len(row['ids']) > 512:
            raise ValueError('invalid checkpoint token IDs')
    return values


def infer(records, directory, runner):
    """Fixed shards; complete checkpoints never run again, including after restart."""
    import torch
    torch.set_num_threads(4)
    torch.set_num_interop_threads(1)
    result = {}
    model = tokenizer = None
    for backend in BACKENDS:
        values = []
        size = 16 if backend == 'hf' else 128
        for start in range(0, len(records), size):
            batch = records[start:start+size]
            path = directory / backend / f'{start:06d}.json'
            key = digest(batch)
            if path.exists():
                saved = json.loads(path.read_text())
                if saved['input_sha256'] != key or saved['records_sha256'] != digest(saved['records']):
                    raise ValueError('checkpoint checksum mismatch')
                values.extend(checked_records(saved, batch, 384 if backend == 'e5' else 768))
                continue
            path.parent.mkdir(parents=True, exist_ok=True)
            pending = path.with_suffix('.pending.json')
            data = None
            if pending.exists():
                try:
                    data = json.loads(pending.read_text())
                    checked_records(data, batch, 384 if backend == 'e5' else 768)
                except (ValueError, KeyError):
                    pending.replace(path.with_suffix('.interrupted'))
                    data = None
            if data is None:
                if backend == 'hf':
                    if model is None:
                        model, tokenizer = load(STAGE / 'source')
                    data = dict(records=encode(model, tokenizer, batch))
                    atomic(pending, data)
                else:
                    source = path.with_suffix('.input.json')
                    atomic(source, dict(records=batch))
                    assets = STAGE / 'run1' if backend != 'e5' else STAGE.parent / 'run1'
                    env = dict(os.environ, DATAZOO_DISABLE_TELEMETRY='1', ANOFOX_TEXT_EMBED_FIXTURES=str(assets),
                        ANOFOX_TEXT_EMBED_GOLDENS=str(source), ANOFOX_TEXT_EMBED_MODEL='multilingual-e5-small' if backend == 'e5' else 'gte-multilingual-base',
                        ANOFOX_TEXT_EMBED_MODE='q8' if backend == 'q8' else 'f32', ANOFOX_TEXT_EMBED_OUTPUT=str(pending))
                    with path.with_suffix('.log').open('w') as log:
                        subprocess.run([str(runner), '[embed-once-shard]'], env=env, stdout=log, stderr=log, check=True)
                    data = json.loads(pending.read_text())
            rows = checked_records(data, batch, 384 if backend == 'e5' else 768)
            atomic(path, dict(input_sha256=key, records_sha256=digest(rows), records=rows))
            values.extend(rows)
            print(backend, min(start+size, len(records)), '/', len(records), flush=True)
        result[backend] = dict(records=values)
        atomic(directory / f'{backend}.json', result[backend])
        if backend == 'hf':
            del model
            model = None
    return result


def provenance(runner, input_hashes):
    models = {}
    for name, directory in [('gte', STAGE/'run1'), ('e5', STAGE.parent/'run1')]:
        manifest = json.loads((directory/'manifest.json').read_text())
        models[name] = dict(revision=manifest['source_revision'], files={})
        for filename in ('f32.safetensors', 'q8.safetensors', 'graph.onnx', 'f32.map.json', 'q8.map.json', 'tokenizer.json', 'config.json'):
            if name == 'e5' and filename.startswith('q8'):
                continue
            actual = sha(directory/filename)
            if actual != manifest['files'][filename]['sha256']:
                raise ValueError('model artifact checksum mismatch')
            models[name]['files'][filename] = actual
    verify(STAGE/'source')
    return dict(gates_sha256=sha(ROOT/'bench/text/gates.json'), input_sha256=input_hashes, models=models,
                hf_source=PINS, runner_sha256=sha(runner),
                tools_sha256={str(p.relative_to(ROOT)): sha(p) for p in
                    [Path(__file__), HERE/'gte_reference.py', HERE.parent/'e5/phase2_reference.py',
                     HERE.parent/'e5/phase2_evaluate.py', HERE/'uv.lock', ROOT/'test/cpp/test_text_embed.cpp']},
                policy=dict(hf_batch=16, ggml_shard=128, threads=4, backends=list(BACKENDS)))


def render(report, path):
    lines = ['# GTE heldout3: single frozen evaluation', '',
             f"GTE fp32 verdict: **{'PASS' if report['fp32_passed'] else 'FAIL'}**. "
             f"Vocabulary-only q8: **{'PASS' if report['q8']['passed'] else 'FAIL'}**; not registered.", '',
             '| Metric | n | Frozen floor | ggml fp32 | HF | Verdict | q8 | q8 verdict |',
             '|---|---:|---:|---:|---:|---|---:|---|']
    for row in report['floors']:
        v = row['values']
        lines.append(f"| {row['metric']} | {row['n']} | {row['floor']:.17g} | {v['f32']:.9f} | {v['hf']:.9f} | "
                     f"{'PASS' if row['passed']['f32'] else 'FAIL'} | {v['q8']:.9f} | {'PASS' if row['passed']['q8'] else 'FAIL'} |")
    lines += ['', 'Paired DE→EN recall@10 (strict improvement; p-value is information only):', '',
              '| Backend | n | GTE | e5-small | GTE only | e5 only | Both | Neither | Exact McNemar p | Verdict |',
              '|---|---:|---:|---:|---:|---:|---:|---:|---:|---|']
    for backend, p in report['paired_improvement'].items():
        lines.append(f"| {backend} | {p['n']} | {p['gte_value']:.9f} | {p['e5_value']:.9f} | {p['gte_only']} | "
                     f"{p['e5_only']} | {p['both']} | {p['neither']} | {p['exact_mcnemar_p']:.12g} | {'PASS' if p['passed'] else 'FAIL'} |")
    for backend, p in report['parity'].items():
        lines += ['', f"{backend}: minimum cosine vs HF {p['minimum_cosine']:.12f}; exact tokenizer IDs: {p['token_ids_equal']}."]
    lines += ['', f"q8 maximum per-cohort R@10 drop: {report['q8']['maximum_drop']:.9f} (limit 0.005).",
              'All q8 cohort drops, raw-vector hashes, input/model/tool hashes and frozen gates hash are in the JSON report.',
              'No tuning, repeated scoring/inference run, or throughput claim. Completed shards are retained locally.',
              'heldout and heldout2 fixtures were not accessed. Frozen floors and rules are unchanged.']
    path.write_text('\n'.join(lines)+'\n')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('action', choices=['preflight', 'run', 'resume', 'render'])
    parser.add_argument('--runner', type=Path, default=ROOT/'build/release/test/unittest')
    parser.add_argument('--inputs', type=Path, default=Path('/home/jr/Projects/datazoo/anofox-tabular/test/data/text'))
    args = parser.parse_args()
    if args.action == 'render':
        report = json.loads((STAGE/'heldout3/result.json').read_text())
        atomic(ROOT/'bench/text/gte-heldout3.json', report)
        render(report, ROOT/'bench/text/gte-heldout3.md')
        return
    gates = json.loads((ROOT/'bench/text/gates.json').read_text())['text_embed_gte']
    if args.action == 'preflight':
        directory = STAGE/'gate-preflight'
        saved = json.loads((STAGE/'validation-hf.json').read_text())
        records = [{k: r[k] for k in ('record_id','text','kind')} for r in saved['records']]
        plan = provenance(args.runner, {'validation_reference':sha(STAGE/'validation-hf.json')})
        plan_path = directory/'plan.json'
        if plan_path.exists() and json.loads(plan_path.read_text()) != plan:
            raise ValueError('preflight plan changed; use a fresh preflight directory')
        atomic(plan_path, plan)
        predictions = infer(records, directory, args.runner)
        actual = assess(predictions, saved['truth'], gates)
        expected = json.loads((ROOT/'bench/text/gte-validation-results.json').read_text())['metrics']
        for backend, old in [('hf','hf'),('f32','f32'),('q8','q8'),('e5','e5_small_ggml')]:
            if metric_values(actual['metrics'][backend]) != metric_values(expected[old]):
                raise ValueError('validation metrics differ: '+backend)
        atomic(directory/'passed.json', dict(plan_sha256=digest(plan), all_metrics_exact=True,
               result=actual, predictions_sha256={b:sha(directory/f'{b}.json') for b in BACKENDS}))
        return
    preflight = json.loads((STAGE/'gate-preflight/passed.json').read_text())
    directory = STAGE/'heldout3'
    if (directory/'result.json').exists():
        raise ValueError('evaluation complete; inference cannot be run again')
    current = subprocess.check_output(['git','-C',str(args.inputs.parents[2]),'rev-parse','--short','HEAD'],text=True).strip()
    if current != '68f1d7a':
        raise ValueError('unexpected fixture source revision: '+current)
    subprocess.run(['git', '-C', str(args.inputs.parents[2]), 'diff', '--exit-code', '68f1d7a', '--'] +
                   ['test/data/text/'+n for n in FILES], check=True, stdout=subprocess.DEVNULL)
    records, truth = inputs(args.inputs)
    plan = provenance(args.runner, {n:sha(args.inputs/n) for n in FILES})
    tested = json.loads((STAGE/'gate-preflight/plan.json').read_text())
    if {k:v for k,v in tested.items() if k!='input_sha256'} != {k:v for k,v in plan.items() if k!='input_sha256'}:
        raise ValueError('tested tools/models/gates changed')
    if preflight['plan_sha256'] != digest(tested):
        raise ValueError('preflight receipt mismatch')
    directory.mkdir(parents=True, exist_ok=True)
    marker = directory/'STARTED.json'
    if args.action == 'run':
        with marker.open('x') as out:
            out.write(canonical(plan)+'\n'); out.flush(); os.fsync(out.fileno())
    elif json.loads(marker.read_text()) != plan:
        raise ValueError('cannot resume a different plan')
    predictions = infer(records, directory, args.runner)
    report = assess(predictions, truth, gates)
    report.update(split='heldout3', provenance=plan, frozen_rules=gates,
                  raw_vectors_sha256={b:sha(directory/f'{b}.json') for b in BACKENDS})
    atomic(directory/'result.json', report)
    atomic(ROOT/'bench/text/gte-heldout3.json', report)
    render(report, ROOT/'bench/text/gte-heldout3.md')


if __name__ == '__main__':
    main()
