"""Compare full outputs and hashes of raw prepared vector bytes across schedules."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[3]
ROWS = 5001
FIELDS = [f'f{i}' for i in range(8)]


def run(threads, cache, reverse):
    fields = ','.join(f"CASE WHEN i IN (0,4096) THEN 'industrial blue valve specification part {i}' ELSE 'financial quarterly report income section {i}' END {name}" for i,name in enumerate(FIELDS))
    columns = '[' + ','.join(f"'{name}'" for name in FIELDS) + ']'
    kinds = 'MAP {' + ','.join(f"'{name}':'free_text'" for name in FIELDS) + '}'
    setup = f"""
SET threads={threads}; SET anofox_tab_trace_level='trace';
SET anofox_tab_text_auto_download=false; SET anofox_tab_text_cache_size={cache};
CREATE TEMP TABLE d AS SELECT i::INTEGER id,CASE WHEN i<4097 THEN 0 WHEN i<4549 THEN 1 ELSE 2 END block,{fields}
FROM range({ROWS}) t(i) ORDER BY i {'DESC' if reverse else 'ASC'};
"""
    call = f"text_dedupe_clusters('d','id',{columns},kinds := {kinds},block_by := ['block'],threshold := .6,block_k := 2,output := '{{mode}}')"
    setup += "CREATE TEMP TABLE pairs AS SELECT * FROM " + call.replace('{mode}','pairs') + ';\n'
    setup += "CREATE TEMP TABLE clusters AS SELECT * FROM " + call.replace('{mode}','clusters') + ';\n'
    setup += 'SELECT (SELECT list(p ORDER BY a,b) FROM pairs p) pairs,(SELECT list(c ORDER BY id) FROM clusters c) clusters;'
    result = subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',setup],cwd=ROOT,
        env={**os.environ,'DATAZOO_DISABLE_TELEMETRY':'1'},capture_output=True,text=True,check=True,timeout=1800)
    vectors = re.findall(r'prepared_vectors ordinal=(\d+) sha256=([0-9a-f]{64})',result.stderr)
    assert len(vectors)==2*ROWS, f'raw vector tracing missing: {len(vectors)} of {2*ROWS}'
    assert vectors[:ROWS]==vectors[ROWS:], 'prepared vectors changed between query executions'
    evictions = [int(n) for n in re.findall(r'cache_evictions=(\d+)',result.stderr)]
    assert len(evictions)==2, 'missing cache metrics'
    if cache==1: assert min(evictions)>0, 'small cache did not evict'
    assert len({digest for _,digest in vectors[:ROWS]})>=2, 'fixture contains only one prepared vector'
    decoded=json.loads(result.stdout)
    pairs={(int(pair['a']),int(pair['b'])) for pair in decoded[0]['pairs']}
    # The only matching text for row 0 is row 4096, in the second candidate tile.
    # Dropping that tile would add (0,2), even though the reverse union retains (0,4096).
    assert (0,4096) in pairs and (0,2) not in pairs, 'candidate tile boundary changed nearest-peer selection'
    payload = json.dumps(decoded,sort_keys=True,separators=(',',':')).encode()
    return payload,vectors[:ROWS],evictions


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--one',action='store_true',help='Run the smallest evicting configuration for a regression check.')
    parser.add_argument('--output',type=Path)
    args=parser.parse_args()
    configurations=[(1,1,False)] if args.one else [(t,c,r) for t in (1,2,4,8) for c,r in ((0,False),(1,True),(10000,False))]
    baseline=None
    records=[]
    for threads,cache,reverse in configurations:
        payload,vectors,evictions=run(threads,cache,reverse)
        current=(payload,vectors)
        if baseline is None: baseline=current
        assert current==baseline,(threads,cache,reverse)
        records.append({'threads':threads,'cache':cache,'reverse':reverse,'evictions':evictions})
    report={'rows':ROWS,'fuzzy_fields':len(FIELDS),'blocks':3,'block_sizes':[4097,452,452],'configurations':records,
            'output_sha256':hashlib.sha256(baseline[0]).hexdigest(),
            'raw_vector_sha256':hashlib.sha256(json.dumps(baseline[1]).encode()).hexdigest()}
    if args.output: args.output.write_text(json.dumps(report,indent=2)+'\n')
    print(f'dedupe invariance: {len(records)} fresh-process configurations bit-equal; rows={ROWS}; fuzzy_fields={len(FIELDS)}; raw vectors verified')


if __name__=='__main__':
    main()
