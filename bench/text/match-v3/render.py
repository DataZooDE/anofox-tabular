"""Render aggregate development results; never reads fixtures or scores models."""
import json
from pathlib import Path

root = Path(__file__).parent
data = json.loads((root / 'task13-results.json').read_text())
lines = [
    '# Task 13: development-only ablation', '',
    'No blind exam or new release verdict. Dev selects recommendations; check/full are reused validation, descriptive only.', '',
    'See [methodology and limitations](../../../docs/dev/text-match-development.md). '
    'C is clipped Granite cosine; JW is DuckDB 2.0.1. BGE is historical, symmetrized for identity. '
    'Customer BGE is **name-only**, not a record comparator. Customer baselines average available fields; '
    'type rules also require validation and ≥0.75 coverage.', '',
    '**`abstentions_as_misses` is penalized concordance, not ordinary ROC AUC:** '
    'every positive/negative comparison involving an abstention contributes zero. '
    'The JSON reuses the `auc` field for this statistic. `scored` is ordinary AUC on the common scored subset.', '',
    'Intervals are 10,000 paired cluster-bootstrap percentile intervals. Δ is method minus historical BGE '
    'using identical draws. No multiplicity adjustment; a CI containing zero does not establish equivalence.',
]

def fmt(value):
    return 'undefined' if value is None else f'{value:.4f}'

def ci(value):
    return 'undefined' if value is None else '[' + ', '.join(fmt(v) for v in value) + ']'

for partition, cohorts in data['results'].items():
    lines += ['', f'## {partition}', '']
    for cohort, methods in cohorts.items():
        lines += [f'### {cohort}', '']
        if cohort.endswith('/coverage'):
            lines += [f"n={methods['n']}; scored={methods['scored']}; abstained={methods['abstained']}; "
                      f"abstained positives={methods['abstained_positives']}; minimum={methods['minimum']}.", '',
                      'Coverage counts: ' + json.dumps(methods['distribution']) + '.']
            continue
        first = next(iter(methods.values()))
        metric = 'top1' if 'top1' in first else 'auc'
        lines += [f"n={first['n']}; " + (f"gold keys={first['keys']}." if metric == 'top1' else
                  f"positive={first['positive']}; negative={first['negative']}; clusters={first['clusters']}."), '',
                  '| Method | Estimate | 95% CI | Δ BGE | Paired 95% CI | Valid replicates |',
                  '|---|---:|---|---:|---|---:|']
        for method, result in methods.items():
            lines.append(f"| {method} | {fmt(result[metric])} | {ci(result['ci95'])} | "
                         f"{fmt(result['delta_vs_bge'])} | {ci(result['delta_ci95'])} | "
                         f"{result.get('valid_replicates', 10000)} |")

(root / 'task13-results.md').write_text('\n'.join(lines) + '\n')
