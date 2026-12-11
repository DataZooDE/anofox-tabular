"""Run each held-out variant once, only after checking the frozen rule protocol.

The exclusive ledger is intentionally retained on failure. Never retry a failed
or partial run under the same protocol; report it to the owner instead.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
from datetime import datetime, timezone


def sha(path):
    with Path(path).open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def claim_run(repo, protocol_path, run_dir):
    protocol = json.loads(protocol_path.read_text())
    for name, digest in protocol['files'].items():
        if sha(repo / name) != digest:
            raise ValueError('Frozen protocol file changed: ' + name)
    for mode in ('f32', 'q8'):
        if (run_dir / ('heldout-' + mode + '.json')).exists():
            raise ValueError('Held-out predictions already exist; refuse another run')
    ledger = dict(protocol_sha256=sha(protocol_path),
                  protocol_markdown_sha256=sha(protocol_path.with_suffix('.md')),
                  started_utc=datetime.now(timezone.utc).isoformat(), runs=[])
    with (run_dir / 'heldout-run.json').open('x') as out:
        json.dump(ledger, out, sort_keys=True, indent=2)
        out.write('\n')
    return ledger


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--assets', type=Path, required=True)
    p.add_argument('--goldens', type=Path, required=True)
    p.add_argument('--run-dir', type=Path, required=True)
    a = p.parse_args()
    repo = Path(__file__).resolve().parents[3]
    protocol = repo / 'bench/text/rule-protocol.json'
    frozen = json.loads(protocol.read_text())
    if sha(a.assets / 'manifest.json') != frozen['model_manifest_sha256']:
        raise ValueError('Model manifest differs from validation; refuse held-out run')
    ledger = claim_run(repo, protocol, a.run_dir)
    ledger['goldens_sha256'] = sha(a.goldens)
    ledger['manifest_sha256'] = sha(a.assets / 'manifest.json')
    running = []
    for mode in ('f32', 'q8'):
        env = dict(os.environ, ANOFOX_TEXT_EXTRACT_FIXTURES=str(a.assets),
                   ANOFOX_TEXT_EXTRACT_GOLDENS=str(a.goldens),
                   ANOFOX_TEXT_EXTRACT_MODE=mode, ANOFOX_TEXT_EXTRACT_UNIT_PERIODS='1',
                   ANOFOX_TEXT_EXTRACT_OUTPUT=str(a.run_dir / ('heldout-' + mode + '.json')),
                   DATAZOO_DISABLE_TELEMETRY='1')
        log = (a.run_dir / ('heldout-' + mode + '.log')).open('w')
        process = subprocess.Popen([str(repo / 'build/release/test/unittest'), '[text-extract-evaluate]'],
                                   cwd=repo, env=env, stdout=log, stderr=subprocess.STDOUT)
        running.append((mode, process, log))
        ledger['runs'].append(dict(mode=mode, launches=1, status='started'))
    ledger_path = a.run_dir / 'heldout-run.json'
    ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
    for entry, (mode, process, log) in zip(ledger['runs'], running):
        entry['returncode'] = process.wait()
        log.close()
        entry['status'] = 'completed' if entry['returncode'] == 0 else 'failed'
        entry['log_sha256'] = sha(a.run_dir / ('heldout-' + mode + '.log'))
        if entry['returncode'] == 0:
            entry['predictions_sha256'] = sha(a.run_dir / ('heldout-' + mode + '.json'))
        ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
    ledger['finished_utc'] = datetime.now(timezone.utc).isoformat()
    ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
    if any(entry['returncode'] for entry in ledger['runs']):
        raise SystemExit('Held-out run failed; ledger retained, no retry')


if __name__ == '__main__':
    main()
