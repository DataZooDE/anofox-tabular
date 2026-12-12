"""Validation-only workloads and quiet-host CPU benchmarks; never opens source splits."""
import argparse
import json
import os
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]

def write(path, data):
    path.write_text(json.dumps(data, indent=2)+'\n')

def prepare(hf, ranks, output):
    rows = json.loads(hf.read_text())['records']
    by_id = {r['id']:r for r in rows}
    ranking = json.loads(ranks.read_text())
    selected = []
    for language in ('EN','DE'):
        row = next(r for r in rows if r['task']=='materials' and r['cohort']==language)
        query = row['id'].split(':')[0]
        selected.append((query, language))
    for k in (10,50):
        batches=[]
        for query, language in selected:
            pairs=[by_id[query+':'+c] for c in ranking[query][:k]]
            for start in range(0,k,8):
                batch=pairs[start:start+8];length=max(len(r['encoding']['input_ids']) for r in batch)
                inputs={}
                for name,pad in [('input_ids',1),('attention_mask',0),('token_type_ids',0)]:
                    values=[r['encoding'][name]+[pad]*(length-len(r['encoding'][name])) for r in batch]
                    inputs[name]={'shape':[len(batch),length],'data':sum(values,[])}
                batches.append({'inputs':inputs,'logits':[r['logit'] for r in batch]})
        write(output/f'k{k}.json',{'split':'validation','queries':selected,'k':k,'batch_size':8,'batches':batches})

def hf_worker(source, fixture, output, threads):
    import torch
    from transformers import AutoModelForSequenceClassification
    torch.set_num_threads(threads)
    model=AutoModelForSequenceClassification.from_pretrained(source,local_files_only=True,attn_implementation="eager").float().eval()
    data=json.loads(fixture.read_text())
    batches=[{n:torch.tensor(x['data'],dtype=torch.long).reshape(x['shape']) for n,x in b['inputs'].items()} for b in data['batches']]
    seconds=[];error=0.
    with torch.inference_mode():
        for i in range(7):
            start=time.perf_counter()
            actual=[model(**b).logits.flatten().tolist() for b in batches]
            elapsed=time.perf_counter()-start
            if i>=2:seconds.append(elapsed)
            error=max(error,max(abs(a-e) for out,b in zip(actual,data['batches']) for a,e in zip(out,b['logits'])))
    assert error<=.001,error
    status=Path('/proc/self/status').read_text()
    rss=int(next(line.split()[1] for line in status.splitlines() if line.startswith('VmHWM:')))*1024
    write(output,dict(seconds=seconds,max_logit_error=error,peak_rss_bytes=rss))

def busy():
    fields=list(map(int,Path('/proc/stat').read_text().splitlines()[0].split()[1:8]))
    return (sum(fields)-fields[3]-fields[4])/os.sysconf('SC_CLK_TCK')

def child_cpu(pid):
    try:
        fields=Path(f'/proc/{pid}/stat').read_text().rsplit(')',1)[1].split()
        return (int(fields[11])+int(fields[12]))/os.sysconf('SC_CLK_TCK')
    except FileNotFoundError:return None

def run_quiet(command, env, log, max_wait=3600):
    deadline=time.monotonic()+max_wait
    while time.monotonic()<deadline:
        before=busy();start=time.monotonic();time.sleep(10)
        ambient=(busy()-before)/(time.monotonic()-start);load=os.getloadavg()
        if ambient>2 or load[0]>4:
            print(f'Waiting for quiet host: ambient={ambient:.2f} cores, load1={load[0]:.2f}',flush=True)
            continue
        start=time.monotonic();before=busy();last_cpu=0.
        with log.open('w') as stream:
            proc=subprocess.Popen(command,env=env,stdout=stream,stderr=subprocess.STDOUT)
            while proc.poll() is None:
                current=child_cpu(proc.pid)
                if current is not None:last_cpu=current
                time.sleep(.25)
        wall=time.monotonic()-start
        background=max(0,(busy()-before-last_cpu)/wall)
        if proc.returncode:raise RuntimeError(f'Benchmark failed; see {log}')
        if background>2:
            print(f'Discarding contended run: background={background:.2f} cores',flush=True)
            continue
        return dict(load_before=list(load),ambient_cores_before=ambient,background_cores_during=background,wall_seconds=wall,criterion='10s ambient <=2 busy cores and load1 <=4; mean background during run <=2 cores')
    raise TimeoutError('Host did not become quiet; no throughput claim')

def main():
    p=argparse.ArgumentParser();p.add_argument('action',choices=['prepare','hf','run']);p.add_argument('--output',type=Path,required=True);p.add_argument('--source',type=Path);p.add_argument('--assets',type=Path);p.add_argument('--hf',type=Path);p.add_argument('--ranks',type=Path);p.add_argument('--fixture',type=Path);p.add_argument('--threads',type=int,default=4);a=p.parse_args()
    if a.action=='prepare':
        a.output.mkdir(parents=True,exist_ok=True);prepare(a.hf,a.ranks,a.output);return
    if a.action=='hf':hf_worker(a.source,a.fixture,a.output,a.threads);return
    results=[]
    cpu=next(line.split(':',1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines() if line.startswith('model name'))
    for mode in ('f32','q8','hf'):
        for threads in (4,16):
            for k in (10,50):
                output=a.output/f'{mode}-{threads}-k{k}.json';fixture=a.output/f'k{k}.json'
                env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1')
                if mode=='hf':command=[sys.executable,str(Path(__file__).resolve()),'hf','--source',str(a.source),'--fixture',str(fixture),'--threads',str(threads),'--output',str(output)]
                else:
                    env.update(ANOFOX_TEXT_MATCH_FIXTURES=str(a.assets),ANOFOX_TEXT_MATCH_GOLDENS=str(fixture),ANOFOX_TEXT_MATCH_OUTPUT=str(output),ANOFOX_TEXT_MATCH_THREADS=str(threads),ANOFOX_TEXT_MATCH_MODE=mode)
                    command=[str(ROOT/'build/release/test/unittest'),'[text-match-benchmark]']
                host=run_quiet(command,env,output.with_suffix('.log'))
                measured=json.loads(output.read_text());n=len(json.loads(fixture.read_text())['queries']);median=statistics.median(measured['seconds'])/n
                result=dict(engine=mode,threads=threads,k=k,seconds_per_row=median,pairs_per_second=k/median,host=host,**measured);results.append(result)
                write(a.output/'results.json',dict(cpu=cpu,logical_cpus=os.cpu_count(),pytorch_attention='eager',indicative=True,batch_size=8,warmups=2,repeats=5,scope='pretokenized reranking only; excludes model load, E5 retrieval and SQL',results=results))
                print(f'{mode} threads={threads} k={k}: {median:.4f}s/row',flush=True)
if __name__=='__main__':main()
