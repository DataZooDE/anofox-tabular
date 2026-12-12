"""Publish accepted quiet-host measurements; no inference or fixture sampling."""
import argparse
import hashlib
import json
from pathlib import Path

p=argparse.ArgumentParser()
p.add_argument('--benchmark',type=Path,required=True)
p.add_argument('--manifest',type=Path,required=True)
p.add_argument('--output',type=Path,required=True)
a=p.parse_args()
report=json.loads((a.benchmark/'results.json').read_text())
assert len(report['results'])==12,'all engines, thread counts and k values are required'
assert {(r['engine'],r['threads'],r['k']) for r in report['results']}=={(e,t,k) for e in ('f32','q8','hf') for t in (4,16) for k in (10,50)}
for r in report['results']:
    assert r['host']['ambient_cores_before']<=2
    assert r['host']['load_before'][0]<=4
    assert r['host']['background_cores_during']<=2
manifest=json.loads(a.manifest.read_text())
report['artifact_hashes']={n:manifest['files'][n]['sha256'] for n in ('graph.onnx','f32.safetensors','q8.safetensors')}
report['fixture_hashes']={str(k):hashlib.sha256((a.benchmark/f'k{k}.json').read_bytes()).hexdigest() for k in (10,50)}
report['queries']=json.loads((a.benchmark/'k50.json').read_text())['queries']
a.output.mkdir(parents=True,exist_ok=True)
(a.output/'throughput.json').write_text(json.dumps(report,indent=2)+'\n')
s='# BGE-large indicative CPU cost\n\n'
s+=f"Host: {report['cpu']}, {report['logical_cpus']} logical CPUs. These are quiet-host measurements under the recorded criterion, not a production latency guarantee.\n\n"
s+='Two validation queries (I0001 EN, I0002 DE), their E5 top-10/top-50 candidates, batches of eight, two warmups and five repeats. Per-row cost is median total duration divided by two queries. Inputs are pretokenized; timings exclude E5 retrieval, SQL, tokenizer work and model loading. Peak RSS includes process/model initialization. PyTorch uses fp32 eager attention, matching the HF oracle.\n\n'
s+='| Engine | Threads | k=10 ms/row | k=50 ms/row | k=50 pairs/s | Peak RSS MiB |\n|---|---:|---:|---:|---:|---:|\n'
lookup={(r['engine'],r['threads'],r['k']):r for r in report['results']}
for engine in ('f32','q8','hf'):
    for threads in (4,16):
        x,y=(lookup[engine,threads,k] for k in (10,50))
        name={'f32':'ggml fp32','q8':'ggml q8 (rejected)','hf':'PyTorch fp32'}[engine]
        s+=f"| {name} | {threads} | {x['seconds_per_row']*1000:.2f} | {y['seconds_per_row']*1000:.2f} | {y['pairs_per_second']:.2f} | {max(x['peak_rss_bytes'],y['peak_rss_bytes'])/1048576:.1f} |\n"
loads=[r['host']['load_before'][0] for r in report['results']]
ambient=max(r['host']['ambient_cores_before'] for r in report['results'])
background=max(r['host']['background_cores_during'] for r in report['results'])
s+=f'\nAccepted load1 range: {min(loads):.2f}–{max(loads):.2f}; maximum ambient CPU before a run: {ambient:.2f} cores; maximum mean background CPU during a run: {background:.2f} cores. Each run required ten seconds with ambient CPU ≤2 cores and load1 ≤4, and mean background CPU during the run ≤2 cores. Contended runs were discarded.\n'
s+='\nOnly fp32 passes parity. q8 quantizes compatible Linear and word-embedding weights and is rejected regardless of speed. The quality floors apply to top-50; top-10 timings do not establish quality acceptance. The future mapping interface uses `top_k := 50` and `rerank := true|false`. Disabling reranking removes the measured reranker work; E5 and SQL costs still remain.\n'
(a.output/'throughput.md').write_text(s)
print(s)
