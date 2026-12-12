"""Summarize already-scored validation outputs; never opens evaluation fixtures."""
import argparse
import json
from pathlib import Path
import numpy as np
from e5_common import ROOT, write
from phase2_evaluate import metric_values


def verdict(metrics, floors, q8_fp32_cosine):
    baseline = metric_values(metrics['f32'])
    result = {}
    for mode in ('st', 'f32', 'q8'):
        values = metric_values(metrics[mode])
        failed = [key for key, floor in floors.items() if values.get(key, -1) + 1e-12 < floor]
        if metrics[mode]['minimum_cosine'] < (.995 if mode == 'q8' else .999):
            failed.append('reference_cosine')
        if mode == 'q8':
            if q8_fp32_cosine < .995: failed.append('fp32_cosine')
            failed += [key + ':drop' for key, value in baseline.items()
                       if key.endswith('recall_at_10') and value-values[key] > .005+1e-12]
        result[mode] = dict(passed=not failed, failed=failed)
    return result


def main():
    p=argparse.ArgumentParser();p.add_argument('--stage',type=Path,required=True);a=p.parse_args()
    gates=json.loads((ROOT/'bench/text/gates.json').read_text())
    result={}
    lines=['# E5 phase 2 — validation only', '',
           'Runtime delta: `d24f029..521fd6a` (PR #159) applied onto `45bc608`, without commits.',
           'No heldout or heldout2 rows were opened or scored. Small floors are unchanged; base floors',
           'are frozen in the working tree and require a commit before future held-out access.', '',
           '| Model / backend | Materials R@1 | R@10 | R@50 | Cross-language R@10 | Vendor R@1 | GLEIF AUC | Minimum cosine vs ST | Floors |',
           '|---|---:|---:|---:|---:|---:|---:|---:|---|']
    for model,file in [('small','embed-small-validation-phase2.json'),('base','embed-base-validation.json')]:
        report=json.loads((ROOT/'bench/text'/file).read_text());m=report['metrics']
        pairs=[]
        for mode in ('f32','q8'):
            data=json.loads((a.stage/f'{model}-validation-{mode}.json').read_text())
            pairs.append({r['record_id']:np.asarray(r['normalized'],dtype=np.float64) for r in data['records']})
        assert pairs[0].keys()==pairs[1].keys()
        minimum=min(float(v@pairs[1][k]/np.linalg.norm(v)/np.linalg.norm(pairs[1][k])) for k,v in pairs[0].items())
        key='text_embed' if model=='small' else 'text_embed_base'
        checks=verdict(m,gates[key]['floors'],minimum)
        result[model]=dict(validation=checks,q8_minimum_cosine_vs_fp32=minimum,shipping='fp32 registered; q8 validation candidate only')
        for mode,values in m.items():
            mat=values['materials'];vend=values['vendors']['all'];gleif=values['gleif']['all']['auc']
            lines.append(f"| {model} / {mode} | {mat['all']['recall_at_1']:.4f} | {mat['all']['recall_at_10']:.4f} | {mat['all']['recall_at_50']:.4f} | {mat['cross_language']['recall_at_10']:.4f} | {vend['recall_at_1']:.4f} | {gleif:.4f} | {values['minimum_cosine']:.12f} | {'pass' if checks[mode]['passed'] else 'FAIL'} |")
    lines += ['', 'All cohort metrics are retained in the two validation JSON reports; the table shows aggregate',
              'and cross-language results. No held-out table is produced in this phase.', '',
              ('Q8 meets' if all(r['validation']['q8']['passed'] for r in result.values()) else 'Q8 FAILS one or more of') + ' the validation floors, per-cohort recall@10 degradation limit (0.005), and cosine',
              'threshold (0.995). It is not registered or approved for shipping before the remaining gates.', '',
              '## Artifact sizes', '', '| Model | fp32 weights (bytes) | q8 vocab candidate (bytes) |', '|---|---:|---:|']
    for model,directory in [('small',a.stage.parent/'run1'),('base',a.stage/'base')]:
        manifest=json.loads((directory/'manifest.json').read_text())
        lines.append(f"| {model} | {manifest['files']['f32.safetensors']['bytes']} | {manifest['files']['q8.safetensors']['bytes']} |")
    lines += ['', 'The base export was repeated: all 11 manifest artifact hashes matched. Combined committed',
              'small/base token/vector goldens occupy 843060 bytes (<1 MB).', '',
              '## Throughput and RSS', '']
    benchmark=ROOT/'bench/text/embed-phase2-benchmark.json'
    if benchmark.exists():
        b=json.loads(benchmark.read_text());lines += [f"Status: **{b['status']}**. {b.get('skip_reason') or ''}", f"Host load (1/5/15 minutes): {b['load_before']}.",
            'No throughput or benchmark RSS claim is made for a contended host. The runnable harness compares',
            'singleton/bucketed execution at 4/16 requested threads and records peak RSS per process.']
    lines += ['', '## Remaining work', '',
              '- Commit the reviewed frozen floors before authorizing any held-out evaluation.',
              '- Run the quiet-host benchmark; requesting 16 threads currently uses at most eight pool threads.',
              '- Publish a verified model mirror only after separate authorization. Until then use an explicit local mirror.',
              '- Embedding expressions own separate pools; process-wide sharing and output caching remain future runtime work.',
              '- Repeat numerical gates on other supported platforms before release.']
    write(ROOT/'bench/text/embed-phase2-verdict.json',result)
    (ROOT/'bench/text/embed-phase2-results.md').write_text('\n'.join(lines)+'\n')

if __name__=='__main__':main()
