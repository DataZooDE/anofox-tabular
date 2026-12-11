"""Run one benchmark/evaluation process and record its Unix peak RSS (Linux KiB)."""
import argparse
import json
from pathlib import Path
import resource
import subprocess
import time
p=argparse.ArgumentParser();p.add_argument('--output',type=Path,required=True);p.add_argument('command',nargs=argparse.REMAINDER);a=p.parse_args()
if not a.command:p.error('a command is required')
start=time.perf_counter();result=subprocess.run(a.command)
usage=resource.getrusage(resource.RUSAGE_CHILDREN)
a.output.write_text(json.dumps(dict(returncode=result.returncode,wall_seconds=time.perf_counter()-start,peak_rss_kib=usage.ru_maxrss))+'\n')
raise SystemExit(result.returncode)
