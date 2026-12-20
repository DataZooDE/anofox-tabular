"""Reproducible one-block scale run; an enforced limit yields an honest partial report."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import resource
import signal
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[3]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--rows', type=int, required=True)
    parser.add_argument('--timeout', type=float, default=10800)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--profile', choices=('fuzzy','clustered','strict_hot_key','wide','unique','scattered','contiguous'), default='fuzzy')
    parser.add_argument('--threads',type=int,default=8)
    parser.add_argument('--memory-limit',default='8GB')
    parser.add_argument('--blocks',choices=('one','balanced','skewed'),default='one')
    parser.add_argument('--retrieval',choices=('auto','exact','duckir','vss'),default='auto')
    parser.add_argument('--block-k',type=int,default=20)
    parser.add_argument('--threshold',type=float,default=0.93)
    parser.add_argument('--pairs',action='store_true')
    args = parser.parse_args()
    if args.profile=='strict_hot_key':
        fields=['placeholder','reference']
        field_kinds=['identifier','identifier']
        fixture="'shared placeholder' placeholder,'reference-'||i::VARCHAR reference"
        description='One oversized strict placeholder group; second identifier is unique on every row; no model required.'
    elif args.profile in ('scattered','contiguous'):
        fields=['group_key','description']
        field_kinds=['identifier','identifier']
        group="i%1000" if args.profile=='scattered' else "i//20"
        fixture=f"'group-'||({group})::VARCHAR group_key,'same' description"
        description='Strict peers in scattered or contiguous ordinal runs; no model required.'
    elif args.profile=='wide':
        fields=[f'f{i}' for i in range(64)]
        field_kinds=['free_text']*32+['identifier']*32
        fixture=','.join((f"'industrial blue valve part {i} variant '||(i%5)::VARCHAR {name}" if i<32 else
                          f"'reference-{i}-'||i::VARCHAR {name}") for i,name in enumerate(fields))
        description='64 fields: 32 fuzzy fields with five variants and 32 unique identifier fields per row. Distinct rows, embedding candidates and strict vetoes.'
    elif args.profile=='clustered':
        fields=[f'f{i}' for i in range(8)]
        field_kinds=['free_text']*8
        fixture=','.join(
            f"'industrial blue valve specification part {i} cluster '||(i%100)::VARCHAR {name}"
            if i==0 else f"'industrial blue valve specification part {i}' {name}"
            for i,name in enumerate(fields))
        description='100 distinct entity clusters (i % 100) across 8 free_text fields; exercises multi-cluster ANN retrieval without zero-variance collapse.'
    else:
        fields=[f'f{i}' for i in range(8)]
        field_kinds=['free_text']*8
        fixture=','.join(f"'industrial blue valve specification part {i}' {name}" for i,name in enumerate(fields))
        description='Eight distinct fixed fuzzy values repeated on every row; identical-vector hub; no strict fields.'
    if args.profile=='unique':
        fixture=','.join(f"'industrial blue valve part {field} unique row '||i::VARCHAR {name}" for field,name in enumerate(fields))
        description='Eight unique fuzzy field strings per row plus one unique retrieval request.'
    columns='['+','.join(f"'{name}'" for name in fields)+']'
    kinds='MAP {'+','.join(f"'{name}':'{kind}'" for name,kind in zip(fields,field_kinds))+'}'
    extra_select=',sum(strict_groups_skipped_count) strict_memberships' if args.profile=='strict_hot_key' else ''
    block='0' if args.blocks=='one' else ('i%8' if args.blocks=='balanced' else f'CASE WHEN i<{args.rows*9//10} THEN 0 ELSE 1+i%7 END')
    mode='pairs' if args.pairs else 'clusters'
    projection=('count(*) pairs,sum(is_edge::BIGINT) edges,sum(octet_length(encode(record_fields::VARCHAR))) field_bytes' if args.pairs else 'count(*) rows,sum(candidate_count) candidate_memberships,max(cluster_size) largest_component'+extra_select)
    source_hash = hashlib.sha256()
    for path in sorted((ROOT/'src').rglob('*')):
        if path.is_file():
            source_hash.update(str(path.relative_to(ROOT)).encode())
            source_hash.update(path.read_bytes())
    binary=ROOT/'build/release/extension/anofox_tabular/anofox_tabular.duckdb_extension'
    binary_hash=hashlib.sha256(binary.read_bytes()).hexdigest()
    usage_before=resource.getrusage(resource.RUSAGE_CHILDREN)
    with tempfile.TemporaryDirectory(prefix='dedupe-scale-') as temp:
        sql = f"""SET threads={args.threads}; SET memory_limit='{args.memory_limit}'; SET temp_directory='{temp}';
SET anofox_tab_text_auto_download=false; SET anofox_tab_trace_level='info';
CREATE TEMP TABLE scale_input AS SELECT i::BIGINT id,{block} block_key,{fixture} FROM range({args.rows}) t(i);
SELECT {projection}
FROM text_dedupe_clusters('scale_input','id',{columns},kinds := {kinds},threshold := {args.threshold},block_k := {args.block_k},block_by := ['block_key'],retrieval := '{args.retrieval}',output := '{mode}');
"""
        log = args.output.with_suffix('.log')
        output = args.output.with_suffix('.stdout')
        started = time.monotonic()
        rss = spill = 0
        timed_out = False
        with log.open('wb') as err, output.open('wb') as out:
            process = subprocess.Popen([str(ROOT/'scripts/duckdb-dev.sh'), '-json', '-c', sql],
                cwd=ROOT, env={**os.environ, 'DATAZOO_DISABLE_TELEMETRY':'1'}, stdout=out, stderr=err,
                start_new_session=True)
            while process.poll() is None:
                try:
                    status = Path(f'/proc/{process.pid}/status').read_text()
                    match = re.search(r'^VmRSS:\s+(\d+)', status, re.M)
                    if match: rss = max(rss, int(match[1])*1024)
                except FileNotFoundError:
                    pass
                spill = max(spill, sum(p.stat().st_size for p in Path(temp).rglob('*') if p.is_file()))
                if time.monotonic()-started >= args.timeout:
                    timed_out = True
                    os.killpg(process.pid, signal.SIGINT)
                    try: process.wait(timeout=10)
                    except subprocess.TimeoutExpired:
                        os.killpg(process.pid, signal.SIGKILL)
                        process.wait(timeout=5)
                    break
                time.sleep(.2)
        elapsed = time.monotonic()-started
    usage_after=resource.getrusage(resource.RUSAGE_CHILDREN)
    text = log.read_text()
    phases = {name: float(value) for name, value in re.findall(r'(\w+_seconds)=([0-9.]+)', text)}
    cpu = next((line.split(':',1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines() if line.startswith('model name')), '')
    report = {'rows':args.rows, 'one_block':args.blocks=='one','blocks':args.blocks,'threads':args.threads,'output_mode':mode, 'fields':len(fields), 'profile':args.profile, 'retrieval':args.retrieval, 'block_k':args.block_k,'threshold':args.threshold,
        'fixture':description,
        'input_sql':sql, 'input_sha256':hashlib.sha256(sql.replace(temp,'<TEMP>').encode()).hexdigest(),
        'wall_seconds':elapsed, 'phase_seconds':phases, 'peak_rss_bytes':rss, 'peak_temp_bytes':spill,
        'timed_out':timed_out, 'timeout_seconds':args.timeout, 'exit_code':process.returncode,
        'completed':process.returncode==0 and not timed_out,
        'projected_seconds':None, 'projection_note':'No projection without completed comparable measurements.',
        'machine':{'platform':platform.platform(),'cpu':cpu,'logical_cpus':os.cpu_count(),
                   'meminfo':Path('/proc/meminfo').read_text()},
        'head':subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip(),
        'working_source_sha256':source_hash.hexdigest(),
        'extension_sha256':binary_hash,
        'compiler':subprocess.check_output(['c++','--version'],text=True).splitlines()[0],
        'duckdb':subprocess.check_output([str(ROOT/'scripts/duckdb-dev.sh'),'--version'],text=True,env={**os.environ,'DATAZOO_DISABLE_TELEMETRY':'1'}).strip(),
        'model_registry_sha256':hashlib.sha256((ROOT/'src/anofox_text_embed_registry.inc').read_bytes()).hexdigest(),
        'cpu_seconds':{'user':usage_after.ru_utime-usage_before.ru_utime,'system':usage_after.ru_stime-usage_before.ru_stime},
        'model':None if args.profile in ('strict_hot_key','scattered','contiguous') else 'granite-embedding-278m-multilingual@a9cb5338491faf32b73dd17b714a31821c021bbf/granite-f32-v1',
        'stdout':output.read_text(), 'log':str(log)}
    report['cpu_utilization_percent']=100*sum(report['cpu_seconds'].values())/elapsed
    report['embeddings_per_second']=(9*args.rows/phases['preparation_seconds'] if args.profile=='unique' and phases.get('preparation_seconds') else None)
    baseline_path=args.output.parent/'review-scale-10000.json'
    if timed_out and args.profile=='fuzzy' and args.rows>10000 and baseline_path.exists():
        baseline=json.loads(baseline_path.read_text())
        if baseline.get('completed'):
            ratio=args.rows/baseline['rows']
            previous=baseline['phase_seconds']
            report['projected_seconds']=previous.get('retrieval_seconds',0)*ratio*ratio+sum(v for k,v in previous.items() if k!='retrieval_seconds')*ratio
            report['projection_note']='Extrapolation from completed 10k run: quadratic retrieval, linear other phases; excludes additional spill and contention, not a measured completion time.'
    if report['completed'] and not args.pairs:
        observed=json.loads(report['stdout'])[0]
        assert observed['rows']==args.rows, observed
        if args.profile=='strict_hot_key':
            assert int(observed['candidate_memberships'])==0 and observed['largest_component']==1, observed
            assert int(observed['strict_memberships'])==args.rows, observed
        elif args.profile=='wide':
            assert int(observed['candidate_memberships'])>0 and observed['largest_component']==1, observed
    report['cancellation_report']='review-cancellation.json'
    args.output.write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({k:report[k] for k in ('rows','completed','wall_seconds','peak_rss_bytes','peak_temp_bytes','phase_seconds')}))
    if not report['completed'] and not timed_out:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
