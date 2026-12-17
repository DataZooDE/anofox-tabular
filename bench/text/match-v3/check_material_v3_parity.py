import json,subprocess,tempfile,time,hashlib,sys
from pathlib import Path
from material_v3_reference import material_batch,CACHE
from material_z_evidence import role_evidence
from numeric_reference import tokens
from rules16 import attributes, attribute_tokens, normal
import re
HERE=Path(__file__).resolve().parent;ROOT=HERE.parents[2]
rows=json.loads((CACHE/'material-v3-input.json').read_text())
refs=material_batch((r['a'],r['b']) for r in rows)
cache=HERE/'.cache/material-z-sql.json'
fingerprint=hashlib.sha256((ROOT/'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension').read_bytes()).hexdigest()
input_hash=hashlib.sha256(json.dumps(rows,sort_keys=True).encode()).hexdigest()
start=time.monotonic()
if '--reuse-sql' in sys.argv:
 saved=json.loads(cache.read_text())
 assert saved['binary_sha256']==fingerprint and saved['input_sha256']==input_hash
 actual={int(k):v for k,v in saved['actual'].items()}
else:
 with tempfile.TemporaryDirectory(prefix='material-v3-parity-') as tmp:
  p=Path(tmp)/'pairs.json';p.write_text(json.dumps([dict(i=i,a=r['a'],b=r['b']) for i,r in enumerate(rows)]))
  start=time.monotonic()
  run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',f"SET threads=8; SELECT i,text_match_score(a,b,kind := 'material_text') r FROM read_json_auto('{p}')"],cwd=ROOT,capture_output=True,text=True,check=True)
  actual={r['i']:r['r'] for r in json.loads(run.stdout)}
 cache.write_text(json.dumps(dict(binary_sha256=fingerprint,input_sha256=input_hash,actual=actual)))
assert len(actual)==len(rows)
errors=[abs(actual[i]['score']-ref['score']) if actual[i]['score'] is not None else float('inf') for i,ref in enumerate(refs)]
component_errors=[];evidence_errors=[];status_errors=[]
for i,(row,ref) in enumerate(zip(rows,refs)):
 na,nb=[tokens(re.sub(r'[ \t\r\n\v\f]+',' ',normal(t)))|attribute_tokens(attributes(t)) for t in (row['a'],row['b'])]
 expected=dict(numeric_jaccard=len(na&nb)/len(na|nb) if na|nb else 0.,numeric_present=float(bool(na|nb)),**ref['components'],cosine=ref['features']['C'],jaro_winkler=ref['features']['JW'],token_jaro_winkler=ref['features']['ME'],raw_equal=float(row['a']==row['b']),attribute_conflict=float(any(x!='material_code_conflict' for x in ref['evidence'])))
 assert set(actual[i]['components'])==set(expected), 'material component schema mismatch'
 component_errors.append({k:abs(actual[i]['components'][k]-v) for k,v in expected.items()})
 evidence=['attribute_conflict:'+x if x!='material_code_conflict' else x for x in ref['evidence']]+role_evidence(row['a'],row['b'])
 evidence_errors.append(sorted(actual[i]['evidence'])!=sorted(evidence))
 status_errors.append(actual[i]['status']!='ok')
 ref['checked_components']=expected;ref['checked_evidence']=evidence
report=dict(binary_sha256=fingerprint,input_sha256=input_hash,seconds=time.monotonic()-start,pairs=len(rows),populations={},component_scope='All material components, including legacy numeric diagnostics (frozen r4b numeric reference).',evidence_scope='Complete evidence list, including attribute vetoes, material code conflict and role byte offsets')
for src in ['v3','spent6','spent7']:
 ix=[i for i,r in enumerate(rows) if r['source']==src]
 report['populations'][src]=dict(pairs=len(ix),max_delta=max(errors[i] for i in ix),above_1e_3=sum(errors[i]>.001 for i in ix),max_component_delta=max(max(component_errors[i].values()) for i in ix),component_mismatches=sum(any(v>.001 for v in component_errors[i].values()) for i in ix),evidence_mismatches=sum(evidence_errors[i] for i in ix),status_mismatches=sum(status_errors[i] for i in ix))
report['component_or_evidence_failures']=[dict(index=i,id=rows[i].get('id'),components=component_errors[i],expected=refs[i],actual=actual[i]) for i in range(len(rows)) if evidence_errors[i] or any(v>.001 for v in component_errors[i].values())][:20]
report['worst']=[dict(rows[i],reference=refs[i],sql=actual[i],delta=errors[i]) for i in sorted(range(len(rows)),key=lambda i:errors[i],reverse=True)[:20]]
(HERE/'material-v3-parity.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report['populations'],indent=2))
assert max(errors)<=.001

assert not any(evidence_errors) and not any(status_errors)
assert all(all(v<=.001 for v in row.values()) for row in component_errors)
