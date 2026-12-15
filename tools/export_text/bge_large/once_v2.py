"""Future one-shot v2 workflow. Requires a gate commit and separate owner go.

This entry point is not run while the reserved split is closed. No auto-discovery.
Every stage verifies the committed gate before opening any evaluation input.
"""
import argparse
import csv
import json
import os
import re
import subprocess
from pathlib import Path
# Set library budgets before importing NumPy/sklearn/PyTorch.
for variable in ('OMP_NUM_THREADS','OPENBLAS_NUM_THREADS','MKL_NUM_THREADS'):
    os.environ[variable]='4'
os.environ['TOKENIZERS_PARALLELISM']='false'
from assessment import ROOT,enrich_vendors
from checkpoint import Checkpoints,atomic_json
from gate_v2 import attach_groups,assess_v2,parity
from pair_inputs import identity_pairs,embedding_feed,overlap_counts
from reference import sha


def frozen_gate(commit,authorized):
    if not authorized:raise PermissionError('Separate owner go required; reserved split stays closed')
    if not commit:raise PermissionError('Commit the proposed gate before accessing the reserved split')
    if not re.fullmatch(r'[0-9a-fA-F]{7,40}',commit):raise ValueError('Use an immutable commit ID, not a branch or tag')
    frozen=json.loads(subprocess.check_output(['git','show',commit+':bench/text/gates.json'],cwd=ROOT,text=True))['text_match_v2']
    current=json.loads((ROOT/'bench/text/gates.json').read_text())['text_match_v2']
    if current!=frozen:raise ValueError('Worktree gate differs from freeze commit')
    return frozen


def preparation_incident():
    files=['tools/export_text/bge_large/'+name for name in
           ('gate_v2.py','once_v2.py','tests/test_gate_v2.py','prepare-incident.md','README.md')]
    subprocess.check_output(['git','ls-files','--error-unmatch','--',*files],cwd=ROOT,text=True)
    subprocess.run(['git','diff','--quiet','HEAD','--',*files],cwd=ROOT,check=True)
    commit=subprocess.check_output(['git','log','-1','--format=%H','--',files[0]],cwd=ROOT,text=True).strip()
    return dict(note=Path(__file__).with_name('prepare-incident.md').read_text(),fix_commit=commit,
                fix_diff=subprocess.check_output(['git','show','--format=fuller',commit,'--',*files],cwd=ROOT,text=True))


def prepare(a,gate):
    keys=('catalogue','materials','cases','spec_truth','vendors','truth','hard','gleif')
    for key in keys:
        path=getattr(a,key)
        if path is None:raise ValueError('Missing explicit --'+key.replace('_','-'))
        if key!='catalogue' and gate['split'] not in path.name:raise ValueError('Wrong split filename')
        if key=='catalogue' and path.name!='materials_catalogue.csv':raise ValueError('Only shared unlabelled catalogue allowed')
    incident=preparation_incident()
    a.directory.mkdir(parents=True,exist_ok=True)
    plan=dict(gate=gate,freeze_commit=a.freeze_commit,preparation_incident=incident,files={key:sha(getattr(a,key)) for key in keys})
    store=Checkpoints(a.directory,'prepare',plan)
    if (a.directory/'inputs.json').exists():raise FileExistsError('Use the saved prepared inputs')
    data={}
    for key in keys:
        with getattr(a,key).open(newline='') as f:data[key]=list(csv.DictReader(f))
    for key in ('materials','vendors','hard','gleif'):
        if not data[key] or any(r['split']!=gate['split'] for r in data[key]):raise ValueError('Wrong row split: '+key)
    data['materials']=attach_groups(data['materials'],data['cases'],data['spec_truth'])
    pairs=identity_pairs(data['vendors'],data['truth'],data['hard'],data['gleif']);enrich_vendors(pairs,data['vendors'])
    atomic_json(a.directory/'inputs.json',dict(split=gate['split'],catalogue=data['catalogue'],materials=data['materials'],identity_pairs=pairs,
        embedding_feed=embedding_feed(data['catalogue'],data['materials'],data['vendors'],data['gleif']),
        gleif_zero_overlap_counts=overlap_counts(data['gleif']),no_match_materials=sum(not r['material_no'] for r in data['materials'])))
    atomic_json(a.directory/'provenance.json',plan)
    atomic_json(a.directory/'preparation-incident.json',incident);store.close()


def ggml(a,gate):
    if (a.directory/'ggml.exit.json').exists():raise FileExistsError('Use completed raw output; do not score again')
    plan=dict(gate=gate,freeze_commit=a.freeze_commit,inputs=sha(a.directory/'hf.json'),binary=sha(ROOT/'build/release/test/unittest'),
              artifacts={name:sha(a.assets/name) for name in ('graph.onnx','f32.safetensors','f32.map.json','tokenizer.json')},threads=8,batch_size=16)
    store=Checkpoints(a.directory,'ggml',plan)
    env=dict(os.environ,OMP_NUM_THREADS='8',OPENBLAS_NUM_THREADS='1',MKL_NUM_THREADS='1',DATAZOO_DISABLE_TELEMETRY='1',
        ANOFOX_TEXT_MATCH_FIXTURES=str(a.assets),ANOFOX_TEXT_MATCH_GOLDENS=str(a.directory/'hf.json'),
        ANOFOX_TEXT_MATCH_OUTPUT=str(a.directory/'ggml.json'),ANOFOX_TEXT_MATCH_MODE='f32',ANOFOX_TEXT_MATCH_THREADS='8',
        ANOFOX_TEXT_MATCH_BATCH='16',ANOFOX_TEXT_MATCH_CHECKPOINTS=str(store.path))
    with (a.directory/'ggml.log').open('a') as log:
        result=subprocess.run([str(ROOT/'build/release/test/unittest'),'[text-match-evaluate]'],env=env,stdout=log,stderr=subprocess.STDOUT,pass_fds=(store.lock.fileno(),))
    store.close()
    # Native runner retains the original strict ranking assertion. Full saved
    # outputs are assessed below using v2; a native failure is never hidden.
    if not (a.directory/'ggml.json').exists():raise RuntimeError('No complete output; inspect log before resuming')
    atomic_json(a.directory/'ggml.exit.json',dict(exit_code=result.returncode,plan=plan,output_sha256=sha(a.directory/'ggml.json'),
        native_rule='original strict ranking; v2 near-tie assessment is separate'))


def report(a,gate):
    inputs=json.loads((a.directory/'inputs.json').read_text());hf=json.loads((a.directory/'hf.json').read_text());actual=json.loads((a.directory/'ggml.json').read_text())
    if inputs['split']!=gate['split'] or hf['split']!=gate['split']:raise ValueError('Wrong split')
    if [r['id'] for r in hf['records']]!=[r['id'] for r in actual['records']]:raise ValueError('Incomplete/mismatched output')
    scores=[r['score'] for r in actual['records']];reference=[r['score'] for r in hf['records']]
    incident=json.loads((a.directory/'provenance.json').read_text()).get('preparation_incident')
    quality=assess_v2(hf['records'],scores,gate);oracle=assess_v2(hf['records'],reference,gate)
    comparison=parity(hf['records'],scores,gate['parity']['max_score_error'],gate['parity']['max_hf_score_gap_for_swaps'])
    result=dict(gate='text_match_v2',split=gate['split'],freeze_commit=a.freeze_commit,proposed_gate=gate,
        ggml=quality,hf=oracle,parity=comparison,passed=quality['all_gates_pass'] and comparison['passed'],
        zero_overlap_counts=inputs['gleif_zero_overlap_counts'],no_match_materials_excluded=inputs['no_match_materials'],
        provenance=json.loads((a.directory/'provenance.json').read_text()),preparation_incident=incident,
        native_execution=json.loads((a.directory/'ggml.exit.json').read_text()),
        attempts={name:[json.loads(line) for line in (a.directory/(name+'.attempts.jsonl')).read_text().splitlines()] for name in ('prepare','e5','hf-bge','ggml')},
        start_markers={name:json.loads((a.directory/(name+'.started')).read_text()) for name in ('prepare','e5','hf-bge','ggml')},
        evidence_hashes={name:sha(a.directory/name) for name in ('inputs.json','pairs.json','e5-vectors.npy','e5-rankings.json','hf.json','ggml.json')})
    atomic_json(a.directory/'report-v2.json',result)
    lines=[f"# text_match_v2: {'PASS' if result['passed'] else 'FAIL'}",'',
        'Frozen commit: `'+a.freeze_commit+'`. One-shot fp32 evaluation; material retrieval is a diagnostic, not catalogue mapping.',
        '', '| Floor | n | ggml | HF | Minimum | ggml pass | HF pass |','|---|---:|---:|---:|---:|---|---|']
    oracle_by_name={g['metric']:g for g in oracle['gates']}
    for g in quality['gates']:
        h=oracle_by_name[g['metric']]
        lines.append(f"| {g['metric']} | {g['n']} | {g['value']} | {h['value']} | {g['floor']} | {g['passed']} | {h['passed']} |")
    lines+=['','## Cross-language diagnostics (not gated)','','| Group | Direction | n | ggml top-1 | HF top-1 | Candidate recall@50 |','|---|---|---:|---:|---:|---:|']
    for group in quality['materials']:
        for lang,direction in [('EN','EN→DE'),('DE','DE→EN')]:
            m=quality['materials'][group]['cross'].get(lang,{})
            h=oracle['materials'][group]['cross'].get(lang,{})
            lines.append(f"| {group} | {direction} | {m.get('n',0)} | {m.get('top1')} | {h.get('top1')} | {m.get('candidate_recall')} |")
    lines+=['',f"Parity: {comparison['passed']}; max score error {comparison['max_score_error']}; identical first hits {comparison['identical_first_hits']}/{comparison['queries']}; disallowed inversions {len(comparison['disallowed_inversions'])}.",
        '', 'GLEIF rename/all-pairs AUC, overlap counts, unavailable vendor cohorts, both backends and audit evidence are retained in report-v2.json. No historical gate or verdict is modified.']
    if incident:
        lines+=['','## Preparation incident','',incident['note'],'',
                'Fix commit: `'+incident['fix_commit']+'`.','', '```diff',incident['fix_diff'],'```']
    (a.directory/'report-v2.md').write_text('\n'.join(lines)+'\n')
    # Do not modify the original gate or any historic report.
    print(json.dumps(dict(passed=result['passed'],parity=comparison,failed=[g for g in quality['gates'] if not g['passed']]),indent=2))


def main():
    p=argparse.ArgumentParser();p.add_argument('action',choices=['prepare','candidates','hf','ggml','report']);p.add_argument('--directory',type=Path,required=True)
    p.add_argument('--freeze-commit',required=True);p.add_argument('--authorize-once',action='store_true',help='Only after separate owner go')
    for key in ('catalogue','materials','cases','spec_truth','vendors','truth','hard','gleif','source','assets'):p.add_argument('--'+key.replace('_','-'),type=Path)
    a=p.parse_args();gate=frozen_gate(a.freeze_commit,a.authorize_once)
    a.freeze_commit=subprocess.check_output(['git','rev-parse','--verify',a.freeze_commit+'^{commit}'],cwd=ROOT,text=True).strip()
    if a.action=='prepare':prepare(a,gate);return
    provenance=json.loads((a.directory/'provenance.json').read_text())
    if provenance['gate']!=gate or provenance['freeze_commit']!=a.freeze_commit:raise ValueError('Evaluation freeze mismatch')
    if a.action in ('candidates','hf'):
        from once_reference import candidates,hf
        (candidates if a.action=='candidates' else hf)(a.source,a.directory,expected_split=gate['split'])
    elif a.action=='ggml':ggml(a,gate)
    else:report(a,gate)

if __name__=='__main__':main()
