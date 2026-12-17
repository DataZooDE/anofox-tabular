"""CLI regression: parity always scores main and supplementary pairs live."""
from pathlib import Path
import subprocess
import sys

script = Path(__file__).with_name('check_dev_parity.py')
result = subprocess.run([sys.executable, str(script), '--help'],
                        check=True, capture_output=True, text=True)
assert '--sql-cache' not in result.stdout, 'cached/live score mixing must not be offered'
