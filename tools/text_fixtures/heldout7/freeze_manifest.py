import csv,hashlib,json
from pathlib import Path
D=Path('test/data/text/match_heldout7');S=Path('tools/text_fixtures/sources/match_heldout7')
# Full-source and exclusion hashes are frozen separately from mutable online URLs.
files=sorted(p for root in [D,S,Path('tools/text_fixtures/heldout7')] for p in root.rglob('*') if p.is_file() and p.name not in ['SHA256SUMS','generation_manifest.json'] and '__pycache__' not in str(p))
files+=list(Path('tools/text_fixtures/vocab').glob('*.csv'))+[Path('tools/text_fixtures/vocabulary.sql')]
assert all(p.stat().st_size<2000000 for p in files)
manifest={'split':'heldout7','base_data_commit':'44c24e0','frozen_spec_commit':'f430c1b476f928bf223a5e9ee03290a953703875','seeds':['202612210801','202612210802'],'seal_aliases_sha256':hashlib.sha256((S/'seal_aliases.csv').read_bytes()).hexdigest(),'sources_and_artifacts':[{'path':str(p),'sha256':hashlib.sha256(p.read_bytes()).hexdigest()} for p in sorted(set(files))]}
(S/'generation_manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
files.append(S/'generation_manifest.json')
(D/'SHA256SUMS').write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+str(p)+'\n' for p in sorted(set(files))))
print('Frozen',len(set(files)),'files; largest',max((p.stat().st_size,str(p)) for p in files))
