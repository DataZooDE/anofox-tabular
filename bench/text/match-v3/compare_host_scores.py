"""Compare final SQL scores from the two per-host parity runs."""
import argparse,hashlib,json,math
from pathlib import Path
HERE=Path(__file__).resolve().parent
p=argparse.ArgumentParser();p.add_argument('--other-root',type=Path,required=True);a=p.parse_args()
rows=[];hashes={}
for population,file in [('v3','host-v3-scores.json'),('spent6','host-spent6-scores.json')]:
 paths=[HERE/'.cache'/file,a.other_root/'bench/text/match-v3/.cache'/file]
 # Pair IDs are scoped to kind: v3 reuses D3P IDs across populations.
 lists=[json.loads(path.read_text()) for path in paths];maps=[{(r['kind'],r['id']):r for r in rr} for rr in lists]
 assert all(len(rr)==len(mm) for rr,mm in zip(lists,maps));assert maps[0].keys()==maps[1].keys()
 hashes[population]=[hashlib.sha256(path.read_bytes()).hexdigest() for path in paths]
 for key,left in maps[0].items():
  right=maps[1][key];assert left['kind']==right['kind'];assert left['score'] is not None and right['score'] is not None;assert math.isfinite(left['score']) and math.isfinite(right['score'])
  rows.append(dict(population=population+'-supplementary-vendor' if key[1].startswith('supplementary:') else population,id=key[1],kind=left['kind'],v2=left['score'],v15=right['score'],delta=abs(left['score']-right['score'])))
def summary(rr):
 return dict(pairs=len(rr),unequal=sum(r['delta']!=0 for r in rr),above_1e_6=sum(r['delta']>1e-6 for r in rr),above_1e_3=sum(r['delta']>.001 for r in rr),max_delta=max(r['delta'] for r in rr),mean_delta=sum(r['delta'] for r in rr)/len(rr))
r={'hosts':{'v2':'DuckDB 2.0.1','v15':'DuckDB 1.5.6'},'scope':'All v3 and spent6 scalar pairs, including 423 supplementary v3 vendor pairs; no eligibility exclusions. Means include unchanged pairs. Exact inequality includes floating-point noise.','by_kind':{k:summary([r for r in rows if r['kind']==k]) for k in sorted({r['kind'] for r in rows})},'by_population':{pop:{k:summary([r for r in rows if r['population']==pop and r['kind']==k]) for k in sorted({r['kind'] for r in rows if r['population']==pop})} for pop in sorted({r['population'] for r in rows})},'score_cache_sha256':hashes,'worst':sorted(rows,key=lambda r:r['delta'],reverse=True)[:20]}
(HERE/'host-score-differences.json').write_text(json.dumps(r,indent=2)+'\n')
lines=['# Host-dependent final-score differences','',r['scope'],'','| Kind | Pairs | Unequal | Δ > 1e-6 | Δ > .001 | Max Δ | Mean Δ |','|---|---:|---:|---:|---:|---:|---:|']
for k,v in r['by_kind'].items():lines.append(f"| {k} | {v['pairs']} | {v['unequal']} | {v['above_1e_6']} | {v['above_1e_3']} | {v['max_delta']:.10g} | {v['mean_delta']:.10g} |")
(HERE/'host-score-differences.md').write_text('\n'.join(lines)+'\n');print(json.dumps(r['by_kind'],indent=2))
