"""Report the saved one-shot outputs against immutable owner floors."""
import argparse
import json
from collections import defaultdict
from pathlib import Path
from assessment import ROOT,frozen_floors,assess,compare
from reference import sha,write
from uncertainty import intervals,wilson

p=argparse.ArgumentParser();p.add_argument('--directory',type=Path,required=True);p.add_argument('--decision',type=Path,required=True);a=p.parse_args()
floors=frozen_floors();decision=json.loads(a.decision.read_text())
inputs=json.loads((a.directory/'inputs.json').read_text());hf=json.loads((a.directory/'hf.json').read_text())
actual=json.loads((a.directory/'ggml.json').read_text())
assert inputs['split']==hf['split']=='heldout2'
provenance=json.loads((a.directory/'provenance.json').read_text());assert provenance['decision_sha256']==sha(a.decision)
metrics,reference=compare(hf['records'],actual)
quality=assess(metrics,floors);oracle_quality=assess(reference,floors)
uncertainty=intervals(hf['records'],[r['score'] for r in actual['records']],quality['gates'])
hf_uncertainty=intervals(hf['records'],[r['score'] for r in hf['records']],oracle_quality['gates'])
recall={c:dict(n=m['n'],recall_at_50=m['candidate_recall']) for c,m in metrics['materials'].items()}
parity=dict(max_score_error=actual['max_score_error'],max_logit_error=actual['max_logit_error'],
    score_limit=floors['fp32_score_max_error'],score_pass=actual['max_score_error']<=floors['fp32_score_max_error'],
    identical_complete_rankings=actual['rankings'],material_queries=metrics['materials']['all']['n'],
    metrics_exactly_equal_hf=metrics==reference)
groups=defaultdict(list)
saved_scores={r['id']:r['score'] for r in actual['records']}
for row in hf['records']:
    if row['task']=='materials':groups[row['group']].append(row)
mismatches=[];top1_identical=0
for group,rows in groups.items():
    expected=sorted(rows,key=lambda r:(-r['score'],r['id']))
    observed=sorted(rows,key=lambda r:(-saved_scores[r['id']],r['id']))
    top1_identical+=expected[0]['id']==observed[0]['id']
    changes=[dict(rank=i+1,hf=e['id'],ggml=x['id'],hf_scores=[e['score'],x['score']],ggml_scores=[saved_scores[e['id']],saved_scores[x['id']]])
             for i,(e,x) in enumerate(zip(expected,observed)) if e['id']!=x['id']]
    if changes:mismatches.append(dict(group=group,top1_same=expected[0]['id']==observed[0]['id'],changes=changes))
assert len(groups)-len(mismatches)==actual['rankings']
parity.update(top1_identical=top1_identical,ranking_mismatches=mismatches,
              ranking_identity_interval=wilson(actual['rankings'],len(groups)))
report=dict(split='heldout2',freeze_commit='195f67e',model='bge-reranker-large',revision=floors['revision'],
    precision=decision['decision'],candidate_model=floors['material']['embedder'],candidate_revision=floors['material']['embedder_revision'],
    candidate_precision='HF fp32',top_k=50,e5_candidate_recall_at_50=recall,
    future_default_embedder='GTE-multilingual-base; not used in this frozen evaluation',
    records=len(hf['records']),no_match_materials_excluded=inputs['no_match_materials'],
    metrics=metrics,hf_metrics=reference,parity=parity,confidence_intervals=uncertainty,hf_confidence_intervals=hf_uncertainty,**quality,
    ggml_execution=json.loads((a.directory/'ggml.exit.json').read_text()),
    e5_execution=json.loads((a.directory/'e5.complete.json').read_text()),
    hf_gates=oracle_quality['gates'],hf_all_gates_pass=oracle_quality['all_gates_pass'],
    gleif_zero_overlap_counts=inputs['gleif_zero_overlap_counts'],provenance=provenance,
    evidence_hashes={name:sha(a.directory/name) for name in ('inputs.json','pairs.json','e5-rankings.json','e5-vectors.npy','hf.json','ggml.json')},
    one_shot_markers={name:json.loads((a.directory/name).read_text()) for name in ('e5.started','hf-bge.started','ggml.started')})
def number(value):return 'N/A' if value is None else f'{value:.10f}'
parity_pass=parity['score_pass'] and actual['rankings']==parity['material_queries']
report['parity']['passed']=parity_pass
report['overall_pass']=quality['all_gates_pass'] and parity_pass
write(ROOT/'bench/text/match-heldout2.json',report)
verdict='PASS' if report['overall_pass'] else 'FAIL'
s=f'# text_match heldout2: {verdict}\n\n'
s+=f"Gates frozen in `195f67e`. Precision was selected on validation before heldout2 access: **{decision['decision']}**. E5-small HF fp32 supplies the top-50 candidates; BGE-large ggml reranks them. GTE-multilingual-base is the future embedding default and is not substituted into this frozen evaluation.\n\n"
s+='The source split was evaluated once per model/backend. No tuning or repeated inference. Identity pairs use the maximum of both orders; materials use record→candidate. Country-derived vendor language cohorts and GLEIF alias/rename negative reuse match validation.\n\n'
s+='| Floor | ggml | HF fp32 | Minimum | ggml verdict | HF verdict |\n|---|---:|---:|---:|---|---|\n'
ref_gates={g['metric']:g for g in oracle_quality['gates']}
for g in quality['gates']:
    h=ref_gates[g['metric']]
    s+=f"| {g['metric']} | {number(g['value'])} | {number(h['value'])} | {number(g['floor'])} | {'PASS' if g['passed'] else 'FAIL'} | {'PASS' if h['passed'] else 'FAIL'} |\n"
s+='\n## Failed-floor uncertainty\n\n95% Wilson score intervals for material queries; DeLong normal intervals for AUC. AUC intervals assume independent pairs and are not adjusted for shared entities. These are descriptive intervals; frozen gates use point estimates.\n\n| Failed floor | n | ggml 95% CI | HF 95% CI | HF fails too |\n|---|---:|---|---|---|\n'
for g in quality['gates']:
    if g['passed']:continue
    c=uncertainty[g['metric']];h=hf_uncertainty[g['metric']]
    s+=f"| {g['metric']} | {c['n']} | [{number(c['low'])}, {number(c['high'])}] | [{number(h['low'])}, {number(h['high'])}] | {not ref_gates[g['metric']]['passed']} |\n"
s+='\n## E5-small candidate recall@50\n\nThese candidate metrics remain visible independently of the future embedder choice. Directional cohorts overlap EN/DE.\n\n| Cohort | Queries | Recall@50 |\n|---|---:|---:|\n'
for cohort,m in recall.items():s+=f"| {cohort} | {m['n']} | {number(m['recall_at_50'])} |\n"
s+='\n## Diagnostics\n\n| GLEIF stratum | Pairs (positive) | ggml AUC | HF AUC |\n|---|---:|---:|---:|\n'
for cohort in ('other_alias','rename','all'):
    m=metrics['gleif'][cohort];h=reference['gleif'][cohort]
    s+=f"| {cohort} | {m['n']} ({m['positive']}) | {number(m['auc'])} | {number(h['auc'])} |\n"
s+='\nOnly alias AUC is gated. Rename and all-pair AUC are diagnostics.\n\n| GLEIF stratum | Pairs | Zero token overlap | Zero overlap excluding legal forms |\n|---|---:|---:|---:|\n'
for name,m in inputs['gleif_zero_overlap_counts'].items():s+=f"| {name} | {m['n']} | {m['zero_token_overlap']} | {m['zero_without_legal_form_tokens']} |\n"
s+='\nUnavailable two-class vendor AUC strata: '+(', '.join(m['cohort'] for m in quality['unavailable_auc_cohorts']) or 'none')+'.\n'
s+=f"\nNumerical comparison: max score error {parity['max_score_error']:.9g}; max raw-logit error {parity['max_logit_error']:.9g}; {actual['rankings']}/{parity['material_queries']} complete rankings identical. Quality metrics exactly equal HF: {parity['metrics_exactly_equal_hf']}.\n"
s+=f"\nComplete-ranking identity: **{'PASS' if parity_pass else 'FAIL'}**. Top-1 candidates identical: {top1_identical}/{len(groups)}. Ranking identity has a descriptive 95% Wilson interval [{number(parity['ranking_identity_interval']['low'])}, {number(parity['ranking_identity_interval']['high'])}], n={len(groups)}. The HF self-reference is identical by definition; this is a backend parity failure.\n"
for mismatch in mismatches:
    positions=', '.join(str(c['rank']) for c in mismatch['changes'])
    s+=f"\n- `{mismatch['group']}` differs at ranks {positions}; top-1 unchanged: {mismatch['top1_same']}.\n"
s+='\nThese small lower-ranked score differences still fail the strict identity gate. No tolerance, tie-breaking or model adjustment was made after evaluation.\n'
s+=f"\nMatched-material denominators exclude {inputs['no_match_materials']} no-match queries, as in the frozen harness. No rejection threshold was calibrated. Full provenance, raw-output hashes and run markers are recorded in [match-heldout2.json](match-heldout2.json).\n"
s+='\nThroughput was not run, per owner instruction while other builds are active. No throughput claims are made.\n'
(ROOT/'bench/text/heldout2.md').write_text(s)
gates_path=ROOT/'bench/text/gates.json';gates=json.loads(gates_path.read_text())
gates['text_match']['status']=f"frozen in 195f67e; vocabulary-only q8_0 {'accepted' if decision['accepted'] else 'rejected'} by frozen parity gate on validation; heldout2 evaluated once: {verdict}; shipped precision {decision['decision']}; E5-small HF fp32 top-50; two cross-language floors and complete-ranking parity failed"
gates_path.write_text(json.dumps(gates,indent=2)+'\n');frozen_floors()
print(json.dumps(dict(verdict=verdict,parity=parity,failed=[g for g in quality['gates'] if not g['passed']],e5_recall=recall),indent=2))
