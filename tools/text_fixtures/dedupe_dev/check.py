# /// script
# requires-python = ">=3.11"
# ///
"""Validate test/data/text/dedupe_dev; --damage-tests proves each check can fail."""
import csv
import hashlib
import json
import subprocess
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'test/data/text/dedupe_dev'
PARTS = ('dev', 'select', 'confirm')
COHORTS = ('customers', 'vendors', 'materials')
FIELDS = {
    'customers': ['person', 'company', 'street', 'unit', 'postal_code', 'city', 'country', 'email', 'phone', 'vat', 'iban'],
    'vendors': ['name', 'legal_form', 'street', 'city', 'postal_code', 'country'],
    'materials': ['description', 'family', 'series'],
}
MAX_BYTES = 2_000_000


def sha(data):
    return hashlib.sha256(data).hexdigest()


def load(part, cohort):
    with (OUT / f'{part}_{cohort}.csv').open(newline='') as handle:
        return list(csv.DictReader(handle))


def check_file(part, cohort):
    path = OUT / f'{part}_{cohort}.csv'
    rows = load(part, cohort)
    problems = []
    if path.stat().st_size >= MAX_BYTES:
        problems.append(f'{path.name} is not below {MAX_BYTES} bytes')
    ids = Counter(r['row_id'] for r in rows)
    if any(n > 1 for n in ids.values()):
        problems.append(f'{path.name}: duplicate row_id')
    for r in rows:
        payload = '|'.join(f'{k}={r[k]}' for k in r if k != 'output_hash')
        if sha(payload.encode()) != r['output_hash']:
            problems.append(f'{path.name}: output_hash mismatch for {r["row_id"]}')
            break
        if r['report_only'] not in ('true', 'false'):
            problems.append(f'{path.name}: bad report_only {r["report_only"]}')
        if r['seed'] != '202612230801':
            problems.append(f'{path.name}: unexpected seed {r["seed"]}')
    core = [r for r in rows if r['report_only'] == 'false']
    entities = defaultdict(set)
    for r in core:
        entities[r['entity_id']].add(r['language'])
    if any(len(v) > 1 for v in entities.values()):
        problems.append(f'{path.name}: core entity spans languages')
    # every core entity of a cohort is clustered in exactly one language execution
    # report-only rows must never be part of a core execution: they are tagged
    if not core:
        problems.append(f'{path.name}: no core rows')
    if cohort == 'materials' and not any(r['report_only'] == 'true' for r in rows):
        problems.append(f'{path.name}: mixed-language report rows missing')
    return problems


def check_cross_partition():
    """No core entity, email or company may appear in two partitions."""
    seen = defaultdict(set)
    for part in PARTS:
        for cohort in COHORTS:
            for r in load(part, cohort):
                if r['report_only'] != 'false':
                    continue
                seen['entity:' + r['entity_id']].add(part)
                if r.get('email'):
                    seen['email:' + r['email'].lower()].add(part)
                if r.get('company'):
                    seen['company:' + r['company'].lower()].add(part)
    return [f'cross-partition overlap {k}: {sorted(v)}' for k, v in seen.items() if len(v) > 1]


def check_hashes():
    problems = []
    for line in (OUT / 'SHA256SUMS').read_text().splitlines():
        digest, name = line.split('  ', 1)
        if sha((ROOT / name).read_bytes()) != digest:
            problems.append(f'checksum mismatch {name}')
    return problems


def damage_tests():
    """Each mutation of a copy must be detected by the corresponding check."""
    import tempfile
    good = load('select', 'customers')
    results = {}
    with tempfile.TemporaryDirectory() as temp:
        original = OUT / 'select_customers.csv'

        def with_mutation(name, mutate, fn):
            backup = original.read_bytes()
            try:
                rows = load('select', 'customers')
                mutate(rows)
                with original.open('w', newline='') as handle:
                    w = csv.DictWriter(handle, fieldnames=list(rows[0]), lineterminator='\n')
                    w.writeheader()
                    w.writerows(rows)
                results[name] = bool(fn())
            finally:
                original.write_bytes(backup)

        def first(rows):
            return rows[0]

        with_mutation('hash', lambda rows: first(rows).__setitem__('person', first(rows)['person'] + 'x'),
                      lambda: check_file('select', 'customers'))
        with_mutation('duplicate', lambda rows: rows.append(dict(first(rows))),
                      lambda: check_file('select', 'customers'))

        def leak(rows):
            dev_entity = next(r['entity_id'] for r in load('dev', 'customers') if r['report_only'] == 'false')
            row = dict(first(rows), row_id='X1', entity_id=dev_entity)
            row['output_hash'] = hash_of(row)
            rows.append(row)
        with_mutation('cross_partition', leak, check_cross_partition)

        # checksums must notice any byte change after they were written
        backup = original.read_bytes()
        try:
            original.write_bytes(backup[:-1] + bytes([backup[-1] ^ 1]))
            results['checksum'] = bool(check_hashes())
        finally:
            original.write_bytes(backup)
    return results


def hash_of(row):
    return sha('|'.join(f'{k}={row[k]}' for k in row if k != 'output_hash').encode())


def main():
    damage = '--damage-tests' in sys.argv
    problems = [p for part in PARTS for cohort in COHORTS for p in check_file(part, cohort)]
    problems += check_cross_partition()
    if not (OUT / 'SHA256SUMS').exists():
        problems.append('SHA256SUMS missing; run tools/text_fixtures/dedupe_dev/regenerate.sh')
    else:
        problems += check_hashes()
    if damage:
        results = damage_tests()
        print(json.dumps(results, indent=1))
        if not all(results.values()):
            raise SystemExit('a damaged file was not detected')
        return
    for problem in problems:
        print('FAIL', problem)
    if problems:
        raise SystemExit(1)
    print(f'OK {sum(len(load(p, c)) for p in PARTS for c in COHORTS)} rows')


if __name__ == '__main__':
    main()
