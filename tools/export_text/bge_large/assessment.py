"""Frozen owner gates and common validation/heldout2 reporting; no tuning."""
import json
import subprocess
from pathlib import Path
from quality import evaluate

ROOT=Path(__file__).resolve().parents[3]
LANGUAGES={'DE':'DE','AT':'DE','CH':'DE','GB':'EN','US':'EN','CZ':'CS','PL':'PL','IT':'IT','FR':'FR','ES':'ES','NL':'NL'}

def frozen_floors():
    frozen=json.loads(subprocess.check_output(['git','show','195f67e:bench/text/gates.json'],cwd=ROOT,text=True))
    current=json.loads((ROOT/'bench/text/gates.json').read_text())
    assert current['text_match']['models']==frozen['text_match']['models'],'frozen model gates changed'
    return frozen['text_match']['models']['bge-reranker-large']

def enrich_vendors(rows,vendors):
    by_id={r['record_id']:r for r in vendors}
    for row in rows:
        if row['task']!='vendors':continue
        countries={by_id[i]['country'] for i in row['group'].split(':')[1:]}
        row['country']='/'.join(sorted(countries))
        row['language']='/'.join(sorted({LANGUAGES.get(c,c) for c in countries}))

def assess(metrics,floors):
    gates=[];unavailable=[]
    def gate(name,value,floor):
        gates.append(dict(metric=name,value=value,floor=floor,passed=value is not None and value>=floor))
    for cohort in ('EN','DE'):
        gate(f'material.{cohort}.recall50',metrics['materials'][cohort]['candidate_recall'],floors['material'][cohort]['candidate_recall_min'])
        gate(f'material.{cohort}.top1',metrics['materials'][cohort]['top1'],floors['material'][cohort]['end_to_end_top1_min'])
    for cohort,direction in [('EN_cross','EN_to_DE'),('DE_cross','DE_to_EN')]:
        gate(f'material.{direction}.top1',metrics['materials'][cohort]['top1'],floors['material'][direction]['end_to_end_top1_min'])
    gate('gleif.alias.auc',metrics['gleif']['other_alias']['auc'],floors['gleif']['alias_auc_min'])
    for cohort,m in metrics['vendors'].items():
        if m['auc'] is None:
            unavailable.append(dict(cohort=cohort,n=m['n'],positive=m['positive'],reason='AUC requires both classes'))
            continue
        key='available_country_cohort_auc_min' if cohort.startswith('country:') else 'available_language_cohort_auc_min' if cohort.startswith('language:') else 'overall_auc_min'
        gate('vendor.'+cohort+'.auc',m['auc'],floors['vendor'][key])
    assert any(g['metric']=='vendor.all.auc' for g in gates),'overall vendor AUC unavailable'
    return dict(gates=gates,unavailable_auc_cohorts=unavailable,all_gates_pass=all(g['passed'] for g in gates))

def compare(rows,predictions):
    assert [r['id'] for r in rows]==[r['id'] for r in predictions['records']]
    actual=evaluate(rows,[r['score'] for r in predictions['records']])
    reference=evaluate(rows,[r['score'] for r in rows])
    return actual,reference
