"""CPU benchmark: eight validation notes, batch one, four threads, 2 warm + 5 timed per note."""
import argparse
import json
from pathlib import Path
import resource
import time
import torch
from reference import load, windows, merge, write
p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--goldens',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
m=load(a.source);records=json.loads(a.goldens.read_text())['records'];elapsed=0.;n=0
with torch.inference_mode():
    for r in records:
        for repeat in range(7):
            start=time.perf_counter();spans=[]
            for offset,text in windows(m,r['text'],r['labels']):
                raw=m.batch_extract_entities([text],r['labels'],batch_size=1,threshold=.5,include_spans=True,include_confidence=True)[0]['entities']
                spans.extend(dict(label=l,start=len(text[:s['start']].encode())+offset,end=len(text[:s['end']].encode())+offset,score=s['confidence']) for l,ss in raw.items() for s in ss)
            merge(spans)
            if repeat>=2:elapsed+=time.perf_counter()-start;n+=1
write(a.output,dict(backend='pytorch_cpu',threads=4,notes=n,seconds=elapsed,notes_per_second=n/elapsed,peak_rss_kib=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss))
