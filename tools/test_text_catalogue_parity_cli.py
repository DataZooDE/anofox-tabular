"""uv run --with numpy tools/test_text_catalogue_parity_cli.py"""
import os
import unittest
from pathlib import Path
from unittest.mock import patch
from types import SimpleNamespace
import check_text_catalogue_parity as parity

class CliTests(unittest.TestCase):
    def test_both_cli_lines_and_isolated_home_provisioning(self):
        with patch.dict(os.environ, {'AI_AGENT': '1'}), patch.object(parity.subprocess, 'run', return_value=SimpleNamespace(returncode=0,stdout='[{"ok":true}]',stderr='')) as run:
            self.assertEqual(parity.run_sql(Path('duckdb'), Path('ext'), 'SELECT true AS ok;', 4), [{'ok':True}])
            args, kw = run.call_args
            self.assertNotIn('-no-agent', args[0])
            self.assertNotIn('AI_AGENT', kw['env'])

    def test_local_provision_precedes_external_access_disable(self):
        with patch.object(parity.subprocess, 'run', return_value=SimpleNamespace(returncode=0,stdout='[]',stderr='')) as run:
            parity.run_sql(Path('duckdb'), Path('ext'), 'SELECT 1;', 1, model_mirror=Path('/tmp/model-mirror'))
            sql = run.call_args.kwargs['input']
            self.assertIn("file:///tmp/model-mirror/", sql)
            self.assertIn("SELECT * FROM text_download_model(", sql)
            self.assertLess(sql.index('text_download_model('), sql.index('SET enable_external_access=false'))
            self.assertNotIn('https://', sql)

if __name__ == '__main__':
    unittest.main()
