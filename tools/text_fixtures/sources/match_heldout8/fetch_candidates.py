"""Explicit online acquisition only; no scoring. Freeze public CC0 source rows."""
import csv,datetime,hashlib,json,urllib.request
from pathlib import Path
ROOT=Path(__file__).resolve().parents[4]
OUT=Path(__file__).resolve().parent
excluded={r['entity_id'] for r in csv.DictReader((OUT/'excluded_dev3_exclusions.csv').open()) if r['entity_domain']=='gleif'}
for p in (ROOT/'tools/text_fixtures/sources').glob('gleif_de*.jsonl'):
    excluded.update(json.loads(line)['lei'] for line in p.read_text().splitlines())
excluded.update(r['entity_id'] for r in csv.DictReader((OUT/'excluded_heldout6_exclusions.csv').open()) if r['entity_domain']=='gleif')
excluded.update(r['entity_id'] for r in csv.DictReader((OUT/'excluded_heldout7_exclusions.csv').open()) if r['entity_domain']=='gleif')
seen=set(); provenance=[]
for page in range(41,51):
    url='https://api.gleif.org/api/v1/lei-records?filter%5Bentity.legalAddress.country%5D=GB&filter%5Bentity.otherNames%5D=Limited&page%5Bsize%5D=200&page%5Bnumber%5D='+str(page)+'&sort=lei'
    with urllib.request.urlopen(url,timeout=60) as response: raw=response.read()
    body=json.loads(raw); rows=[]
    for ordinal,item in enumerate(body['data'],1):
        a=item['attributes']; lei=a['lei']; e=a['entity']
        if lei in excluded or lei in seen or e['category']!='GENERAL':continue
        seen.add(lei)
        rows.append(dict(lei=lei,legal_name=e['legalName']['name'],other_names=e['otherNames'],country=e['legalAddress']['country'],language=e['legalName'].get('language') or 'und',source_page=page,source_row=ordinal))
    target=OUT/f'gleif_candidates_{page}.jsonl'
    target.write_text(''.join(json.dumps(r,ensure_ascii=False,sort_keys=True)+'\n' for r in rows))
    assert target.stat().st_size<=2000000
    provenance.append(dict(url=url,retrieved_at=datetime.datetime.now(datetime.timezone.utc).isoformat(),raw_sha256=hashlib.sha256(raw).hexdigest(),snapshot=target.name,snapshot_sha256=hashlib.sha256(target.read_bytes()).hexdigest(),golden_copy=body['meta']['goldenCopy'],rows=len(rows),license='CC0-1.0'))
    (OUT/'gleif_acquisition.json').write_text(json.dumps(provenance,indent=2)+'\n')
    print('Acquired page',page,'new entities',len(rows),flush=True)
