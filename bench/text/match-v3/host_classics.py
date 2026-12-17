"""Independent classical features from the current host, without matcher calls."""
import json,re,subprocess,tempfile
from pathlib import Path
from rules16 import normal
ROOT=Path(__file__).resolve().parents[3]
def classical_batch(pairs):
    pairs=list(pairs)
    names=[(' '.join(re.findall(r'\w+',normal(a))), ' '.join(re.findall(r'\w+',normal(b)))) for a,b in pairs]
    cross=set(names)
    for a,b in names:cross.update((x,y) for x in a.split() for y in b.split())
    if not cross:return []
    with tempfile.TemporaryDirectory(prefix='anofox-host-classics-') as tmp:
        path=Path(tmp)/'input.json';path.write_text(json.dumps([dict(a=a,b=b) for a,b in sorted(cross)]))
        run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',f"SELECT a,b,jaro_winkler_similarity(a,b) v FROM read_json_auto('{path}')"],cwd=ROOT,capture_output=True,text=True,check=True)
    values={(r['a'],r['b']):r['v'] for r in json.loads(run.stdout)}
    result=[]
    for a,b in names:
        x,y=a.split(),b.split()
        me=(sum(max(values[t,u] for u in y) for t in x)/len(x)+sum(max(values[t,u] for t in x) for u in y)/len(y))/2 if x and y else 0
        result.append({'JW':values[a,b],'ME':me})
    return result
