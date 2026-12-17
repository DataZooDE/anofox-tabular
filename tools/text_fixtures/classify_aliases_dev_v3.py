"""Apply the unchanged frozen lexical split; no model dependencies or inference."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import sys
sys.dont_write_bytecode = True
import frozen_alias_rule as rule

ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / 'test/data/text/match_dev_v3'
RULE_SHA256 = '7043fe2851c4345320f33f7c781cc7625642a076068866c0ab977d4043d49511'
FIELDS = ['pair_id', 'link_class', 'link_reasons', 'rule_version']

def classified_rows():
    frozen = Path(rule.__file__)
    if hashlib.sha256(frozen.read_bytes()).hexdigest() != RULE_SHA256:
        raise ValueError('Frozen visible-link rule bytes changed')
    with (DATA / 'company_pairs.csv').open(newline='', encoding='utf-8') as stream:
        return [dict(pair_id=r['pair_id'], link_class=rule.alias_link(r['legal_name'], r['variant_name']),
                     link_reasons='|'.join(rule.alias_link_reasons(r['legal_name'], r['variant_name'])),
                     rule_version=rule.RULE_VERSION) for r in csv.DictReader(stream)]

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    rows = classified_rows()
    output = DATA / 'company_link_truth.csv'
    if args.check:
        with output.open(newline='', encoding='utf-8') as stream:
            reader = csv.DictReader(stream)
            if reader.fieldnames != FIELDS or list(reader) != rows:
                raise ValueError('Alias link labels differ from the frozen rule')
        print(f'{len(rows)} frozen link labels verified')
    else:
        with output.open('w', newline='', encoding='utf-8') as stream:
            writer = csv.DictWriter(stream, fieldnames=FIELDS, lineterminator='\n')
            writer.writeheader()
            writer.writerows(rows)
        print(f'{len(rows)} alias link labels written')

if __name__ == '__main__':
    main()
