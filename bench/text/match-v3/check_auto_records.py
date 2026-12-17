"""Header-less auto inference on the pinned dev-v3 customer population."""
import argparse
from collections import Counter
import csv
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import time
import numpy as np
from selection import auc

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
KINDS = ['person_name', 'company_name', 'address', 'email', 'phone', 'vat', 'iban']


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--data', type=Path, required=True)
    p.add_argument('--reference-cache', type=Path, default=Path.home()/'.cache/anofox-text-match-v3')
    args = p.parse_args()
    load = lambda path: json.loads(path.read_text())
    records = load(args.reference_cache/'task15/record-fields.json')
    old = load(args.reference_cache/'task15/pairs.json')
    customers = {r['record_id']: r for r in csv.DictReader((args.data/'customers.csv').open())}
    pairs = list(csv.DictReader((args.data/'customer_pairs.csv').open()))
    assert [r['pair'] for r in records] == pairs
    expected_hash = load(args.reference_cache/'task15/input-hashes.json')['customer_pairs.csv']
    assert hashlib.sha256((args.data/'customer_pairs.csv').read_bytes()).hexdigest() == expected_hash
    text_pairs = {kind: {r['pair_id']: r for r in csv.DictReader((args.data/name).open())}
                  for kind, name in [('person_name','person_pairs.csv'), ('address','address_pairs.csv')]}
    rows = []
    for rec in records:
        row = dict(id=rec['pair']['pair_id'], language=rec['cohort'], label=int(rec['pair']['is_match']=='true'))
        fields = {old[i]['kind']: old[i] for i in rec['fields']}
        for n, kind in enumerate(KINDS, 1):
            for side, key, rid in [('c', 'a', 'left_id'), ('d', 'b', 'right_id')]:
                # Match the frozen record construction: person/address pair texts
                # and customer columns, including repaired dev-v3 phones.
                if kind in text_pairs:
                    value = text_pairs[kind][rec['pair']['pair_id']]['left_text' if key == 'a' else 'right_text']
                else:
                    column = 'company' if kind == 'company_name' else kind
                    value = customers[rec['pair'][rid]][column]
                if kind != 'phone':
                    assert value == fields[kind][key], (row['id'], kind, key)
                assert row['language'] == customers[rec['pair']['left_id']]['language']
                row[f'{side}{n}'] = value
        rows.append(row)
    columns = lambda prefix: '[' + ','.join(f"'{prefix}{i}'" for i in range(1,8)) + ']'
    left, right = columns('c'), columns('d')
    with tempfile.TemporaryDirectory(prefix='anofox-auto-records-') as tmp:
        source = Path(tmp)/'input.json'
        source.write_text(json.dumps(rows))
        # Explicit VARCHAR protects literal identifiers against JSON numeric inference.
        cols = ','.join(f'CAST({side}{i} AS VARCHAR) {side}{i}' for side in ['c','d'] for i in range(1,8))
        setup = f"SET threads=8; CREATE TABLE pairs AS SELECT id,{cols} FROM read_json_auto('{source}'); "
        def sql(query):
            r = subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'), '-json', '-c', setup+query], cwd=ROOT, capture_output=True, text=True, check=True)
            return json.loads(r.stdout)
        types = sql(f"SELECT * FROM text_match_types('pairs',{left},{right})")
        start = time.monotonic()
        scored = sql(f"SELECT record_pair_id,record_score,record_status FROM text_match_records('pairs','id',{left},{right})")
        elapsed = time.monotonic()-start
    by_id = {r['record_pair_id']:r for r in scored}
    assert set(by_id) == {r['id'] for r in rows}
    reference = load(HERE/'task20/reverification.json')['records']
    result = dict(source_commit='0ee60b3', pairs=len(rows), seconds=elapsed, pairs_per_second=len(rows)/elapsed,
                  options='default sample_size=200; use_decide=false; no kinds map; neutral c1..c7/d1..d7',
                  expected_kinds=dict(zip([f'c{i}' for i in range(1,8)],KINDS)), inferred_types=types,
                  input_hashes={name:hashlib.sha256((args.data/name).read_bytes()).hexdigest() for name in ['customers.csv','customer_pairs.csv','person_pairs.csv','address_pairs.csv']}, languages={})
    result['kind_differences'] = [dict(column=r['column_name'], expected=result['expected_kinds'][r['column_name']], inferred=r['kind']) for r in types if r['kind'] != result['expected_kinds'][r['column_name']]]
    lines = ['# Header-less customer record inference', '', result['options']+'.', '',
             'Frozen reference AUCs use explicit kinds. Auto AUC below is over non-abstained scores only; coverage and status counts are reported alongside it.', '',
             '| Language | Pairs | Scored | Auto AUC | Frozen explicit AUC | Statuses |', '|---|---:|---:|---:|---:|---|']
    for lang in ['EN','DE']:
        rr = [r for r in rows if r['language']==lang]
        ok = [r for r in rr if by_id[r['id']]['record_status']=='ok' and by_id[r['id']]['record_score'] is not None]
        labels = np.array([r['label'] for r in ok])
        score = float(auc(labels,np.array([by_id[r['id']]['record_score'] for r in ok]))) if len(set(labels))==2 else None
        statuses = dict(Counter(by_id[r['id']]['record_status'] for r in rr))
        result['languages'][lang] = dict(pairs=len(rr), scored=len(ok), coverage=len(ok)/len(rr), auc=score, reference_auc=reference[lang]['auc'], statuses=statuses)
        lines.append(f"| {lang} | {len(rr)} | {len(ok)} | {score} | {reference[lang]['auc']} | {statuses} |")
    lines += ['', 'Columns differing from explicit kinds: '+json.dumps(result['kind_differences'])+'. All other columns agree.', '', 'Unresolved columns abstain per field and are excluded from record eligibility; at least two other fields must remain. Compare status coverage before interpreting AUC differences; field-level abstentions also change the contributing fields.', '', '## Inferred columns', '', '```json', json.dumps(types,indent=2), '```', '', 'Expected explicit kinds: '+json.dumps(result['expected_kinds'])+'.', '', f'Scoring: {elapsed:.2f} seconds, {len(rows)/elapsed:.2f} pairs/s.']
    (HERE/'auto-records.json').write_text(json.dumps(result,indent=2)+'\n')
    (HERE/'auto-records.md').write_text('\n'.join(lines)+'\n')
    print(json.dumps(result,indent=2))


if __name__ == '__main__':
    main()
