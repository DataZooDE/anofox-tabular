"""Read-only source pinning; never reads implementations, scores or exam results."""
import csv,hashlib,io,json,re,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'tools/text_fixtures/sources/match_heldout7'
REV='44c24e0'
def blob(path):return subprocess.check_output(['git','show',REV+':'+path],cwd=ROOT)
manifest=[]
paths=subprocess.check_output(['git','ls-tree','-r','--name-only',REV,'tools/text_fixtures/sources/match_heldout6'],cwd=ROOT,text=True).splitlines()
# Previously frozen exclusions only; no evaluated output is accessed.
selected=[p for p in paths if Path(p).name.startswith('excluded_dev3_')]
selected += ['test/data/text/match_heldout6/'+p for p in ['exclusions.csv','seeds.csv','customer_entities.csv','material_families.csv','materials.csv']]
for src in selected:
 data=blob(src)
 name=Path(src).name if Path(src).name.startswith('excluded_dev3_') else 'excluded_heldout6_'+Path(src).name
 target=OUT/name;target.write_bytes(data)
 manifest.append(dict(source_commit=REV,source_path=src,local_path=str(target.relative_to(ROOT)),sha256=hashlib.sha256(data).hexdigest()))
surfaces=set();templates=set()
for file in ['person_pairs.csv','address_pairs.csv','vendor_pairs.csv','material_pairs.csv','company_pairs.csv']:
 src='test/data/text/match_heldout6/'+file;data=blob(src)
 manifest.append(dict(source_commit=REV,source_path=src,sha256=hashlib.sha256(data).hexdigest(),projection='surface and digits-masked pair hashes'))
 for row in csv.DictReader(io.StringIO(data.decode())):
  a,b=row['left_text'],row['right_text']
  for text in [a,b]:surfaces.add(hashlib.sha256(text.casefold().encode()).hexdigest())
  templates.add(hashlib.sha256((re.sub(r'\d+','#',a)+'\t'+re.sub(r'\d+','#',b)).encode()).hexdigest())
(OUT/'excluded_heldout6_surface_hashes.txt').write_text('\n'.join(sorted(surfaces))+'\n')
(OUT/'excluded_heldout6_template_hashes.txt').write_text('\n'.join(sorted(templates))+'\n')
(OUT/'exclusion_provenance.json').write_text(json.dumps(manifest,indent=2)+'\n')
assert all(p.stat().st_size<2000000 for p in OUT.iterdir() if p.is_file())
print('Pinned prior exclusions and surface/template hashes; no heldout7 exam rows generated.')
