"""Independent W reference: frozen Granite cosine + host JW token primitives."""
import importlib.util,json,subprocess,sys,tempfile
from pathlib import Path
from rules16 import company_score
ROOT=Path(__file__).resolve().parents[3]
def company_batch(pairs):
    pairs=list(pairs)
    if not pairs:return []
    spec=importlib.util.spec_from_file_location('_company_batch_legal',ROOT/'tools/export_text/granite/scoring_rules.py')
    resource=importlib.util.module_from_spec(spec);sys.modules[spec.name]=resource;spec.loader.exec_module(resource)
    forms=resource.LEGAL_TOKENS|resource.LEGAL_ABBREVIATIONS
    cross=set()
    for a,b,c in pairs:
        left=[t for t in resource.legal_name_tokens(a) if t not in forms]
        right=[t for t in resource.legal_name_tokens(b) if t not in forms]
        cross.update((x,y) for x in left for y in right)
    jw={}
    if cross:
        with tempfile.TemporaryDirectory(prefix='anofox-company-reference-') as tmp:
            path=Path(tmp)/'tokens.json';path.write_text(json.dumps([dict(a=a,b=b) for a,b in sorted(cross)]))
            run=subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',f"SELECT a,b,jaro_winkler_similarity(a,b) v FROM read_json_auto('{path}')"],cwd=ROOT,capture_output=True,text=True,check=True)
            jw={(r['a'],r['b']):r['v'] for r in json.loads(run.stdout)}
    return [company_score(a,b,c,lambda x,y:jw[x,y]) for a,b,c in pairs]
