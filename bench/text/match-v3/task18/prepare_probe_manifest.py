"""Structural preparation only: no matcher, model, scoring or tuning."""
import csv,hashlib,json,re
from collections import Counter
from pathlib import Path
root=Path(__file__).parent
p=root/'probes.tsv'
rows=list(csv.DictReader(p.open(),delimiter='\t'))
assert len(rows)>=60 and len({r['id'] for r in rows})==len(rows)
assert all(r['label'] in ('0','1') and r['language'] in ('EN','DE') for r in rows)
assert Counter((r['language'],r['kind']) for r in rows)==Counter({(lang,kind):10 for lang in ('EN','DE') for kind in ('assembly_component','spare_finished','duplicate')})
assert all(r['a']!=r['b'] for r in rows)
assert len({tuple(sorted((r['a'],r['b']))) for r in rows})==len(rows)
# Translated families share one statistical cluster.
for r in rows:r['cluster']='f'+r['cluster'][1:]
with p.open('w') as f:
    w=csv.DictWriter(f,fieldnames=rows[0],delimiter='\t',lineterminator='\n');w.writeheader();w.writerows(rows)
prior=json.loads((Path.home()/'.cache/anofox-text-match-v3/task16/materials.json').read_text())
prior17=json.loads((root.parent/'probes17.json').read_text())
seen={r[k].casefold() for r in prior+prior17 for k in ('a','b')}
assert not any(r[k].casefold() in seen for r in rows for k in ('a','b'))
old_rule=(root.parent/'kind17.py').read_text().casefold()
corpus=' '.join(seen)+' '+old_rule
novel={r['id']:sorted({w for k in ('a','b') for w in re.findall(r'[^\W\d_]+',r[k].casefold()) if len(w)>=4 and w not in corpus}) for r in rows}
assert all(novel.values()),'Every pair must have novel lexical material, not only a new attribute'
manifest=dict(status='prepared; awaiting owner commit; no tuning or scoring authorised by this manifest',freeze_commit=None,
    workspace_base='5420e6e4a07362bce0b44af9ac5a929c8ce98f90',fixture_commit='61cf6de895ef1187776124b8196f14aee9affb82',
    sha256=hashlib.sha256(p.read_bytes()).hexdigest(),pairs=len(rows),positive=20,negative=40,
    language_pairs={'DE':30,'EN':30},clusters=10,cluster_rule='Translated concept families share f01..f10; six dependent pairs per family',
    novel_tokens_per_pair=novel,
    caveat='New authored surfaces and lexical material relative to task16 practice and task17 rules/probes; not all role markers are unseen, and no claim of novelty to pretrained Granite. Self-authored, not independently blind.')
(root/'probe-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
print(json.dumps({k:v for k,v in manifest.items() if k!='novel_tokens_per_pair'},indent=2))
