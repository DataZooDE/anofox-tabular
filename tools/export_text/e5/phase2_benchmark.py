"""Quiet-host benchmark: synthetic texts only, no evaluation fixture access."""
import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path
from e5_common import write


def main():
    p = argparse.ArgumentParser()
    for arg in ('assets', 'runner', 'stage', 'output'):
        p.add_argument('--' + arg, type=Path, required=True)
    p.add_argument('--model', choices=['small'], default='small')
    p.add_argument('--skip-reason', help='Record a known host contention condition without running inference')
    a = p.parse_args()
    processes = subprocess.check_output(['ps', '-eo', 'comm='], text=True).splitlines()
    builds = sorted({x.strip() for x in processes if x.strip() in {'ninja', 'cc1plus', 'clang', 'clang++', 'cc1', 'cmake'}})
    load = os.getloadavg()
    reason = a.skip_reason or ('Build processes active: ' + ', '.join(builds) if builds else None)
    if load[0] >= 4:
        reason = reason or 'Host load exceeds quiet threshold (1-minute load < 4 required)'
    result = dict(indicative=True, model='multilingual-e5-' + a.model, load_before=load,
                  workload='64 synthetic EN/DE material texts; 2 warmups + 3 measured repetitions; includes tokenizer and pooling',
                  status='skipped' if reason else 'measured', skip_reason=reason, runs=[])
    if not reason:
        for threads in (4, 16):
            for composition in ('singleton', 'bucketed'):
                # Recheck between runs: build activity invalidates the measurement session.
                active = subprocess.check_output(['ps', '-eo', 'comm='], text=True).splitlines()
                if os.getloadavg()[0] >= 4 or any(x.strip() in {'ninja', 'cc1plus', 'clang', 'clang++', 'cc1', 'cmake'} for x in active):
                    result.update(status='invalidated', skip_reason='Host ceased to be quiet before next configuration');break
                env = dict(os.environ, DATAZOO_DISABLE_TELEMETRY='1', ANOFOX_TEXT_EMBED_FIXTURES=str(a.assets),
                           ANOFOX_TEXT_EMBED_MODEL=result['model'], ANOFOX_TEXT_EMBED_THREADS=str(threads),
                           ANOFOX_TEXT_EMBED_COMPOSITION=composition)
                supervisor = ('import resource,subprocess,sys; subprocess.run(sys.argv[1:],check=True); '
                              'print("PEAK_RSS_KIB=",resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss / '
                              '(1024 if sys.platform == "darwin" else 1))')
                run = subprocess.run([sys.executable, '-c', supervisor, str(a.runner), '[embed-phase2-benchmark]'],
                                     env=env, capture_output=True, text=True, check=True)
                (a.stage/f'{a.model}-{threads}-{composition}.log').write_text(run.stdout+run.stderr)
                match = re.search(r'BENCHMARK requested_threads=\d+ execution_threads=(\d+) composition=\w+ seconds=([\d.e+-]+) records/s=([\d.e+-]+)', run.stdout)
                if not match: raise ValueError('missing benchmark output')
                result['runs'].append(dict(threads=threads, composition=composition, execution_threads=int(match[1]),
                    seconds=float(match[2]), records_per_second=float(match[3]), load_after=os.getloadavg(),
                    peak_rss_kib=float(re.search(r'PEAK_RSS_KIB=\s*([\d.]+)',run.stdout)[1])))
            if result['status']=='invalidated': break
    write(a.output,result)

if __name__ == '__main__': main()
