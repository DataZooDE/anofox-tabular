"""Unittest entry point for the dedupe_dev checks (run with unittest discover)."""
import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).parent


class DedupeDevDataTests(unittest.TestCase):
    def test_generated_data_passes_all_checks(self):
        proc = subprocess.run([sys.executable, str(HERE / 'check.py')], capture_output=True, text=True)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn('OK ', proc.stdout)

    def test_damage_tests_detect_every_mutation(self):
        proc = subprocess.run([sys.executable, str(HERE / 'check.py'), '--damage-tests'], capture_output=True, text=True)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn('"checksum": true', proc.stdout)
        self.assertIn('"cross_partition": true', proc.stdout)


if __name__ == '__main__':
    unittest.main()
