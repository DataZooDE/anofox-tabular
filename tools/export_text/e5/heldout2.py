"""Render historical heldout2 evidence only; no inference or evaluation is permitted here."""
import argparse
import json
from pathlib import Path
import numpy as np
from e5_common import ROOT
from phase2_evaluate import metric_values
GATE_COMMIT = '9ad716c'
USED = ('materials_catalogue.csv', 'materials_messy_heldout2.csv', 'vendors_heldout2.csv', 'vendors_heldout2_truth.csv', 'gleif_de_pairs_heldout2.csv')
def floor_verdict(metrics, gate):
    values = {backend: metric_values(m) for backend, m in metrics.items()}
    floors = {}
    for name, floor in gate['floors'].items():
        checks = {backend: dict(value=v.get(name), passed=name in v and v[name]+1e-12 >= floor)
                  for backend, v in values.items()}
        floors[name] = dict(floor=floor, backends=checks, hf_also_fails=not checks['hf']['passed'])
    return floors


def compare_vectors(left, right):
    a = {r['record_id']: np.asarray(r['normalized'], dtype=np.float64) for r in left['records']}
    b = {r['record_id']: np.asarray(r['normalized'], dtype=np.float64) for r in right['records']}
    if a.keys() != b.keys(): raise ValueError('Vector coverage mismatch')
    return min(float(v@b[k]/np.linalg.norm(v)/np.linalg.norm(b[k])) for k, v in a.items())


def render(report):
    path = ROOT/'bench/text/embed-phase2-results.md'
    heading = '\n## Heldout2 — single final evaluation\n'
    previous = path.read_text().split(heading)[0]
    lines = [heading, f"Frozen gates: `{GATE_COMMIT}`; fixture origin/main: `{report['fixture_commit']}`.",
             'Each model/backend ran once. No floors, feature definitions or model settings were tuned.',
             'HF is the same Sentence Transformers fp32 eager reference used for validation.', '',
             '| Model | Backend | Materials R@1 | R@10 | R@50 | Vendor R@1 | GLEIF AUC | Verdict |',
             '|---|---|---:|---:|---:|---:|---:|---|']
    for model, result in report['models'].items():
        for backend, m in result['metrics'].items():
            mat=m['materials']['all']; vendor=m['vendors']['all']; auc=m['gleif']['all']['auc']
            lines.append(f"| {model} | {backend} | {mat['recall_at_1']:.6f} | {mat['recall_at_10']:.6f} | {mat['recall_at_50']:.6f} | {vendor['recall_at_1']:.6f} | {auc:.6f} | {'PASS' if result['passed'][backend] else 'FAIL'} |")
    for model, result in report['models'].items():
        lines += ['', f"### {model}: every frozen floor", '',
                  '| Metric | Floor | HF | fp32 | q8 | HF also fails? |', '|---|---:|---|---|---|---|']
        for name, entry in result['floors'].items():
            cells=[]
            for backend in ('hf','f32','q8'):
                c=entry['backends'][backend]
                cells.append(f"{c['value']:.6f} {'PASS' if c['passed'] else 'FAIL'}" if c['value'] is not None else 'MISSING / FAIL')
            lines.append('| '+name+' | '+str(entry['floor'])+' | '+' | '.join(cells)+' | '+('yes' if entry['hf_also_fails'] else 'no')+' |')
        lines += ['', f"Minimum cosine fp32/HF: {result['parity']['f32_vs_hf']:.12f}; q8/HF: {result['parity']['q8_vs_hf']:.12f}; q8/fp32: {result['parity']['q8_vs_f32']:.12f}.",
                  f"Maximum per-cohort q8 recall@10 drop versus fp32: {result['q8_max_recall_at_10_drop']:.6f}.",
                  'Q8 shipping verdict: '+('passes these heldout2 gates; no registry/publication change made.' if result['passed']['q8'] else '**not eligible: one or more frozen gates failed**.')]
    lines += ['', '### Input SHA-256', '', '| File | SHA-256 | Used for embedding metrics? |', '|---|---|---|']
    for name, digest in report['data_sha256'].items():
        lines.append(f"| {name} | `{digest}` | {'yes' if name in USED else 'no; provenance hash only'} |")
    lines += ['', '### Post-evaluation throughput', '']
    for model in ('small','base'):
        p=ROOT/f'bench/text/embed-heldout2-benchmark-{model}.json'
        if not p.exists():
            lines.append(f'{model}: pending quiet-host check.');continue
        b=json.loads(p.read_text())
        lines.append(f"{model}: **{b['status']}**; host load (1/5/15 minutes): {b['load_before']}. {b.get('skip_reason') or ''}")
        for run in b['runs']:
            lines.append(f"- {run['composition']}, {run['threads']} requested/{run['execution_threads']} actual threads: {run['records_per_second']:.2f} records/s; peak RSS {run['peak_rss_kib']/1024:.1f} MiB (indicative).")
    path.write_text(previous+'\n'.join(lines)+'\n')


def main():
    p=argparse.ArgumentParser();p.add_argument('--render',action='store_true',required=True);p.add_argument('--stage',type=Path)
    p.parse_args()
    render(json.loads((ROOT/'bench/text/embed-heldout2.json').read_text()))
if __name__=='__main__':main()
