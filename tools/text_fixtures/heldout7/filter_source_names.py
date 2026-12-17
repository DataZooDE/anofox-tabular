"""Deterministic name exclusion projection of the public, unscored snapshot."""
import hashlib,json
from pathlib import Path
S=Path(__file__).resolve().parents[1]/'sources/match_heldout7'
prior=set((S/'excluded_prior_gleif_name_hashes.txt').read_text().splitlines())
manifest=json.loads((S/'gleif_acquisition.json').read_text())
for entry in manifest:
 p=S/entry['snapshot'];raw=p.read_bytes();rs=[json.loads(line) for line in raw.splitlines()]
 keep=[r for r in rs if not any(hashlib.sha256(n.casefold().encode()).hexdigest() in prior for n in [r['legal_name']]+[a['name'] for a in r['other_names']])]
 entry.setdefault('pre_name_exclusion_sha256',hashlib.sha256(raw).hexdigest());entry.setdefault('pre_name_exclusion_rows',len(rs))
 p.write_text(''.join(json.dumps(r,ensure_ascii=False,sort_keys=True)+'\n' for r in keep))
 entry['snapshot_sha256']=hashlib.sha256(p.read_bytes()).hexdigest();entry['rows']=len(keep)
 entry['name_exclusion_sha256']=hashlib.sha256((S/'excluded_prior_gleif_name_hashes.txt').read_bytes()).hexdigest()
(S/'gleif_acquisition.json').write_text(json.dumps(manifest,indent=2)+'\n')
print('Reserved candidates after full source-name exclusion:',sum(e['rows'] for e in manifest))
