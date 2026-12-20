"""Compare full outputs and hashes of raw prepared vector bytes across schedules."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[3]
ROWS = 5001
FIELDS = [f'f{i}' for i in range(8)]
# Unique requests per query: 3 unique fields (3*5001) + 5 repeated fields (5*129) + 5001 retrieval = 20,649.
# 32,768 entries * 4 KiB = 128 MiB cache cap, comfortably above 20,649 entries (~74 MiB) with zero evictions.
AMPLE_CACHE = 32768
TRUNCATE_FALSE_ROWS = 130


def run(threads, cache, reverse):
    # f0..f2 are unique per row so every row has distinct prepared vectors (>=5001 distinct hashes)
    # and unique joined retrieval text. f3..f7 repeat modulo 128 (and across rows 0 and 4096),
    # landing in different 64-row embedding batches in both forward and reverse order to exercise cache hits.
    field_exprs = []
    for field, name in enumerate(FIELDS):
        if field < 3:
            expr = (
                f"(CASE WHEN i IN (0,4096) THEN 'valve blue {field}' "
                f"ELSE 'finance {field} family ' || (i%32)::VARCHAR END) "
                f"|| ' row ' || i::VARCHAR AS {name}"
            )
        else:
            expr = (
                f"CASE WHEN i IN (0,4096) THEN 'valve blue {field}' "
                f"ELSE 'finance {field} family ' || (i%128)::VARCHAR END AS {name}"
            )
        field_exprs.append(expr)
    fields = ','.join(field_exprs)
    columns = '[' + ','.join(f"'{name}'" for name in FIELDS) + ']'
    kinds = 'MAP {' + ','.join(f"'{name}':'free_text'" for name in FIELDS) + '}'
    setup = f"""
SET threads={threads}; SET anofox_tab_trace_level='trace';
SET anofox_tab_text_auto_download=false; SET anofox_tab_text_cache_size={cache};
CREATE TEMP TABLE d AS SELECT i::INTEGER id,CASE WHEN i<4097 THEN 0 WHEN i<4549 THEN 1 ELSE 2 END block,{fields}
FROM range({ROWS}) t(i) ORDER BY i {'DESC' if reverse else 'ASC'};
"""
    call = f"text_dedupe_clusters('d','id',{columns},kinds := {kinds},block_by := ['block'],retrieval := 'exact',threshold := .6,block_k := 2,output := '{{mode}}')"
    setup += "CREATE TEMP TABLE pairs AS SELECT * FROM " + call.replace('{mode}','pairs') + ';\n'
    setup += "CREATE TEMP TABLE clusters AS SELECT * FROM " + call.replace('{mode}','clusters') + ';\n'
    setup += 'SELECT (SELECT list(p ORDER BY a,b) FROM pairs p) pairs,(SELECT list(c ORDER BY id) FROM clusters c) clusters;'
    result = subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',setup],cwd=ROOT,
        env={**os.environ,'DATAZOO_DISABLE_TELEMETRY':'1'},capture_output=True,text=True,check=True,timeout=10800)
    vectors = re.findall(r'prepared_vectors ordinal=(\d+) sha256=([0-9a-f]{64})',result.stderr)
    assert len(vectors)==2*ROWS, f'raw vector tracing missing: {len(vectors)} of {2*ROWS}'
    assert vectors[:ROWS]==vectors[ROWS:], 'prepared vectors changed between query executions'
    evictions = [int(n) for n in re.findall(r'cache_evictions=(\d+)',result.stderr)]
    cache_hits = [int(n) for n in re.findall(r'cache_hits=(\d+)',result.stderr)]
    assert len(evictions)==2 and len(cache_hits)==2, 'missing cache metrics'
    if cache==0:
        assert max(cache_hits)==0, f'disabled cache recorded hits: {cache_hits}'
        assert max(evictions)==0, f'disabled cache recorded evictions: {evictions}'
    elif cache==1:
        assert min(evictions)>=ROWS, 'small cache must prove at least 5001 misses through evictions'
    elif cache>=AMPLE_CACHE:
        assert min(cache_hits)>0, f'ample cache must exercise cache hits across batches: {cache_hits}'
        assert max(evictions)==0, f'ample cache must not evict: {evictions}'
    assert len({digest for _,digest in vectors[:ROWS]})>=ROWS, 'fixture must contain at least 5001 distinct prepared vectors'
    decoded=json.loads(result.stdout)
    pairs={(int(pair['a']),int(pair['b'])) for pair in decoded[0]['pairs']}
    # The only matching text for row 0 is row 4096, in the second candidate tile.
    # Dropping that tile would add (0,2), even though the reverse union retains (0,4096).
    assert (0,4096) in pairs and (0,2) not in pairs, 'candidate tile boundary changed nearest-peer selection'
    payload = json.dumps(decoded,sort_keys=True,separators=(',',':')).encode()
    return payload,vectors[:ROWS],evictions,cache_hits


def run_truncate_false_hit(threads, cache, reverse):
    """Exercise a truncate=false omitted-vector cache hit across 64-row batches."""
    setup = f"""
SET threads={threads}; SET anofox_tab_trace_level='trace';
SET anofox_tab_text_auto_download=false; SET anofox_tab_text_cache_size={cache};
CREATE TEMP TABLE d AS
SELECT i::INTEGER id,
       CASE WHEN i IN (0, 100) THEN repeat('valve ', 600)
            ELSE 'short item ' || (i % 16)::VARCHAR END body,
       CASE WHEN i IN (0, 100) THEN 'shared_pair'
            ELSE 'u_' || i::VARCHAR END code
FROM range({TRUNCATE_FALSE_ROWS}) t(i) ORDER BY i {'DESC' if reverse else 'ASC'};
"""
    call = "text_dedupe_clusters('d','id',['body','code'],kinds := MAP {'body':'free_text','code':'identifier'},retrieval := 'exact',threshold := .6,block_k := 2,truncate := false,output := '{mode}')"
    setup += "CREATE TEMP TABLE pairs AS SELECT * FROM " + call.replace('{mode}', 'pairs') + ';\n'
    setup += "CREATE TEMP TABLE clusters AS SELECT * FROM " + call.replace('{mode}', 'clusters') + ';\n'
    setup += 'SELECT (SELECT list(p ORDER BY a,b) FROM pairs p) pairs,(SELECT list(c ORDER BY id) FROM clusters c) clusters;'
    result = subprocess.run([str(ROOT/'scripts/duckdb-dev.sh'),'-json','-c',setup],cwd=ROOT,
        env={**os.environ,'DATAZOO_DISABLE_TELEMETRY':'1'},capture_output=True,text=True,check=True,timeout=600)
    vectors = re.findall(r'prepared_vectors ordinal=(\d+) sha256=([0-9a-f]{64})',result.stderr)
    assert len(vectors)==2*TRUNCATE_FALSE_ROWS, f'truncate=false raw vector tracing missing: {len(vectors)}'
    assert vectors[:TRUNCATE_FALSE_ROWS]==vectors[TRUNCATE_FALSE_ROWS:], 'truncate=false vectors changed between runs'
    evictions = [int(n) for n in re.findall(r'cache_evictions=(\d+)',result.stderr)]
    cache_hits = [int(n) for n in re.findall(r'cache_hits=(\d+)',result.stderr)]
    omitted = [int(n) for n in re.findall(r'omitted_retrieval=(\d+)',result.stderr)]
    truncated_fields = [int(n) for n in re.findall(r'truncated_fields=(\d+)',result.stderr)]
    assert len(evictions)==2 and len(cache_hits)==2, 'missing truncate=false cache metrics'
    assert omitted==[2,2] and truncated_fields==[2,2], f'expected both overlength rows omitted/truncated: omitted={omitted} truncated={truncated_fields}'
    if cache==0:
        assert max(cache_hits)==0, f'disabled cache recorded truncate=false hits: {cache_hits}'
    elif cache>=AMPLE_CACHE:
        assert min(cache_hits)>0, f'ample cache must hit cached omitted/truncated entries: {cache_hits}'
        assert max(evictions)==0, f'ample cache evicted in truncate=false case: {evictions}'
    decoded = json.loads(result.stdout)
    pair_map = {(int(p['a']), int(p['b'])): p for p in decoded[0]['pairs']}
    assert (0, 100) in pair_map, 'strict pair (0,100) missing in truncate=false case'
    assert pair_map[(0, 100)]['is_edge'] is False, 'overlength truncate=false pair must not form an edge'
    payload = json.dumps(decoded, sort_keys=True, separators=(',', ':')).encode()
    return payload, vectors[:TRUNCATE_FALSE_ROWS], evictions, cache_hits


def build_report(records, baseline, fingerprint, extension_sha256, head, truncate_false_sha256, matrix_scope='full_12'):
    return {
        'rows': ROWS,
        'fuzzy_fields': len(FIELDS),
        'blocks': 3,
        'block_sizes': [4097, 452, 452],
        'ample_cache': AMPLE_CACHE,
        'matrix_scope': matrix_scope,
        'fingerprint': fingerprint,
        'extension_sha256': extension_sha256,
        'head': head,
        'configurations': records,
        'output_sha256': hashlib.sha256(baseline[0]).hexdigest(),
        'raw_vector_sha256': hashlib.sha256(json.dumps(baseline[1]).encode()).hexdigest(),
        'truncate_false_sha256': truncate_false_sha256,
    }


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--one',action='store_true',help='Run the smallest evicting configuration for a regression check.')
    parser.add_argument('--one-plus-ample',action='store_true',help='Run --one plus one ample-cache configuration (and a disabled-cache truncate=false check).')
    parser.add_argument('--output',type=Path)
    parser.add_argument('--checkpoint-dir',type=Path)
    args=parser.parse_args()
    extension_bytes=(ROOT/'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension').read_bytes()
    extension_sha256=hashlib.sha256(extension_bytes).hexdigest()
    fingerprint=hashlib.sha256(Path(__file__).read_bytes()+extension_bytes).hexdigest()
    head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    if args.checkpoint_dir: args.checkpoint_dir.mkdir(parents=True,exist_ok=True)
    if args.one_plus_ample:
        configurations=[(8,AMPLE_CACHE,False),(1,1,False)]
        matrix_scope='one_plus_ample'
    elif args.one:
        configurations=[(1,1,False)]
        matrix_scope='one'
    else:
        configurations=[(t,c,r) for t in (8,4,2,1) for c,r in ((0,False),(1,True),(AMPLE_CACHE,False))]
        matrix_scope='full_12'
    baseline=None
    tf_baseline=None
    records=[]
    for threads,cache,reverse in configurations:
        checkpoint=args.checkpoint_dir/f'{threads}-{cache}-{int(reverse)}.json.gz' if args.checkpoint_dir else None
        if checkpoint and checkpoint.exists():
            cached=json.loads(gzip.decompress(checkpoint.read_bytes()))
            assert cached['fingerprint']==fingerprint, 'checkpoint belongs to another runner/binary'
            payload=cached['payload'].encode(); vectors=[tuple(v) for v in cached['vectors']]
            evictions=cached['evictions']; cache_hits=cached['cache_hits']
            tf_payload=cached['tf_payload'].encode(); tf_vectors=[tuple(v) for v in cached['tf_vectors']]
            tf_evictions=cached['tf_evictions']; tf_hits=cached['tf_hits']
        else:
            print(f'configuration starting: threads={threads} cache={cache} reverse={reverse}',flush=True)
            payload,vectors,evictions,cache_hits=run(threads,cache,reverse)
            tf_payload,tf_vectors,tf_evictions,tf_hits=run_truncate_false_hit(threads,cache,reverse)
            if checkpoint:
                temporary=checkpoint.with_suffix('.tmp')
                temporary.write_bytes(gzip.compress(json.dumps(dict(
                    fingerprint=fingerprint,payload=payload.decode(),vectors=vectors,
                    evictions=evictions,cache_hits=cache_hits,
                    tf_payload=tf_payload.decode(),tf_vectors=tf_vectors,
                    tf_evictions=tf_evictions,tf_hits=tf_hits)).encode()))
                temporary.replace(checkpoint)
        current=(payload,vectors)
        if baseline is None: baseline=current
        assert current==baseline,(threads,cache,reverse)
        tf_current=(tf_payload,tf_vectors)
        if tf_baseline is None: tf_baseline=tf_current
        assert tf_current==tf_baseline,('truncate_false',threads,cache,reverse)
        print(f'configuration passed: threads={threads} cache={cache} reverse={reverse} cache_hits={cache_hits} evictions={evictions}',flush=True)
        records.append({
            'threads':threads,'cache':cache,'reverse':reverse,
            'evictions':evictions,'cache_hits':cache_hits,
            'distinct_vectors':len({digest for _,digest in vectors}),
            'truncate_false_evictions':tf_evictions,'truncate_false_cache_hits':tf_hits,
        })
    # When running --one-plus-ample, also verify cache_hits==0 for disabled cache on the truncate=false case.
    if args.one_plus_ample:
        tf_dis_payload,tf_dis_vectors,tf_dis_evictions,tf_dis_hits=run_truncate_false_hit(8,0,False)
        assert (tf_dis_payload,tf_dis_vectors)==tf_baseline, 'truncate=false disabled cache diverged'
        print(f'truncate=false disabled-cache passed: cache_hits={tf_dis_hits} evictions={tf_dis_evictions}',flush=True)
    tf_sha=hashlib.sha256(tf_baseline[0]).hexdigest()
    report=build_report(records,baseline,fingerprint,extension_sha256,head,tf_sha,matrix_scope=matrix_scope)
    if args.output: args.output.write_text(json.dumps(report,indent=2)+'\n')
    print(f'dedupe invariance ({matrix_scope}): {len(records)} fresh-process configurations bit-equal; rows={ROWS}; fuzzy_fields={len(FIELDS)}; raw vectors & truncate=false cache hits verified')


if __name__=='__main__':
    main()
