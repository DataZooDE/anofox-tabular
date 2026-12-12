"""Exercise both DuckDB runner CLIs without needing a built extension."""
import os
from pathlib import Path
import runpy
import subprocess
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]


@pytest.mark.parametrize("keep_home", [False, True])
@pytest.mark.parametrize("offline", [False, True])
def test_runner_preserves_cache_or_isolates_home(monkeypatch, keep_home, offline):
    monkeypatch.delenv("ANOFOX_TEST_NER_MODEL_BASE_URL", raising=False)
    monkeypatch.delenv("ANOFOX_TEST_NER_OFFLINE", raising=False)
    test = 'test/sql/anofox_pii_ner_offline.test' if offline else 'test/sql/anofox_ner_batch_used.test'
    monkeypatch.setattr(sys, 'argv', ['run_ner_sql_test.py', *(['--offline'] if offline else []), test])
    compiled_default = 'https://huggingface.co/datazoo/anofox-ner-models/resolve/test-revision/'
    monkeypatch.setattr(subprocess, 'check_output', lambda *a, **k: compiled_default + '\n')
    paths = []

    def fake_run(command, **kwargs):
        if '--help' in command:
            return subprocess.CompletedProcess(command, 0 if keep_home else 255,
                                               '' if keep_home else 'Unrecognised token: --keep-home')
        assert '--stdin' not in command
        assert ('--keep-home' in command) == keep_home
        path = ROOT / command[-1]
        paths.append(path)
        source = path.read_text(encoding='utf-8')
        assert path.is_file() and path.suffix == '.test'
        env = kwargs['env']
        if offline:
            assert env['HOME'] == env['USERPROFILE']
            assert env['ANOFOX_TEST_NER_OFFLINE'] == '1'
            assert list(Path(env['HOME']).iterdir()) == []
        else:
            assert env.get('HOME') == os.environ.get('HOME')
            assert env['ANOFOX_TEST_NER_MODEL_BASE_URL'] == compiled_default
            assert f"SET anofox_tab_text_model_base_url = '{compiled_default}';" in source
        return subprocess.CompletedProcess(command, 0, 'All tests passed (1 assertion in 1 test case)')

    monkeypatch.setattr(subprocess, 'run', fake_run)
    with pytest.raises(SystemExit) as exc:
        runpy.run_path(str(ROOT / 'scripts/run_ner_sql_test.py'), run_name='__main__')
    assert exc.value.code == 0
    assert len(paths) == 1 and not paths[0].exists()


@pytest.mark.parametrize('output', [
    'All tests were skipped (total skipped 1)',
    'require anofox_tabular: 1',
    'No test cases matched',
])
def test_skips_fail_even_when_unittest_returns_zero(monkeypatch, output):
    monkeypatch.delenv('ANOFOX_TEST_NER_MODEL_BASE_URL', raising=False)
    monkeypatch.setattr(sys, 'argv', ['run_ner_sql_test.py', 'test/sql/anofox_pii_ner.test'])
    monkeypatch.setattr(subprocess, 'run', lambda command, **kwargs:
                        subprocess.CompletedProcess(command, 0, '' if '--help' in command else output))
    with pytest.raises(SystemExit, match='NER test was skipped'):
        runpy.run_path(str(ROOT / 'scripts/run_ner_sql_test.py'), run_name='__main__')
