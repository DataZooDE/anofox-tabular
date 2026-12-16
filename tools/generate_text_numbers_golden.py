#!/usr/bin/env python3
"""Freeze numeric.py parity over development feeds only; never discover/evaluate heldouts.

Run: uv run --no-project python tools/generate_text_numbers_golden.py --spike ../anofox-tabular-text-spike
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--spike', type=Path, required=True)
parser.add_argument('--output', type=Path, default=Path('test/data/text_numbers/development.golden'))
args = parser.parse_args()
root = args.spike / 'spike/text/round4/r4b'
spec = importlib.util.spec_from_file_location('numeric', root / 'numeric.py')
numeric = importlib.util.module_from_spec(spec)
spec.loader.exec_module(numeric)

def quoted(s):
    # std::quoted: preserve UTF-8; escape quotes/backslashes. No multiline records.
    assert '\n' not in s and '\r' not in s
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'

sources = {}
lines = []
for split in ('dev-select', 'dev-confirm'):
    path = root / (split + '.json')
    sources[path.name] = hashlib.sha256(path.read_bytes()).hexdigest()
    records = json.loads(path.read_text())['feed']['records']
    for record in records:
        text = record['text']
        lines.append(' '.join(map(quoted, (split + ':' + record['record_id'], text,
                                           '|'.join(sorted(numeric.tokens(text)))))))
args.output.parent.mkdir(parents=True, exist_ok=True)
args.output.write_text('\n'.join(lines) + '\n')
sources['numeric.py'] = hashlib.sha256((root / 'numeric.py').read_bytes()).hexdigest()
args.output.with_suffix('.json').write_text(json.dumps({'records': len(lines), 'sha256': sources}, indent=2) + '\n')
print(f'Wrote {len(lines)} development records to {args.output}')
