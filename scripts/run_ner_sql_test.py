#!/usr/bin/env python3
"""Run one NER SQLLogicTest with an optional offline model source.

The override is injected after LOAD in the runner input, never into production
settings defaults or the checked-in SQL assertions. Run one fresh process per file.
"""
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / sys.argv[1]).read_text(encoding='utf-8')
base = os.environ.get('ANOFOX_TEST_NER_MODEL_BASE_URL')
if base:
    setup = "\n\nstatement ok\nSET anofox_ner_model_base_url = '" + base.replace("'", "''") + "';"
    source, count = re.subn(r'(?m)^LOAD anofox_tabular;?$', lambda m: m[0] + setup, source, count=1)
    if count != 1:
        raise SystemExit('NER test must LOAD anofox_tabular once before using the model')
env = dict(os.environ, DATAZOO_DISABLE_TELEMETRY='1')
env.pop('OPENVINO_AVAILABLE', None)
result = subprocess.run([str(ROOT / 'build/release/test/unittest'), '--test-dir', str(ROOT), '--stdin'],
                        input=source, text=True, env=env, cwd=ROOT)
raise SystemExit(result.returncode)
