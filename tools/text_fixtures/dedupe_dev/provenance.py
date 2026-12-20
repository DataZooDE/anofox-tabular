# /// script
# requires-python = ">=3.11"
# ///
"""Pin generator, spent-input and output hashes for test/data/text/dedupe_dev."""
import hashlib
import json
import platform
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
TEXT = ROOT / 'test/data/text'
OUT = TEXT / 'dedupe_dev'
GENERATOR = ROOT / 'tools/text_fixtures/dedupe_dev/generate.py'
SPLITS = {'match_dev_v3': '0ee60b3', 'match_heldout6': '44c24e0',
          'match_heldout7': '123baaa', 'match_heldout8': '89ac2d3'}
INPUTS = {
    'match_dev_v3': ['customers.csv', 'customer_entities.csv', 'customer_cases.csv', 'vendors_en.csv', 'vendors_en_truth.csv'],
    'match_heldout6': ['customers.csv', 'customer_entities.csv', 'customer_cases.csv', 'vendors.csv', 'vendors_truth.csv',
                       'materials.csv', 'material_families.csv', 'material_pairs.csv', 'pair_cases.csv'],
    'match_heldout7': ['customers.csv', 'customer_entities.csv', 'customer_cases.csv', 'vendors.csv', 'vendors_truth.csv',
                       'materials.csv', 'material_families.csv', 'material_pairs.csv', 'pair_cases.csv'],
    'match_heldout8': ['customers.csv', 'customer_entities.csv', 'customer_cases.csv', 'vendors.csv', 'vendors_truth.csv',
                       'materials.csv', 'material_families.csv', 'material_pairs.csv', 'pair_cases.csv'],
}


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    provenance = {
        'seed': 202612230801,
        'python': platform.python_version(),
        'tooling_sha256': {f.name: sha(f) for f in sorted(GENERATOR.parent.iterdir()) if f.is_file()},
        'generator_sha256': sha(GENERATOR),
        'vocab_locations_sha256': sha(ROOT / 'tools/text_fixtures/vocab/locations.csv'),
        'spent_inputs': {split: {'commit': commit, 'files': {f: sha(TEXT / split / f) for f in files}}
                         for split, (commit, files) in ((s, (SPLITS[s], f)) for s, f in INPUTS.items())},
        'outputs': {p.name: sha(p) for p in sorted(OUT.glob('*.csv'))},
        'head': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
    }
    (OUT / 'provenance.json').write_text(json.dumps(provenance, indent=1, sort_keys=True) + '\n')
    print(json.dumps({k: v for k, v in provenance.items() if k in ('generator_sha256', 'head')}))


if __name__ == '__main__':
    main()
