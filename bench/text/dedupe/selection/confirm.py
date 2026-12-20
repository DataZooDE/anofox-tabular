# /// script
# requires-python = ">=3.11"
# ///
"""One confirmation of a chosen configuration on the confirm partition.

No grid, no tuning: evaluate the single (threshold, block_k) on every confirm
execution unit and report pass or fail against the section 9 floors.
"""
import hashlib
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(Path(__file__).parent))
import sweep  # noqa: E402


def main():
    threshold, k = float(sys.argv[1]), int(sys.argv[2])
    points = sweep.grid_points('confirm', ks=(k,), thresholds=[threshold])
    point = points[0]
    best = dict(block_k=k, threshold=threshold)
    result = dict(partition='confirm', floors=sweep.FLOORS, configuration=sweep.json_point(point),
                  passes_floors=sweep.passes(point), metric=sweep.__doc__.strip().splitlines()[0],
                  metric_implementation_sha256=hashlib.sha256((ROOT / 'bench/text/dedupe/reference.py').read_bytes()).hexdigest(),
                  slices=sweep.report_slices('confirm', best))
    out = ROOT / 'bench/text/dedupe/selection' / 'confirm_grid.json'
    out.write_text(json.dumps(result, indent=1, sort_keys=True) + '\n')
    print(json.dumps({k: result[k] for k in ('configuration', 'passes_floors')}, indent=1))


if __name__ == '__main__':
    main()
