"""Model-free contract tests for dedupe invariance runner and cache_hits tracing."""
import os
from pathlib import Path
import re
import subprocess
import sys
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE))
import check_invariance


class InvarianceContractTests(unittest.TestCase):
    def test_dedupe_trace_emits_cache_hits(self):
        sql = """
SET anofox_tab_trace_level='info';
CREATE TEMP TABLE d AS SELECT i::INTEGER id, 'same' a, 'same' b FROM range(2) t(i);
SELECT count(*) FROM text_dedupe_clusters('d','id',['a','b'],
    kinds := MAP {'a':'identifier','b':'identifier'}, threshold := .6);
"""
        result = subprocess.run(
            [str(ROOT / 'scripts/duckdb-dev.sh'), '-c', sql],
            cwd=ROOT,
            env={**os.environ, 'DATAZOO_DISABLE_TELEMETRY': '1'},
            capture_output=True,
            text=True,
            check=True,
            timeout=60,
        )
        matches = re.findall(r'cache_hits=(\d+)', result.stderr)
        self.assertEqual(matches, ['0'], f'expected cache_hits=0 in trace stderr, got: {result.stderr}')

    def test_invariance_runner_exercises_cache_hits_and_report_metadata(self):
        ample = getattr(check_invariance, 'AMPLE_CACHE', None)
        self.assertIsNotNone(ample, 'check_invariance must define AMPLE_CACHE above unique request count')
        self.assertGreaterEqual(ample, 25000, 'AMPLE_CACHE must exceed the fixture unique request count')
        self.assertLessEqual(ample, 32768, 'AMPLE_CACHE must fit within the 128 MiB cache cap (32768 * 4 KiB)')
        self.assertTrue(
            hasattr(check_invariance, 'run_truncate_false_hit'),
            'check_invariance must include a truncate=false cache-hit check',
        )
        build_report = getattr(check_invariance, 'build_report', None)
        self.assertIsNotNone(build_report, 'check_invariance must expose build_report')
        report = build_report(
            records=[{'threads': 8, 'cache': ample, 'reverse': False, 'evictions': [0, 0], 'cache_hits': [10, 10], 'distinct_vectors': 5001}],
            baseline=(b'{}', [('0', 'a' * 64)]),
            fingerprint='f' * 64,
            extension_sha256='e' * 64,
            head='h' * 40,
            truncate_false_sha256='t' * 64,
        )
        for key in ('fingerprint', 'extension_sha256', 'head', 'output_sha256', 'raw_vector_sha256', 'truncate_false_sha256'):
            self.assertIn(key, report)


if __name__ == '__main__':
    unittest.main()
