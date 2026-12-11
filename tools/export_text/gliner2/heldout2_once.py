"""One authorized heldout2 inference pass with observation-only raw capture.

The original rule2 protocol remains unchanged. The run ledger explicitly records
the raw-output instrumentation required by the owner's new paired-metrics request.
"""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import subprocess
from rule_gate import sha
from rule2_gate import validate_inputs

PINS = {
    'order_notes_heldout2.jsonl': '507788114bba004bd9110de8363fbbbd8e4b2a5e3494a4d9b11fa68e1b2866e1',
    'order_notes_heldout2_windows.jsonl': '965fe717b0e6e3854816500e3e29ce27b9d2f15156a995164d697659849fd724',
}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ('notes', 'windows', 'assets', 'run-dir'):
        p.add_argument('--' + arg, type=Path, required=True)
    a = p.parse_args()
    repo = Path(__file__).resolve().parents[3]
    ledger_path = repo / 'bench/text/rule2-run.json'
    ledger = json.loads(ledger_path.read_text())
    protocol = json.loads((repo / 'bench/text/rule2-protocol.json').read_text())
    for path in (a.notes, a.windows):
        if sha(path) != PINS[path.name]:
            raise ValueError('Frozen fixture hash mismatch: ' + path.name)
    if ledger['status'] != 'oracle_completed' or len(ledger['runs']) != 1:
        raise ValueError('Oracle must have completed once; no model retry permitted')
    if ledger['runs'][0]['returncode'] != 0:
        raise ValueError('Oracle failed; do not retry')
    amended = ledger['instrumentation']['instrumented_sha256']
    for name, digest in protocol['files'].items():
        if sha(repo / name) != amended.get(name, digest):
            raise ValueError('Frozen or instrumented file changed: ' + name)
    manifest_path = a.assets / 'manifest.json'
    if sha(manifest_path) != protocol['model_manifest_sha256']:
        raise ValueError('Frozen model manifest changed')
    manifest = json.loads(manifest_path.read_text())
    for name, entry in manifest['files'].items():
        if sha(a.assets / name) != entry['sha256']:
            raise ValueError('Model artifact hash mismatch: ' + name)
    goldens = a.run_dir / 'oracle/goldens.json'
    validate_inputs(a.notes, goldens, 'heldout2')
    for mode in ('f32', 'q8'):
        if (a.run_dir / f'heldout2-{mode}.json').exists():
            raise ValueError('Predictions already exist; refuse another run')
    claim = repo / 'bench/text/rule2-heldout2-run.json'
    with claim.open('x') as out:
        json.dump(dict(split='heldout2', ledger='rule2-run.json',
                       protocol_sha256=sha(repo / 'bench/text/rule2-protocol.json'),
                       fixtures=PINS, claimed_utc=datetime.now(timezone.utc).isoformat()), out, indent=2)
        out.write('\n')
    ledger.update(status='ggml_running', model_artifacts_verified=True,
                  goldens_sha256=sha(goldens), capture_runner_sha256=sha(__file__))
    jobs = []
    for mode in ('f32', 'q8'):
        env = dict(os.environ, ANOFOX_TEXT_EXTRACT_FIXTURES=str(a.assets.resolve()),
                   ANOFOX_TEXT_EXTRACT_GOLDENS=str(goldens.resolve()),
                   ANOFOX_TEXT_EXTRACT_MODE=mode, ANOFOX_TEXT_EXTRACT_UNIT_PERIODS='1',
                   ANOFOX_TEXT_EXTRACT_OUTPUT=str((a.run_dir / f'heldout2-{mode}.json').resolve()),
                   DATAZOO_DISABLE_TELEMETRY='1')
        entry = dict(backend='ggml-' + mode, launches=1, status='started',
                     started_utc=datetime.now(timezone.utc).isoformat())
        ledger['runs'].append(entry)
        ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
        log = (a.run_dir / f'heldout2-{mode}.log').open('w')
        process = subprocess.Popen([str(repo / 'build/release/test/unittest'), '[text-extract-evaluate]'],
                                   cwd=repo, env=env, stdout=log, stderr=subprocess.STDOUT)
        jobs.append((mode, entry, process, log))
    for mode, entry, process, log in jobs:
        entry['returncode'] = process.wait()
        log.close()
        entry['status'] = 'completed' if entry['returncode'] == 0 else 'failed'
        entry['log_sha256'] = sha(a.run_dir / f'heldout2-{mode}.log')
        if entry['returncode'] == 0:
            entry['rule_on_sha256'] = sha(a.run_dir / f'heldout2-{mode}.json')
            entry['rule_off_sha256'] = sha(a.run_dir / f'heldout2-{mode}.json.raw.json')
        ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
    ledger['status'] = 'inference_completed' if all(r['returncode'] == 0 for r in ledger['runs']) else 'inference_failed'
    ledger['inference_finished_utc'] = datetime.now(timezone.utc).isoformat()
    ledger_path.write_text(json.dumps(ledger, sort_keys=True, indent=2) + '\n')
    if ledger['status'] == 'inference_failed':
        raise SystemExit('Inference failed; ledger retained, no retry')


if __name__ == '__main__':
    main()
