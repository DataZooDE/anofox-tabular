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
    if (ROOT/'bench/text/embed-heldout2.json').exists():
        raise ValueError('Historical heldout2 report exists; use heldout2.py --render, never overwrite its verdicts')
    gates=json.loads((ROOT/'bench/text/gates.json').read_text())
    report=json.loads((ROOT/'bench/text/embed-small-validation-phase2.json').read_text())
    predictions=[json.loads((a.stage/f'small-validation-{mode}.json').read_text()) for mode in ('f32','q8')]
    vectors=[{r['record_id']:np.asarray(r['normalized'],dtype=np.float64) for r in p['records']} for p in predictions]
    assert vectors[0].keys()==vectors[1].keys()
    cosine=min(float(v@vectors[1][k]/np.linalg.norm(v)/np.linalg.norm(vectors[1][k])) for k,v in vectors[0].items())
    write(ROOT/'bench/text/embed-phase2-verdict.json',{'small':dict(validation=verdict(report['metrics'],gates['text_embed']['floors'],cosine),q8_minimum_cosine_vs_fp32=cosine)})
if __name__=='__main__':main()
