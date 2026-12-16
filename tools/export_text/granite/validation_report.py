"""Dense validation comparison only. No floor proposals or gate-file access."""
import argparse
import json
import re
import sys
from pathlib import Path
import numpy as np
from granite_reference import HERE, PINS, sha, write
sys.path.insert(0,str(HERE.parent/'e5'))
from phase2_evaluate import score, retrieval


def metrics(predictions, truth):
    result=score(predictions,truth,768)
    vectors={r['record_id']:np.asarray(r['normalized'],dtype=np.float64) for r in predictions['records']}
    catalogue=sorted(truth['catalogue'],key=lambda r:r['material_no'])
    ids=[r['material_no'] for r in catalogue]
    matrix=np.asarray([vectors['cat:'+i] for i in ids])
    for language in ('EN','DE'):
        ranks=[]
        for r in truth['materials']:
            if r['material_no'] and r['language']==language and r['cross_language']!='true':
                order=np.argsort(-(matrix@vectors['mat:'+r['record_id']]),kind='stable')
                ranks.append(int(np.where(order==ids.index(r['material_no']))[0][0])+1)
        result['materials']['same_'+language]=retrieval(ranks)
    return result


def parity(reference, predictions):
    assert len(reference['records'])==len(predictions['records'])
    values=[]
    for a,b in zip(reference['records'],predictions['records']):
        assert a['record_id']==b['record_id']
        x,y=np.asarray(a['normalized']),np.asarray(b['normalized'])
        values.append(float(x@y/(np.linalg.norm(x)*np.linalg.norm(y))))
    return dict(minimum_cosine=min(values),passed=min(values)>=.999,
                token_ids='exact equality required by C++ runner before inference')


def main():
    p=argparse.ArgumentParser();p.add_argument('--stage',type=Path,required=True)
    p.add_argument('--spike',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    if any('heldout' in str(v).lower() for v in (a.stage,a.spike,a.output)) or a.output.name=='gates.json':
        raise ValueError('validation-only report')
    ref=json.loads((a.stage/'validation-hf.json').read_text());truth=ref['truth']
    assert all(r['split']=='validation' for k in ('materials','vendors','pairs') for r in truth[k])
    spike=json.loads((a.spike/'metrics.json').read_text())
    spike_materials=json.loads((a.spike/'materials.json').read_text())
    for k in ('same_EN','same_DE'):
        spike['materials'][k]={m:v['value'] for m,v in spike_materials[k].items()}
        spike['materials'][k]['n']=spike_materials[k]['recall_at_1']['n']
    backends={'hf':ref}
    for b in ('f32','q8'):
        path=a.stage/('validation-'+b+'.json')
        if path.is_file():backends[b]=json.loads(path.read_text())
    scores={b:metrics(v,truth) for b,v in backends.items()}
    rows=[]
    for task in ('materials','vendors','gleif'):
        for cohort,m in scores['hf'][task].items():
            if not isinstance(m,dict):continue
            for metric in ('recall_at_1','recall_at_10','auc'):
                if metric not in m:continue
                rows.append(dict(task=task,cohort=cohort,metric=metric,n=m.get('n',m.get('positive',0)+m.get('negative',0)),
                    spike_hf=spike[task][cohort][metric],**{b:v[task][cohort][metric] for b,v in scores.items()}))
    checks={b:parity(ref,v) for b,v in backends.items() if b!='hf'}
    for b in checks:
        gold=json.loads((a.stage/('goldens-'+b+'.json')).read_text())
        checks[b]['goldens']=parity(json.loads((a.stage/'goldens.json').read_text()),gold)
    q8=None
    if 'q8' in scores:
        drops={f'{r["task"]}.{r["cohort"]}':r['f32']-r['q8'] for r in rows if r['metric']=='recall_at_10'}
        q8=dict(registered=False,recall_at_10_drops=drops,maximum_drop=max(drops.values()),
                passed=checks['q8']['passed'] and checks['q8']['goldens']['passed'] and max(drops.values())<=.005)
    invariance={}
    for b in checks:
        log=(a.stage/('invariance-'+b+'.log')).read_text()
        found=re.search(r'minimum cosine=([0-9.e+-]+)',log)
        assert found and 'All tests passed (240 assertions in 1 test case)' in log
        invariance[b]=dict(assertions=240,passed=True,threads=[1,4,8],row_order='exact',
                          thread_count='exact',composition_cosine_minimum=.99999,
                          observed_minimum_cosine=float(found[1]))
    report=dict(batch_invariance=invariance,source=PINS,scope='round-3 validation only; dense cosine; no floors or release acceptance',
                metrics=scores,rows=rows,parity=checks,q8=q8,
                hashes={str(p):sha(p) for p in [a.stage/'validation-hf.json',a.spike/'metrics.json',a.spike/'materials.json',Path(__file__),HERE/'granite_reference.py',a.stage/'run1/manifest.json'] + [a.stage/(name+'-'+b+'.json') for b in checks for name in ('validation','goldens')] + [a.stage/('invariance-'+b+'.log') for b in checks]})
    write(a.output,report)
    lines=['# Granite dense validation','',report['scope']+'.','',
           '| Task / cohort | Metric | n | Spike HF | HF fp32 | ggml fp32 | Vocabulary q8 |',
           '|---|---|---:|---:|---:|---:|---:|']
    for r in rows:
        lines.append(f'| {r["task"]}.{r["cohort"]} | {r["metric"]} | {r["n"]} | '+
                     ' | '.join(f'{r[k]:.9f}' if k in r else 'not run' for k in ('spike_hf','hf','f32','q8'))+' |')
    lines+=['','All tokenizer IDs are checked against the official tokenizer by the C++ runner.']
    for b,c in checks.items():lines.append(f'{b}: minimum validation cosine {c["minimum_cosine"]:.12f}; golden cosine {c["goldens"]["minimum_cosine"]:.12f}.')
    lines+=['']
    for b in invariance:
        lines.append(f'{b}: batch invariance passes 240 assertions, exact across row order and threads 1/4/8, and cosine >=0.99999 across compositions.')
    lines+=['',f'Vocabulary q8: {"PASS" if q8 and q8["passed"] else "not qualified"}; not registered.',
            'No broader quantization, acceptance run, throughput measurement, floor proposal, or gate edit.']
    a.output.with_suffix('.md').write_text('\n'.join(lines)+'\n')

if __name__=='__main__':main()
