"""Validation metrics and floor proposals. Never reads or writes gates.json."""
import argparse
import json
import math
import sys
from pathlib import Path
import numpy as np
from gte_reference import HERE, sha, write
sys.path.insert(0, str(HERE.parent / 'e5'))
from phase2_evaluate import score, metric_values

SEED = 20261212
BOOTSTRAPS = 10000


def wilson_lower(successes, n):
    """Lower endpoint of a two-sided 95% Wilson score interval."""
    if not n:
        return None
    z = 1.959963984540054
    p = successes / n
    return max(0.0, (p + z*z/(2*n) - z*math.sqrt(p*(1-p)/n + z*z/(4*n*n))) / (1 + z*z/n))


def auc_lower(positive, negative):
    """Two-sided percentile 95% CI; independently resample each label stratum.

    Resampling the pair-score observations estimates uncertainty conditional on
    this fixture; repeated entities/templates can make population uncertainty
    larger. It is not a guarantee of generalization or a gate decision.
    """
    if not positive or not negative:
        return None
    rng = np.random.default_rng(SEED)
    p, n = np.asarray(positive), np.asarray(negative)
    values = np.empty(BOOTSTRAPS)
    for i in range(BOOTSTRAPS):
        pp = rng.choice(p, len(p), replace=True)
        nn = np.sort(rng.choice(n, len(n), replace=True))
        lo = np.searchsorted(nn, pp, side='left')
        hi = np.searchsorted(nn, pp, side='right')
        values[i] = np.mean((lo + hi) / (2 * len(nn)))
    return float(np.quantile(values, .025))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--e5-reference', type=Path, required=True)
    parser.add_argument('--e5-predictions', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    for path in (args.stage, args.e5_reference, args.e5_predictions, args.output):
        if 'heldout' in str(path).lower() or path.name == 'gates.json':
            raise ValueError('validation-only report; gates are never written')
    oracle = json.loads((args.stage / 'validation-hf.json').read_text())
    truth = oracle['truth']
    for cohort in ('materials', 'vendors', 'pairs'):
        if any(r['split'] != 'validation' for r in truth[cohort]):
            raise ValueError('validation-only input required')
    e5 = json.loads(args.e5_reference.read_text())
    features = lambda rows: [{k: r[k] for k in ('record_id', 'text', 'kind')} for r in rows]
    if features(oracle['records']) != features(e5['records']):
        raise ValueError('e5 baseline features or ordering differ')
    if truth != e5['truth']:
        raise ValueError('e5 baseline validation truth differs')
    # Score all backends against exactly the same truth and metric definitions.
    metrics = {'hf': score(oracle, truth, 768, True)}
    inputs = {'hf': sha(args.stage / 'validation-hf.json')}
    for backend in ('f32', 'q8', 'q8_broad'):
        path = args.stage / f'validation-{backend}.json'
        if path.exists():
            metrics[backend] = score(json.loads(path.read_text()), truth, 768)
            inputs[backend] = sha(path)
    metrics['e5_small_hf'] = score(e5, truth)
    metrics['e5_small_ggml'] = score(json.loads(args.e5_predictions.read_text()), truth)
    inputs['e5_small_hf'] = sha(args.e5_reference)
    inputs['e5_small_ggml'] = sha(args.e5_predictions)
    samples = metrics['hf'].pop('samples')
    flat = {key: metric_values(value) for key, value in metrics.items()}
    quantization = {}
    for backend in ('q8', 'q8_broad'):
        if backend in metrics:
            drop = max(flat['f32'][key] - value for key, value in flat[backend].items()
                       if key.endswith('recall_at_10'))
            golden_path = args.stage / f'goldens-{backend}.json'
            golden_cosine = json.loads(golden_path.read_text())['minimum_cosine']
            quantization[backend] = dict(minimum_cosine=metrics[backend]['minimum_cosine'],
                golden_minimum_cosine=golden_cosine,
                max_cohort_recall10_drop=drop,
                numerical_and_recall_check=min(golden_cosine, metrics[backend]['minimum_cosine']) >= .999 and drop <= .005,
                registered=False, absolute_floors='not frozen; no quality gate verdict')
    rows = []
    for key, value in flat['hf'].items():
        task, cohort, metric = key.split('.')
        sample = samples[task][cohort]
        if task == 'gleif':
            n = len(sample['positive']) + len(sample['negative'])
            lower = auc_lower(**sample)
            counts = dict(positive=len(sample['positive']), negative=len(sample['negative']))
        else:
            n = len(sample)
            k = int(metric.rsplit('_', 1)[1])
            lower = wilson_lower(sum(rank <= k for rank in sample), n)
            counts = {}
        rows.append(dict(metric=key, n=n, **counts, values={b: v[key] for b, v in flat.items()},
                         validation_minus_002=value - .02, lower_95_bound=lower))
    sizes = {name: (args.stage / path).stat().st_size for name, path in
             [('fp32', 'run1/f32.safetensors'), ('q8_vocabulary', 'run1/q8.safetensors'),
              ('q8_broad', 'broad/q8.safetensors')] if (args.stage / path).exists()}
    write(args.output, dict(split='validation', status='PROPOSED ONLY; owner approval required',
          confidence_method='two-sided 95% Wilson recall; label-stratified percentile bootstrap AUC',
          bootstrap_seed=SEED, bootstrap_resamples=BOOTSTRAPS, source_sha256=inputs,
          metrics=metrics, quantization=quantization, artifact_sizes_bytes=sizes, proposed_floors=rows))
    lines = ['# GTE validation and proposed floors', '',
             'Validation only. No held-out fixture was opened or scored. No gates were changed.',
             'All backends use the E5 metric definitions and identical validation features/truth.',
             'E5 values reuse its saved validation predictions, after checking input identity.', '',
             '| Metric | n | HF | ggml fp32 | E5-small ggml | validation − 0.02 | lower 95% |',
             '|---|---:|---:|---:|---:|---:|---:|']
    for row in rows:
        v = row['values']
        lines.append(f"| {row['metric']} | {row['n']} | {v['hf']:.6f} | {v.get('f32', float('nan')):.6f} | "
                     f"{v['e5_small_ggml']:.6f} | {row['validation_minus_002']:.6f} | {row['lower_95_bound']:.6f} |")
    lines += ['', 'The owner chooses floors. The −0.02 column is exact, without rounding or clipping.',
              'The confidence column is the lower endpoint of a two-sided 95% interval: Wilson for recall;',
              f'AUC independently resamples positives and negatives ({BOOTSTRAPS:,} draws, seed {SEED}).',
              'AUC n is positives plus negatives; class counts are in the JSON report.',
              'These intervals are conditional on this validation fixture. Repeated entities/templates',
              'and model selection limit population-level interpretation.', '',
              '| Backend | Minimum cosine vs HF | Materials R@1 | R@10 | DE→EN R@10 | Alias AUC |',
              '|---|---:|---:|---:|---:|---:|']
    for backend in ('f32', 'q8', 'q8_broad'):
        if backend in metrics:
            m = metrics[backend]
            lines.append(f"| {backend} | {m['minimum_cosine']:.12f} | {m['materials']['all']['recall_at_1']:.6f} | "
                         f"{m['materials']['all']['recall_at_10']:.6f} | {m['materials']['DE_to_EN']['recall_at_10']:.6f} | "
                         f"{m['gleif']['other_alias']['auc']:.6f} |")
    for backend, result in quantization.items():
        lines += ['', f"{backend}: cosine ≥0.999 and maximum per-cohort R@10 drop ≤0.005: "
                  f"{'PASS' if result['numerical_and_recall_check'] else 'FAIL'} "
                  f"(golden minimum cosine {result['golden_minimum_cosine']:.12f}; "
                  f"maximum drop {result['max_cohort_recall10_drop']:.6f})."]
    lines += ['', 'q8 candidates are not registered; absolute quality floors have not been frozen.',
              'Weight sizes (bytes): ' + ', '.join(f'{name} = {size:,}' for name, size in sizes.items()) + '.',
              'No throughput measurements or claims were made.',
              'Fresh-data evaluation after owner-approved floors remains a merge requirement.']
    args.output.with_suffix('.md').write_text('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
