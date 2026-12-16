"""Build a dev-only rehearsal matrix from the task-13 local validation cache.

No check score enters the matrix. This is not the eventual Lane E data importer.
"""
import argparse
import hashlib
import json
from pathlib import Path


def prepare(data):
    seen, rows = set(), []
    clipped = 0
    for i, row in enumerate(data['rows']):
        # Partition metadata is checked before accessing scores or names.
        if row['partition'] != 'dev' or row['task'] not in ('vendors', 'gleif'):
            continue
        if row['task'] == 'gleif' and row['label'] and (row['rename'] or row['link'] != 'visible_link'):
            continue
        key = row['group']
        if key in seen:
            continue  # C/JW symmetric; do not duplicate argument orders.
        seen.add(key)
        features = {name: data['scores'][name][i] for name in ('C', 'JW')}
        if not 0 <= features['C'] <= 1 + 1e-6:
            raise ValueError('cached cosine outside floating-point tolerance')
        clipped += features['C'] > 1
        features['C'] = min(1., features['C'])
        rows.append(dict(id=key, partition='dev', cluster=row['task']+':'+row['cluster'],
                         cohort='vendor' if row['task']=='vendors' else 'visible_link_alias',
                         label=row['label'], features=features,
                         hard_negative=row['label']==0 and features['JW'] >= .9))
    return dict(scope='development-only', rows=rows,
                provenance=dict(source='task13 validation cache, development rows only',
                                kind='company_name', cosine_upper_clamps=clipped,
                                cosine_policy='clip to [0,1]; reject cached overshoot >1e-6',
                                hard_negative='negative label and normalized JW >= .90',
                                cluster='Round8 GLEIF connected component; vendor source entity conditional on fixed candidate pool',
                                limitation='existing small sample; no final weight selection, no Lane E data yet'))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--cache', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if any('heldout' in p.lower() for p in args.cache.resolve().parts):
        raise ValueError('exam path forbidden before open/hash')
    result = prepare(json.loads(args.cache.read_text()))
    # Hash only the resulting dev-only matrix; do not fingerprint a check matrix.
    result['provenance']['dev_rows_sha256'] = hashlib.sha256(json.dumps(result['rows'], sort_keys=True).encode()).hexdigest()
    args.output.write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()
