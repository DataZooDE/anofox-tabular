"""Publish measurements or explicit skips under the owner's load1 <4 policy."""
import argparse
import hashlib
import json
from pathlib import Path

p=argparse.ArgumentParser();p.add_argument('--benchmark',type=Path,required=True);p.add_argument('--manifest',type=Path,required=True);p.add_argument('--decision',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
report=json.loads((a.benchmark/'results.json').read_text());decision=json.loads(a.decision.read_text())
modes=('f32','q8_vocab','hf') if decision['accepted'] else ('f32','hf')
assert {(r['engine'],r['threads'],r['k']) for r in report['results']}=={(e,t,k) for e in modes for t in (4,16) for k in (10,50)}
for r in report['results']:
    if not r['host']['skipped']:assert r['host']['load_before'][0]<4
manifest=json.loads(a.manifest.read_text())
report['artifact_hashes']={n:manifest['files'][n]['sha256'] for n in ('graph.onnx','f32.safetensors')}
if decision['accepted']:report['vocabulary_q8_artifact']=decision['artifact']
report['fixture_hashes']={str(k):hashlib.sha256((a.benchmark/f'k{k}.json').read_bytes()).hexdigest() for k in (10,50)}
report['queries']=json.loads((a.benchmark/'k50.json').read_text())['queries']
report['fixture_split']='validation'
report['skipped_trials']=sum(r['host']['skipped'] for r in report['results'])
a.output.mkdir(parents=True,exist_ok=True);(a.output/'throughput.json').write_text(json.dumps(report,indent=2)+'\n')
s='# BGE-large CPU cost\n\n'
s+=f"Host: {report['cpu']}, {report['logical_cpus']} logical CPUs. Owner policy: start only when host load1 <4; otherwise record the skip. Measurements, when available, are indicative.\n\n"
s+='Only validation queries I0001 (EN) and I0002 (DE) are used; heldout2 is never re-scored for benchmarking. Top-10/top-50 E5 candidates, batches of eight, two warmups and five repeats. Per-row cost is median total duration divided by two queries. Timings exclude E5 retrieval, SQL, tokenization and model loading; RSS includes process/model initialization. PyTorch uses fp32 eager attention.\n\n'
s+='| Engine | Threads | k | ms/row | Pairs/s | Peak RSS MiB | Load1 before | Result |\n|---|---:|---:|---:|---:|---:|---:|---|\n'
for r in report['results']:
    name={'f32':'ggml fp32','q8_vocab':'ggml vocabulary q8','hf':'PyTorch fp32'}[r['engine']]
    if r['host']['skipped']:values='— | — | —';verdict='SKIP: load1 ≥4'
    else:
        values=f"{r['seconds_per_row']*1000:.2f} | {r['pairs_per_second']:.2f} | {r['peak_rss_bytes']/1048576:.1f}";verdict='measured'
    s+=f"| {name} | {r['threads']} | {r['k']} | {values} | {r['host']['load_before'][0]:.2f} | {verdict} |\n"
s+=f"\nSkipped {report['skipped_trials']}/{len(report['results'])} trials. No cost or RSS estimate is substituted for a skipped measurement.\n"
s+='\nThe frozen quality floors use top-50. Top-10 is a cost comparison, not a quality acceptance claim. The planned mapping interface is `top_k := 50`, `rerank := true|false`; disabling reranking removes reranker work but leaves embedding/retrieval and SQL costs. Only accepted precision candidates are benchmarked.\n'
(a.output/'throughput.md').write_text(s);print(s)
