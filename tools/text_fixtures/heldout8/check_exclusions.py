"""Validate pinned input bytes; this does not certify a generated population."""
import hashlib,json,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
S=ROOT/'tools/text_fixtures/sources/match_heldout8'
def check():
 for r in json.loads((S/'exclusion_provenance.json').read_text()):
  raw=subprocess.check_output(['git','show',r['source_commit']+':'+r['source_path']],cwd=ROOT)
  assert hashlib.sha256(raw).hexdigest()==r['sha256']
  if 'local_path' in r:assert (ROOT/r['local_path']).read_bytes()==raw,r['local_path']
 assert all(p.stat().st_size<2000000 for p in S.iterdir() if p.is_file())
check()
if '--damage-tests' in sys.argv:
 p=S/'excluded_heldout7_exclusions.csv';original=p.read_bytes()
 try:
  p.write_bytes(original+b'corrupted\n')
  try:check()
  except AssertionError:pass
  else:raise AssertionError('damaged exclusion passed')
 finally:p.write_bytes(original)
 check()
print('PASS: exclusion provenance, byte integrity, size bound; population checks pending')
