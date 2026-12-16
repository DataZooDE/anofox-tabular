#!/usr/bin/env python3
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy>=1.26,<3"]
# ///
"""Fresh-process DEVELOPMENT parity at threads 1/4/8 and budgets 1MB/64MB.

Each cell launches the existing parity gate, which starts a fresh CLI for inference.
With --model-mirror every cell starts with an empty HOME and provisions only the
verified Granite assets from that explicit local mirror (never the network).
"""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time


def score_bits(records):
    h = hashlib.sha256()
    for r in records:
        h.update(struct.pack('<Q', r['request_index']))
        for name in ('match_id', 'match_runner_up_id'):
            value = r[name].encode('utf-8')
            h.update(struct.pack('<Q', len(value)))
            h.update(value)
        for name in ('match_score', 'match_runner_up_score'):
            h.update(struct.pack('<d', r[name]))
    return h.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', action='append', type=Path, required=True)
    parser.add_argument('--spike', type=Path, required=True)
    parser.add_argument('--model-mirror', type=Path)
    parser.add_argument('--work-dir', type=Path, default=Path('build/catalogue-parity-matrix'))
    parser.add_argument('--output', type=Path, default=Path('bench/text/catalogue-fresh-process-parity.json'))
    args = parser.parse_args()
    args.work_dir.mkdir(parents=True, exist_ok=True)
    tool = Path(__file__).with_name('check_text_catalogue_parity.py').resolve()
    def run_cell(build_index, build, threads, budget):
        case = f'build{build_index}-{build.name}-t{threads}-{budget}'
        output = (args.work_dir / (case + '.json')).resolve()
        log = args.work_dir / (case + '.log')
        env = dict(os.environ, OMP_NUM_THREADS=str(threads), OPENBLAS_NUM_THREADS='1', MKL_NUM_THREADS='1', DATAZOO_DISABLE_TELEMETRY='1')
        cmd = [sys.executable, str(tool), '--build', str(build.resolve()), '--spike', str(args.spike.resolve()), '--threads', str(threads), '--catalogue-memory', budget, '--output', str(output)]
        with tempfile.TemporaryDirectory(prefix=case+'-', dir=args.work_dir.resolve()) as home:
            if args.model_mirror:
                env['HOME'] = home
                env['USERPROFILE'] = home
                cmd += ['--provision-from', str(args.model_mirror.resolve())]
            started = time.monotonic()
            with log.open('w') as stream:
                proc = subprocess.Popen(cmd, stdout=stream, stderr=subprocess.STDOUT, env=env)
                print(f'Started {case}, fresh process {proc.pid}', flush=True)
                status = proc.wait()
            if status:
                raise RuntimeError(f'{case} failed, see {log}')
        report = json.loads(output.read_text())
        digest = score_bits(report['records'])
        print(f'{case}: {report["exact_hits"]}/{report["requests"]}', flush=True)
        return dict(build_index=build_index, duckdb=report['model']['duckdb_version'], threads=threads, catalogue_memory=budget,
                    exact_hits=report['exact_hits'], requests=report['requests'], max_score_delta=report['max_score_delta'],
                    score_bits_sha256=digest, extension_sha256=report['extension_sha256'], fresh_process_id=proc.pid,
                    elapsed_seconds=round(time.monotonic()-started,3), status=report['status'])

    rows = []
    baseline = None
    # Independent fresh processes; total requested compute workers never exceeds
    # eight. This is a correctness gate, not a throughput/latency measurement.
    for threads in (1, 4, 8):
        with ThreadPoolExecutor(max_workers=min(4, 8 // threads)) as pool:
            pending = [pool.submit(run_cell, i, build, threads, budget)
                       for i, build in enumerate(args.build) for budget in ('1MB', '64MB')]
            for future in as_completed(pending):
                row = future.result()
                if baseline is None:
                    baseline = row['score_bits_sha256']
                row['bitwise_equal_to_first'] = row['score_bits_sha256'] == baseline
                rows.append(row)
                rows.sort(key=lambda r:(r['build_index'],r['threads'],r['catalogue_memory']))
                result = dict(status='PASS' if all(r['status']=='PASS' and r['bitwise_equal_to_first'] for r in rows) else 'FAIL',
                              complete=len(rows)==len(args.build)*6, platform=sys.platform,
                              isolated_initially_empty_home=bool(args.model_mirror),
                              inference='New CLI process per cell; no cached inference pool shared between thread settings.',
                              scheduling='At most eight requested compute workers total; elapsed times include contention and are not benchmark results.',
                              score_limit=1e-6, cases=rows)
                args.output.parent.mkdir(parents=True, exist_ok=True)
                args.output.write_text(json.dumps(result, indent=2)+'\n')
    environment = ('an empty HOME, then provisions verified Granite assets from a local file mirror'
                   if args.model_mirror else 'the caller HOME with preprovisioned model assets')
    lines = ['# Fresh-process catalogue development parity', '', f'Verdict: **{result["status"]}**.', '',
             f'Each cell starts a fresh process with {environment}. No network downloads or held-out inputs. Both returned keys and both DOUBLE score bit patterns are compared across all cells.', '',
             '| DuckDB | Threads | Budget | Identical first hits | Maximum reference score error | Same keys and score bits |',
             '|---|---:|---|---:|---:|---|']
    lines += [f'| {r["duckdb"]} | {r["threads"]} | {r["catalogue_memory"]} | {r["exact_hits"]}/{r["requests"]} | {r["max_score_delta"]:.10g} | {r["bitwise_equal_to_first"]} |' for r in rows]
    lines += ['', 'Reference: pinned development-confirm Granite cosine plus Round-6 Tversky (weight 0.75, catalogue-only penalty 0.25); tolerance 1e-6. JSON records binary hashes and digest of all 1,920 best/runner-up keys and score bits per cell.', '', 'Not run here: Windows and macOS model parity. Their default CI now exercises the real catalogue paths with the deterministic C++ test embedder.', '']
    args.output.with_suffix('.md').write_text('\n'.join(lines))
    return 0 if result['status']=='PASS' else 1

if __name__ == '__main__':
    raise SystemExit(main())
