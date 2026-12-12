"""Run only after quality evaluation; four-thread CPU numbers are indicative."""
import argparse
import json
import os
import platform
import re
import subprocess
import sys
import time
from pathlib import Path
from e5_common import write

def hf(source):
    from reference import load,encode
    m,t=load(source)
    texts=['Müller GmbH','Stainless steel screw M10','Bitte 12 Pumpen nach München liefern.','']
    records=[dict(record_id=str(i),text=x,kind='passage') for i,x in enumerate(texts)]
    seconds=0
    for repeat in range(7):
        start=time.perf_counter();encode(m,t,records)
        if repeat>=2:seconds+=time.perf_counter()-start
    print(f'BENCHMARK backend=hf threads=4 records=20 seconds={seconds} records/s={20/seconds}',flush=True)

def main():
    p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--hf-child',action='store_true')
    for arg in ('assets','runner','stage','output'):p.add_argument('--'+arg,type=Path)
    a=p.parse_args()
    if a.hf_child: hf(a.source);return
    if not (a.stage/'evaluation/heldout-once.json').exists():raise ValueError('quality evaluation must precede benchmark')
    result=dict(indicative=True,platform=platform.platform(),cpu_count=os.cpu_count(),threads=4,
        workload='4 fixed short texts, canonical singleton execution, 2 warmup and 5 measured repetitions; includes tokenizer and host pooling',backends={})
    for backend in ('hf','f32','q8'):
        load_before=os.getloadavg()
        cmd=[sys.executable,str(Path(__file__)), '--hf-child','--source',str(a.source)] if backend=='hf' else [str(a.runner),'[text-embed-benchmark]']
        env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1',ANOFOX_TEXT_EMBED_FIXTURES=str(a.assets),ANOFOX_TEXT_EMBED_MODE=backend)
        # A fresh supervisor per backend avoids cumulative RUSAGE_CHILDREN maxima.
        supervisor = ('import resource,subprocess,sys; subprocess.run(sys.argv[1:],check=True); '
                      'print("PEAK_RSS_KIB=",resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss / '
                      '(1024 if sys.platform == "darwin" else 1))')
        run=subprocess.run([sys.executable,'-c',supervisor,*cmd],env=env,capture_output=True,text=True,check=True)
        (a.stage/(backend+'-benchmark.log')).write_text(run.stdout+run.stderr)
        match=re.search(r'BENCHMARK .*seconds=([\d.e+-]+) records/s=([\d.e+-]+)',run.stdout)
        if not match:raise ValueError('missing benchmark result')
        result['backends'][backend]=dict(seconds=float(match[1]),records_per_second=float(match[2]),peak_rss_kib=int(float(re.search(r'PEAK_RSS_KIB=\s*([\d.]+)',run.stdout)[1])),load_before=load_before,load_after=os.getloadavg())
    write(a.output,result)
if __name__=='__main__':main()
