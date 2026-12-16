#!/usr/bin/env python3
# /// script
# requires-python = ">=3.11"
# ///
"""Development-only exact catalogue scaling; uses realistic material fixtures.

uv run tools/benchmark_text_catalogue_scale.py --budget 64MB --output bench/text/catalogue-scale.json
The default measures 10k requests against 1k/10k/100k descriptions. Each case is a fresh built-CLI process, with cached Granite
assets, no downloads, and at most eight inference threads. No exam data is read.
"""
from __future__ import annotations
import argparse
import csv
import hashlib
import io
import datetime
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys
import time
import tempfile


def literal(value: str) -> str:
    return "'" + value.replace("'", "''") + "'"


def execute(shell: Path, extension: Path, sql: str, threads: int):
    start = time.monotonic()
    # A fresh supervisor per case avoids getrusage's cumulative maximum over
    # previous children, and needs no external /usr/bin/time installation.
    supervisor = """import resource, subprocess, sys
result = subprocess.run(sys.argv[1:])
usage = resource.getrusage(resource.RUSAGE_CHILDREN)
rss = usage.ru_maxrss
print('ANOFOX_CPU_SECONDS=' + str(usage.ru_utime + usage.ru_stime), file=sys.stderr)
if sys.platform == 'darwin': rss //= 1024
print('ANOFOX_MAX_RSS_KIB=' + str(rss), file=sys.stderr)
sys.exit(result.returncode)
"""
    with tempfile.TemporaryDirectory(prefix='catalogue-scale-',dir=shell.parent) as temporary, (shell.parent/'catalogue-scale-current.log').open('w+') as trace:
        run = subprocess.run(
            [sys.executable, '-c', supervisor, str(shell), '-unsigned', '-no-agent', '-batch', '-bail', '-csv'],
            input=f'LOAD {literal(str(extension))};\nSET threads={threads};\nSET temp_directory={literal(temporary)};\nSET anofox_tab_text_auto_download=false;\n' + sql,
            text=True, stdout=subprocess.PIPE, stderr=trace,
            env=dict(os.environ, DATAZOO_DISABLE_TELEMETRY='1', OMP_NUM_THREADS=str(threads),
                     OPENBLAS_NUM_THREADS='1', MKL_NUM_THREADS='1', ANOFOX_TEXT_CATALOGUE_PROFILE='1', ANOFOX_NER_PROFILE='1'),
        )
        trace.seek(0)
        stderr = trace.read()
    wall = time.monotonic()-start
    if run.returncode:
        raise RuntimeError(stderr)
    peak = int(re.search(r'ANOFOX_MAX_RSS_KIB=(\d+)',stderr)[1])*1024
    return wall, peak, stderr, run.stdout


def catalogue_metrics(log, requests):
    lines = re.findall(r'catalogue_metrics (.+)', log)
    if not lines:
        raise ValueError('Missing catalogue workspace counters')
    result = {k: (v if k == 'path' else int(v))
              for k, v in re.findall(r'(\w+)=(\w+)', lines[-1])}
    if max(result['peak_reserved_bytes'], result['peak_block_bytes']) > result['budget_bytes']:
        raise ValueError('Execution exceeded catalogue budget')
    if result['path'] == 'spill' and (
            result['request_decodes'] != requests or
            result['block_loads'] != result['block_count'] * result['request_batches']):
        raise ValueError('Spill scan repeated block loads or request decodes')
    return result


def phase_times(log):
    groups = {}
    for name, start, end in re.findall(r'catalogue_phase (\w+) (\d+) (\d+)', log):
        groups.setdefault(name, []).append((int(start), int(end)))
    result = {}
    for name, intervals in groups.items():
        merged = []
        for start, end in sorted(intervals):
            if merged and start <= merged[-1][1]: merged[-1][1] = max(merged[-1][1], end)
            else: merged.append([start, end])
        result[name] = sum(end-start for start,end in merged)/1e9
    result['embedding'] = result.get('catalogue_embedding',0) + result.get('query_embedding',0)
    return result


def development_texts(source, count, requests=False):
    # Only the exact development file is accepted; no directory traversal/glob.
    if source.name != 'dev-confirm.json' or any('heldout' in part.lower() for part in source.parts):
        raise ValueError('Only dev-confirm.json is permitted')
    data = json.loads(source.read_text())
    if requests:
        base = [r['description'] for r in data['truth']['materials']]
        if not all(r['dev_split']=='dev-confirm' for r in data['truth']['materials']):
            raise ValueError('Unexpected development split')
    else:
        base = [' | '.join(c[k] for k in ('canonical_en','canonical_de') if c[k])
                for c in sorted(data['truth']['catalogue'],key=lambda c:c['material_no'])]
    result = []
    for i in range(count):
        variant, position = divmod(i, len(base))
        # Realistic dimensions and finish variants; retain the development feed's
        # EN/DE wording, material names, decimal commas and messy-request typos.
        text = base[position]
        length = f"{100 + i/100:.2f}"
        finish = ('galvanized','verzinkt','polished','geschliffen')[variant%4]
        suffix = f'; length {length} mm; finish {finish}' if i%2 else f'; Länge {length} mm; Oberfläche {finish}'
        result.append(text + suffix)
    return result


def estimate_larger_catalogue(measured, descriptions):
    """Extrapolate phases, without presenting the estimate as a measured run.

    Catalogue inference uses the measured seconds per catalogue forward; query
    count stays fixed. Scoring scales with pair count. This does not predict
    spill I/O, RSS, or a change in hardware contention.
    """
    ratio = descriptions / measured['descriptions']
    phases = dict(measured['phase_seconds'])
    phases['catalogue_embedding'] *= ratio
    phases['embedding'] = phases['catalogue_embedding'] + phases['query_embedding']
    phases['scoring'] *= ratio
    wall = (measured['wall_seconds']
            + phases['embedding'] - measured['phase_seconds']['embedding']
            + phases['scoring'] - measured['phase_seconds']['scoring'])
    return dict(kind='estimate', descriptions=descriptions,
                requests=measured['requests'], threads=measured['threads'],
                based_on_descriptions=measured['descriptions'],
                phase_seconds=phases, wall_seconds=wall,
                method='Catalogue seconds per forward and scoring seconds per pair from the measured 10k-description case; query inference, load, output and residual wall time held constant. Spill I/O and RSS are not predicted.')


def save(path, report):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(report,indent=2)+'\n')
    lines=['# Exact catalogue scale measurements','',f"Status: {report['status']}",'',report['scope'],'',
           f"CPU: {report['cpu']}; configured worker limit: 8. Catalogue budget: {report['catalogue_budget']}; DuckDB memory_limit: {report['duckdb_memory_limit']}.",'',
           'Phase seconds are the union of measured intervals for each phase. Query embedding can overlap scoring, so phase times need not sum to wall time. Output measures mapper result materialization; CLI serialization is included in wall time. Model load includes weight preparation and executor construction. RSS includes the process, model and DuckDB buffers. Model allocations sit outside DuckDB memory_limit; its buffer pool is governed by memory_limit.','',
           '| Descriptions | Requests | Threads | Unique catalogue / requests | Load s | Embedding s | Scoring s | Output s | Wall s | Pairs/s (wall) | Pairs/s (scoring) | RSS MiB |',
           '|---:|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|']
    for r in sorted(report['runs'], key=lambda row: (row['descriptions'], row['threads'])):
        ph=r['phase_seconds']
        pairs = r['descriptions'] * r['requests']
        lines.append(f"| {r['descriptions']} | {r['requests']} | {r['threads']} | {r['unique_catalogue_texts']} / {r['unique_request_texts']} | {ph.get('model_load',0):.2f} | {ph['embedding']:.2f} | {ph.get('scoring',0):.2f} | {ph.get('output',0):.2f} | {r['wall_seconds']:.2f} | {r['pairs_per_wall_second']:.0f} | {pairs/ph['scoring']:.0f} | {r['peak_rss_bytes']/2**20:.1f} |")
    lines += ['', 'The original forward repeatedly transposed immutable fp32 linear weights: CONT consumed 303.5 of 351.7 profiled milliseconds. Preparing those layouts once reduced CONT to 1.4 ms and total profiled compute to 50.5 ms. A separate 2M-pair/768-d single-core kernel probe improved from 1.256 s to 0.236 s with eight fixed partial sums. These probes are not end-to-end benchmark timings.', '', 'Measured speedups relative to one thread follow. Model loading is serial and sensitive to filesystem/cache state; small scoring/output intervals are noisy.', '', '| Descriptions | Threads | Load speedup | Embedding speedup | Scoring speedup | Output speedup | Wall speedup |','|---:|---:|---:|---:|---:|---:|---:|']
    for r in sorted(report['runs'], key=lambda row: (row['descriptions'], row['threads'])):
        base=next((x for x in report['runs'] if x['descriptions']==r['descriptions'] and x['threads']==1),None)
        if base:
            speedups = [base['phase_seconds'][p]/r['phase_seconds'][p] for p in ('model_load','embedding','scoring','output')]
            cells = ' | '.join(f'{v:.2f}×' for v in speedups)
            lines.append(f"| {r['descriptions']} | {r['threads']} | {cells} | {base['wall_seconds']/r['wall_seconds']:.2f}× |")
    if report.get('estimates'):
        lines += ['', 'The 100k-description one- and four-thread cases were not run. These estimates use measured catalogue seconds per forward and scoring seconds per pair at 10k descriptions, keeping the same 10k requests. Load, query inference, output and residual wall time are held constant. Additional spill I/O, changes in contention, and RSS are not predicted.', '',
                  '| Descriptions | Threads | Kind | Load s | Embedding s | Scoring s | Output s | Wall s |',
                  '|---:|---:|---|---:|---:|---:|---:|---:|']
        for r in report['estimates']:
            ph = r['phase_seconds']
            lines.append(f"| {r['descriptions']} | {r['threads']} | Estimate | {ph['model_load']:.2f} | {ph['embedding']:.2f} | {ph['scoring']:.2f} | {ph['output']:.2f} | {r['wall_seconds']:.2f} |")
    for paragraph in report.get('analysis', []):
        lines += ['', paragraph]
    path.with_suffix('.md').write_text('\n'.join(lines)+'\n')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build',type=Path,default=Path('build/release'))
    parser.add_argument('--budget',default='64MB')
    parser.add_argument('--memory-limit',default='256MB')
    parser.add_argument('--sizes',type=int,nargs='+',default=[1000,10000,100000])
    parser.add_argument('--threads',type=int,nargs='+',choices=range(1,9),default=[1,4,8])
    parser.add_argument('--requests',type=int,default=10000)
    parser.add_argument('--dev-source',type=Path,default=Path('../anofox-tabular-text-spike/spike/text/round4/r4b/dev-confirm.json'))
    parser.add_argument('--output',type=Path,default=Path('bench/text/catalogue-scale.json'))
    args=parser.parse_args()
    if args.requests<=0 or any(n<=0 for n in args.sizes): parser.error('sizes must be positive')
    shell=(args.build/'duckdb').resolve()
    extension=(args.build/'extension/anofox_tabular/anofox_tabular.duckdb_extension').resolve()
    requests=development_texts(args.dev_source,args.requests,True)
    cpu_info=Path('/proc/cpuinfo').read_text() if Path('/proc/cpuinfo').exists() else ''
    cpu=next((line.split(':',1)[1].strip() for line in cpu_info.splitlines() if line.startswith('model name')),platform.processor() or platform.machine())
    report=dict(status='RUNNING', optimization_evidence={'fp32_layout_profile': {'before_total_ms':351.7,'before_contiguous_ms':303.5,'after_total_ms':50.5,'after_contiguous_ms':1.4,'scope':'Same short Granite input, per-operation profiling; profiled timings include instrumentation.'},'dot_microbenchmark':{'pairs':2000000,'dimensions':768,'before_seconds':1.256,'eight_lane_seconds':0.236,'scope':'Single-core standalone kernel; not end-to-end throughput.'}}, extension_sha256=hashlib.sha256(extension.read_bytes()).hexdigest(),
                development_source='round4/r4b/dev-confirm.json', development_sha256=hashlib.sha256(args.dev_source.read_bytes()).hexdigest(),
                cpu=cpu, created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(), model='granite-embedding-278m-multilingual',
                catalogue_budget=args.budget, duckdb_memory_limit=args.memory_limit,
                scope='Development-only bilingual material catalogue and original/messy requests, varied by realistic length and surface finish. Mostly unique texts; no heldout data. Every run includes real Granite inference. Results must be bitwise identical across thread counts.',runs=[])
    for n in args.sizes:
        catalogue=development_texts(args.dev_source,n)
        expected=None
        with tempfile.TemporaryDirectory(prefix='catalogue-fixtures-',dir=shell.parent) as temp:
            cat_file=Path(temp)/'catalogue.csv'; req_file=Path(temp)/'requests.csv'
            for path,texts in ((cat_file,catalogue),(req_file,requests)):
                with path.open('w') as stream:
                    writer=csv.writer(stream); writer.writerow(['id','txt']); writer.writerows(enumerate(texts))
            for threads in args.threads:
                sql=(f"SET memory_limit={literal(args.memory_limit)}; SET anofox_tab_text_catalogue_memory={literal(args.budget)};\n"
                    +f"CREATE TABLE scale_catalogue AS SELECT * FROM read_csv({literal(str(cat_file))},header=true,columns={{'id':'BIGINT','txt':'VARCHAR'}});\n"
                    +f"CREATE TABLE scale_requests AS SELECT * FROM read_csv({literal(str(req_file))},header=true,columns={{'id':'BIGINT','txt':'VARCHAR'}});\n"
                    +"SELECT id,match_id,match_score,match_runner_up_id,match_runner_up_score FROM text_map_to_catalogue('scale_requests','txt','scale_catalogue','id','txt') ORDER BY id;\n")
                wall,rss,stderr,stdout=execute(shell,extension,sql,threads)
                if len(list(csv.DictReader(io.StringIO(stdout)))) != args.requests: raise RuntimeError('Missing request rows')
                (shell.parent/f'catalogue-scale-result-{n}-{threads}.csv').write_text(stdout)
                digest=hashlib.sha256(stdout.encode()).hexdigest()
                if expected is not None and digest!=expected: raise RuntimeError('Results differ across thread counts')
                expected=digest
                ph=phase_times(stderr)
                if not all(name in ph for name in ('model_load','catalogue_embedding','query_embedding','scoring','output')):
                    raise RuntimeError('Missing phase timings')
                record=dict(descriptions=n,requests=args.requests,threads=threads,
                    unique_catalogue_texts=len(set(catalogue)),unique_request_texts=len(set(requests)),
                    wall_seconds=wall,peak_rss_bytes=rss,phase_seconds=ph, cpu_seconds=float(re.search(r'ANOFOX_CPU_SECONDS=([\d.]+)',stderr)[1]),
                    pairs_per_wall_second=n*args.requests/wall,result_sha256=digest,
                    catalogue_embedding_calls=sum(map(int,re.findall(r'catalogue_embedding_calls=(\d+)',stderr))),
                    query_embedding_calls=sum(map(int,re.findall(r'query_embedding_calls=(\d+)',stderr))))
                events = [json.loads(line.split('anofox_ner_profile ',1)[1]) for line in stderr.splitlines() if line.startswith('anofox_ner_profile ')]
                if any(e['batch'] != 1 for e in events): raise RuntimeError('Mapper inference changed its one-row shape')
                if record['catalogue_embedding_calls'] != n or record['query_embedding_calls'] != args.requests:
                    raise RuntimeError('Unique fixture texts were embedded more than once or skipped')
                record['executor_profile'] = dict(executor_workers=len({e['worker'] for e in events}), native_threads_per_executor=sorted({e['threads'] for e in events}), compiles=sum(e['compiles'] for e in events), forwards=len(events), rows=sum(e['batch'] for e in events), max_active_threads=max((e['active_threads'] for e in events),default=0), mean_batch_size=sum(e['batch'] for e in events)/max(1,len(events)), execute_worker_seconds=sum(e['execute_us'] for e in events)/1e6, queue_wait_worker_seconds=sum(e['wait_us'] for e in events)/1e6)
                record['catalogue_metrics'] = catalogue_metrics(stderr, args.requests)
                report['runs'].append(record); save(args.output,report); print(json.dumps(record),flush=True)
    report['status']='PASS'; save(args.output,report)


if __name__=='__main__': main()
