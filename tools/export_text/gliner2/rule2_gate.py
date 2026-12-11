"""Prepared rule2 inference runner. Invoke only after the owner authorizes a fresh split.

No default split; legacy heldout and validation are rejected. The once-only ledger
lives beside the frozen protocol, so changing output directories cannot retry it.
"""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import re
import subprocess
from rule_gate import sha


def validate_split(split):
    if not re.fullmatch(r'[a-z][a-z0-9_]*', split) or split in ('validation', 'heldout'):
        raise ValueError('Require an explicitly authorized fresh split name; legacy heldout is forbidden')


def validate_inputs(notes_path, goldens_path, split):
    validate_split(split)
    rows = [json.loads(line) for line in notes_path.read_text().splitlines()]
    selected = [r for r in rows if r['split'] == split]
    notes = {r['record_id']: r for r in selected}
    golden = json.loads(goldens_path.read_text())
    records = golden['records']
    if not notes or len(notes) != len(selected):
        raise ValueError('Fresh split is empty or contains duplicate IDs')
    if golden.get('split') != split or golden['fixture_sha256'] != sha(notes_path):
        raise ValueError('Golden split tag or source hash differs from requested data')
    if len(records) != len(notes) or {r['record_id'] for r in records} != notes.keys():
        raise ValueError('Goldens must contain exactly the requested split IDs')
    if any(r['text'] != notes[r['record_id']]['text'] for r in records):
        raise ValueError('Golden text differs from requested notes')


def claim_run(repo, protocol_path, run_dir, split):
    validate_split(split)
    protocol = json.loads(protocol_path.read_text())
    for name, digest in protocol['files'].items():
        if sha(repo / name) != digest:
            raise ValueError('Frozen rule2 file changed: ' + name)
    for mode in ('f32', 'q8'):
        if (run_dir / f'{split}-{mode}.json').exists():
            raise ValueError('Split predictions already exist; refuse another run')
    ledger_path = protocol_path.parent / f'rule2-{split}-run.json'
    ledger = dict(split=split, rule_sha256=protocol['rule_sha256'],
                  protocol_sha256=sha(protocol_path),
                  protocol_markdown_sha256=sha(protocol_path.with_suffix('.md')),
                  started_utc=datetime.now(timezone.utc).isoformat(), runs=[])
    with ledger_path.open('x') as out:
        json.dump(ledger, out, sort_keys=True, indent=2)
        out.write('\n')
    return ledger_path, ledger


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--split', required=True)
    p.add_argument('--notes', type=Path, required=True)
    p.add_argument('--assets', type=Path, required=True)
    p.add_argument('--goldens', type=Path, required=True)
    p.add_argument('--run-dir', type=Path, required=True)
    a = p.parse_args()
    validate_split(a.split)
    repo = Path(__file__).resolve().parents[3]
    protocol = repo / 'bench/text/rule2-protocol.json'
    frozen = json.loads(protocol.read_text())
    if sha(a.assets / 'manifest.json') != frozen['model_manifest_sha256']:
        raise ValueError('Model manifest differs from validation')
    validate_inputs(a.notes, a.goldens, a.split)
    a.run_dir.mkdir(parents=True, exist_ok=True)
    ledger_path, ledger = claim_run(repo, protocol, a.run_dir, a.split)
    ledger.update(goldens_sha256=sha(a.goldens), notes_sha256=sha(a.notes),
                  manifest_sha256=sha(a.assets / 'manifest.json'))
    running = []
    for mode in ('f32', 'q8'):
        env = dict(os.environ, ANOFOX_TEXT_EXTRACT_FIXTURES=str(a.assets.resolve()),
                   ANOFOX_TEXT_EXTRACT_GOLDENS=str(a.goldens.resolve()),
                   ANOFOX_TEXT_EXTRACT_MODE=mode, ANOFOX_TEXT_EXTRACT_UNIT_PERIODS='1',
                   ANOFOX_TEXT_EXTRACT_OUTPUT=str((a.run_dir / f'{a.split}-{mode}.json').resolve()),
                   DATAZOO_DISABLE_TELEMETRY='1')
        log = (a.run_dir / f'{a.split}-{mode}.log').open('w')
        process = subprocess.Popen([str(repo / 'build/release/test/unittest'), '[text-extract-evaluate]'],
                                   cwd=repo, env=env, stdout=log, stderr=subprocess.STDOUT)
        running.append((mode, process, log))
        ledger['runs'].append(dict(mode=mode, launches=1, status='started'))
        ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
    for entry, (mode, process, log) in zip(ledger['runs'], running):
        entry['returncode'] = process.wait()
        log.close()
        entry['status'] = 'completed' if entry['returncode'] == 0 else 'failed'
        entry['log_sha256'] = sha(a.run_dir / f'{a.split}-{mode}.log')
        if entry['returncode'] == 0:
            entry['predictions_sha256'] = sha(a.run_dir / f'{a.split}-{mode}.json')
        ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
    ledger['finished_utc'] = datetime.now(timezone.utc).isoformat()
    ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
    if any(entry['returncode'] for entry in ledger['runs']):
        raise SystemExit('Run failed; ledger retained, no retry')


if __name__ == '__main__':
    main()
