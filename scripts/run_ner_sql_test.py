#!/usr/bin/env python3
"""Run one NER SQLLogicTest with an optional offline model source.

The override is injected after LOAD in a temporary test, never into production
settings defaults or the checked-in SQL assertions. Run one fresh process per file.
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--offline', action='store_true', help='Run with empty HOME/USERPROFILE and ANOFOX_TEST_NER_OFFLINE=1')
parser.add_argument('test')
args = parser.parse_args()
print(f'Running {args.test}' + (' (empty HOME/USERPROFILE)' if args.offline else ''), flush=True)
source = (ROOT / args.test).read_text(encoding='utf-8')
base = os.environ.get('ANOFOX_TEST_NER_MODEL_BASE_URL')
env = dict(os.environ, DATAZOO_DISABLE_TELEMETRY='1')
env.pop('OPENVINO_AVAILABLE', None)
env.pop('AI_AGENT', None)
suffix = '.exe' if os.name == 'nt' else ''
if not base and re.search(r'^require-env ANOFOX_TEST_NER_MODEL_BASE_URL$', source, re.MULTILINE):
    # Some tests interpolate the base URL in SQL. Use the compiled default,
    # including its revision, instead of requiring a mirror or duplicating it.
    extension = (ROOT / 'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension').as_posix().replace("'", "''")
    base = subprocess.check_output(
        [str(ROOT / f'build/release/duckdb{suffix}'), '-unsigned', '-noheader', '-list', '-c',
         f"LOAD '{extension}'; SELECT current_setting('anofox_ner_model_base_url');"],
        text=True, encoding='utf-8', env=env, cwd=ROOT,
    ).strip()
    if not base:
        # Empty setting selects the generated registry's pinned model family.
        revision = json.loads((ROOT / 'tools/export_ner/manifest.json').read_text())['hf_revision']
        base = f'https://huggingface.co/datazoo/anofox-ner-models/resolve/{revision}/'
if base:
    env['ANOFOX_TEST_NER_MODEL_BASE_URL'] = base
    setup = "\n\nstatement ok\nSET anofox_tab_text_model_base_url = '" + base.replace("'", "''") + "';"
    source, count = re.subn(r'(?m)^LOAD anofox_tabular;?$', lambda m: m[0] + setup, source, count=1)
    if count != 1:
        raise SystemExit('NER test must LOAD anofox_tabular once before using the model')
binary = ROOT / f'build/release/test/unittest{suffix}'
command = [str(binary), '--test-dir', str(ROOT)]
# DuckDB 2.0 replaces HOME/USERPROFILE by default; 1.5 preserves them and
# rejects --keep-home. Probe the CLI feature instead of guessing its version.
probe = subprocess.run([*command, '--keep-home', '--help'], text=True, encoding='utf-8',
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, cwd=ROOT)
if probe.returncode == 0:
    command.append('--keep-home')
elif 'Unrecognised token: --keep-home' not in probe.stdout:
    raise SystemExit(f'Cannot inspect unittest options: {probe.stdout}')
# 1.5 has no --stdin. Both runners discover .test files under test/, so use
# a unique temporary directory and clean it even on a failed assertion.
with tempfile.TemporaryDirectory(prefix='anofox-ner-offline-') as empty_home, \
        tempfile.TemporaryDirectory(prefix='ner-ci-', dir=ROOT / 'test/sql') as test_dir:
    if args.offline:
        env.update(HOME=empty_home, USERPROFILE=empty_home, ANOFOX_TEST_NER_OFFLINE='1')
    test_path = Path(test_dir) / 'run.test'
    test_path.write_text(source, encoding='utf-8', newline='\n')
    result = subprocess.run([*command, test_path.relative_to(ROOT).as_posix()],
                            text=True, encoding='utf-8', errors='replace',
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, cwd=ROOT)
print(result.stdout, end='')
if re.search(r'(require anofox_tabular|total skipped [1-9]|[1-9][0-9]* skipped|No tests ran|No test cases matched)', result.stdout):
    raise SystemExit('NER test was skipped; check extension loading and test guards')
raise SystemExit(result.returncode)
