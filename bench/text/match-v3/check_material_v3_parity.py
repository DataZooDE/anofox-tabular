import json,subprocess,tempfile,time
from pathlib import Path
from material_v3_reference import material_batch,CACHE
HERE=Path(__file__).resolve().parent;ROOT=HERE.parents[2]
rows=json.loads((CACHE/'material-v3-input.json').read_text())
refs=material_batch((r['a'],r['b']) for r in rows)
with tempfile.TemporaryDirectory(prefix='material-v3-parity-') as tmp:
 p=Path(tmp)/'pairs.json';p.write_text(json.dumps([dict(i=i,a=r['a'],b=r['b']) for i,r in enumerate(rows)]))
 start=time.monotonic()
 run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',f"SET threads=8; SELECT i,text_match_score(a,b,kind := 'material_text') r FROM read_json_auto('{p}')"],cwd=ROOT,capture_output=True,text=True,check=True)
 actual={r['i']:r['r'] for r in json.loads(run.stdout)}
assert len(actual)==len(rows)
errors=[abs(actual[i]['score']-ref['score']) if actual[i]['score'] is not None else float('inf') for i,ref in enumerate(refs)]
report=dict(seconds=time.monotonic()-start,pairs=len(rows),populations={})
for src in ['v3','spent6','spent7']:
 ix=[i for i,r in enumerate(rows) if r['source']==src]
 report['populations'][src]=dict(pairs=len(ix),max_delta=max(errors[i] for i in ix),above_1e_3=sum(errors[i]>.001 for i in ix))
report['worst']=[dict(rows[i],reference=refs[i],sql=actual[i],delta=errors[i]) for i in sorted(range(len(rows)),key=lambda i:errors[i],reverse=True)[:20]]
(HERE/'material-v3-parity.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report['populations'],indent=2))
assert max(errors)<=.001
