"""Run two complete offline regenerations and compare every generated CSV byte."""
import hashlib,json,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3];D=ROOT/'test/data/text/match_heldout8'
def run():
 subprocess.run(['bash','tools/text_fixtures/heldout8/regenerate.sh'],cwd=ROOT,check=True)
 return {p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(D.glob('*.csv'))}
a=run();b=run();assert a==b
subprocess.run(['uv','run','--script','tools/text_fixtures/heldout8/check.py','--damage-tests'],cwd=ROOT,check=True)
(D/'validation.json').write_text(json.dumps({'full_regenerations':2,'byte_identical':True,'generated_csv_sha256':b,'damage_tests':'passed'},indent=2)+'\n')
