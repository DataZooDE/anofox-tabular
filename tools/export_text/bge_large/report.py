"""Score only the validation snapshot and verify parity with the spike oracle."""
import argparse
import csv
import json
from pathlib import Path
from quality import evaluate

p=argparse.ArgumentParser();p.add_argument('--validation',type=Path,required=True);p.add_argument('--spike',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
hf=json.loads((a.validation/'hf.json').read_text());assert hf['split']=='validation'
rows=hf['records'];actual=json.loads((a.validation/'ggml-f32.json').read_text());assert [r['id'] for r in rows]==[r['id'] for r in actual['records']]
with (a.spike/'validation/vendors.csv').open() as f:
    vendors={r['record_id']:r for r in csv.DictReader(f)}
assert all(r['split']=='validation' for r in vendors.values())
languages={'DE':'DE','AT':'DE','CH':'DE','GB':'EN','US':'EN','CZ':'CS','PL':'PL','IT':'IT','FR':'FR','ES':'ES','NL':'NL'}
for row in rows:
    if row['task']=='vendors':
        ids=row['group'].split(':')[1:];countries={vendors[i]['country'] for i in ids}
        row['country']='/'.join(sorted(countries));row['language']='/'.join(sorted({languages.get(c,c) for c in countries}))
metrics=evaluate(rows,[r['score'] for r in actual['records']]);reference=evaluate(rows,[r['score'] for r in rows])
pipeline=json.loads((a.spike/'results/bge_large/pipelines.json').read_text())['e5_small']['50']
identity=json.loads((a.spike/'results/bge_large/lexical.json').read_text())
for cohort, expected in pipeline.items():
    for key in ('n','top1','candidate_recall'):
        assert reference['materials'][cohort][key]==expected[key], (cohort,key,'harness differs from spike')
for task in ('vendors','gleif'):
    for cohort, expected in identity[task].items():
        for key in ('n','positive','auc'):
            if key in expected:assert reference[task][cohort][key]==expected[key], (task,cohort,key)
root=Path(__file__).resolve().parents[3];floors=json.loads((root/'bench/text/gates.json').read_text())['text_match']['models']['bge-reranker-large'];gates=[]
def gate(name,value,floor):gates.append(dict(metric=name,value=value,floor=floor,passed=value is not None and value>=floor))
for c in ('EN','DE'):
    gate(f'material.{c}.recall50',metrics['materials'][c]['candidate_recall'],floors['material'][c]['candidate_recall_min'])
    gate(f'material.{c}.top1',metrics['materials'][c]['top1'],floors['material'][c]['end_to_end_top1_min'])
for c,d in [('EN_cross','EN_to_DE'),('DE_cross','DE_to_EN')]:gate(f'material.{d}.top1',metrics['materials'][c]['top1'],floors['material'][d]['end_to_end_top1_min'])
gate('gleif.alias.auc',metrics['gleif']['other_alias']['auc'],floors['gleif']['alias_auc_min'])
unavailable=[]
for c,m in metrics['vendors'].items():
    if m['auc'] is None:unavailable.append(c);continue
    gate('vendor.'+c+'.auc',m['auc'],.95)
parity=dict(max_score_error=actual['max_score_error'],max_logit_error=actual['max_logit_error'],identical_complete_rankings=actual['rankings'],material_queries=metrics['materials']['all']['n'],metrics_exactly_equal_hf=metrics==reference)
overlap=json.loads((a.spike/'overlap.json').read_text())
report=dict(gleif_zero_overlap_counts=overlap['counts'],split='validation',revision=hf['revision'],precision='fp32',candidate_source='spike HF fp32 E5-small exact cosine top50; ggml reranker',parity=parity,metrics=metrics,hf_metrics=reference,gates=gates,unavailable_auc_cohorts=unavailable,all_gates_pass=all(g['passed'] for g in gates),heldout='not opened or scored')
a.output.mkdir(parents=True,exist_ok=True);(a.output/'validation.json').write_text(json.dumps(report,indent=2)+'\n')
s='# BGE-large validation\n\nOnly the spike validation snapshot was used. E5-small HF fp32 supplies the exact top-50 candidates; BGE reranking runs through ggml fp32. Identity scores use max(a,b; b,a); material scores use record→candidate. Language cohorts are country-derived (CH grouped as DE), matching the fixture convention; no linguistic detection is claimed. Cross-language material cohorts overlap EN/DE. Material metrics cover 279 matched queries; the spike excludes 30 no-match queries. No rejection threshold is calibrated here.\n\n| Metric | ggml | Floor | Result |\n|---|---:|---:|---|\n'
for g in gates:s+=f"| {g['metric']} | {g['value']:.10f} | {g['floor']:.10f} | {'PASS' if g['passed'] else 'FAIL'} |\n"
s+='\nGLEIF diagnostic AUC: all pairs '+str(metrics['gleif']['all']['auc'])+', renames '+str(metrics['gleif']['rename']['auc'])+'. Alias AUC compares 10 positive aliases with all 88 negatives; rename AUC compares 78 positive renames with the same negatives.\n'
s+='\n| GLEIF stratum | Pairs | Zero token overlap | Zero overlap excluding legal forms |\n|---|---:|---:|---:|\n'
for name,counts in overlap['counts'].items():
    s+=f"| {name} | {counts['n']} | {counts['zero_token_overlap']} | {counts['zero_without_legal_form_tokens']} |\n"

s+='\nUnavailable two-class AUC cohorts: '+(', '.join(unavailable) or 'none')+'.\n\nParity: `'+json.dumps(parity)+'`.\n\nHeld-out: not opened or scored; owner freeze commit required. q8 is rejected on small-set parity and has no quality-acceptance claim.\n'
(a.output/'validation.md').write_text(s)
print(json.dumps(parity));print('all_gates_pass',report['all_gates_pass'])
