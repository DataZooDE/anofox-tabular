"""Task-16 aggregate report; no model inference, tuning or fixture writes."""
import argparse,json,hashlib
from pathlib import Path
import numpy as np
from practice import load,dump
from analyze_practice import weighted,interval

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--stage',type=Path,required=True);ap.add_argument('--output',type=Path,required=True);a=ap.parse_args()
    d=load(a.output/'task16-results.json');phones=load(a.output/'phone-audit.json');materials=load(a.stage/'materials.json')
    mt=d['types']['material_text'];weights=mt['weights'];mt['hard_auc']={};mt['separation']={}
    score=lambda r:weighted(r['features'],weights)*(1-int(bool(r['conflicts'])))
    for co in ('EN','DE'):
        pos=[r for r in materials if r['partition']=='dev' and r['cohort']==co and r['label']]
        neg=[r for r in materials if r['partition']=='dev' and r['cohort']==co and not r['label']]
        low=min(map(score,pos));high=max(map(score,neg));mt['separation'][co]=dict(minimum_positive=low,maximum_negative=high,margin=low-high)
        for difficulty in sorted({r['difficulty'] for r in neg}):
            rr=pos+[r for r in neg if r['difficulty']==difficulty]
            mt['hard_auc'][co+'/'+difficulty]=interval(rr,np.array(list(map(score,rr))))
    for kind,t in d['types'].items():
        c=load(a.output/(kind+'-constraint.json'))
        t['cost']['constraint_optimum_delta']=c['best']['mean_auc']-c['unconstrained']['best']['mean_auc']
        t['cost']['one_se_simplification_delta']=c['selected']['mean_auc']-c['best']['mean_auc']
        t['unconstrained_best_weights']=c['unconstrained']['best']['weights']
    d['phone_summary']={k:phones[k] for k in ('reference_version','nonmissing','validity_counts','region_invariant','parity_mismatches','generator_finding')}
    d['phone_summary']['missed_positive_pairs']=len(phones['missed_positive_pairs'])
    d['fixture_commit']='c75c71fab077f6d654269c8e21d2db8cb1481f44'
    d['report_source_sha256']=hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    dump(a.output/'task16-results.json',d)
    f=lambda x:f'{x:.6f}'
    ci=lambda xs:'['+', '.join(f(x) for x in xs)+']'
    lines=['# Task 16: positive-Granite selection and evidence repairs','',
      '**Development only; no frozen gates or blind exam.** Read-only Lane E fixture commit '
      '`c75c71fab077f6d654269c8e21d2db8cb1481f44`. '
      '[Rules, floors proposal and remaining decisions](../../../../docs/dev/text-match-task16.md).','',
      'C = clipped Granite cosine; JW = host DuckDB whole-string JW; ME = symmetric token Monge-Elkan; '
      'N = shared NUMBER tokens plus explicit material attributes. Embedding revision '
      '`a9cb5338491faf32b73dd17b714a31821c021bbf`, HF CPU fp32, at most eight threads. '
      'No ggml/product parity or throughput claim.','',
      '## Selected fixed constants and constraint cost','',
      '| Type | Weights | CV AUC | Conditional split 95% CI | Δ vs unconstrained optimum [paired split 95%] |','|---|---|---:|---|---|']
    for kind,t in d['types'].items():
        c=t['cv']['selected'];cost=t['cost']
        lines.append('| '+kind+' | '+', '.join(k+'='+f'{v:.2f}' for k,v in t['weights'].items())+f" | {f(c['mean_auc'])} | {ci(c['ci95_split'])} | {f(cost['delta'])} {ci(cost['paired_split95'])} |")
    lines+=['','All searches permitted C≥.05; C≥.10 was retained because its best admissible mean was within one SE '
      'of the C≥.05 best. One-SE simplification then ran within the chosen feasible set. C is exempt from '
      'the component-gain admission test by owner decision; other nonzero components must still help. '
      'Max/plain-mean blends remain diagnostic only. Free text remains C=1 without a new search.','',
      'The reported cost includes one-SE simplification. Its split from the optimum-only constraint cost is:', '',
      '| Type | Unconstrained optimum weights | Constraint optimum Δ | Simplification Δ |','|---|---|---:|---:|']
    for kind,t in d['types'].items():lines.append(f"| {kind} | {t['unconstrained_best_weights']} | {f(t['cost']['constraint_optimum_delta'])} | {f(t['cost']['one_se_simplification_delta'])} |")
    lines+=['','Intervals of repeat means are conditional split variability, not population CIs. '
      'The selected grid is evaluated on development data; no claim of independent confirmation. '
      'Paired cluster-bootstrap intervals below use 10,000 identical draws, seed 625814. '
      'Material grouping is source MATNR, preserving repeated language/perturbation rows conditional on the fixed candidate pool; '
      'it does not imply unseen target MATNRs. Cross-language material positives are excluded from selection.','',
      '## Baselines on the same CV folds','',
      '| Type | Selected | C only | JW only | Mean(C,JW) | Max(C,JW) |','|---|---:|---:|---:|---:|---:|']
    for kind,t in d['types'].items():lines.append('| '+kind+' | '+' | '.join(f(t['cv'][k]['mean_auc']) for k in ('selected','C','JW','mean','max'))+' |')
    lines+=['','Address/material raw baselines omit the veto; `C_with_conflict_rule` in JSON isolates its effect. '
      'N received zero scalar weight, but the explicit attribute-conflict rule remains active and essential. '
      'Historical BGE availability is unchanged: only old vendor development pairs, reported in task 15. '
      'No new BGE scores or material BGE reference were invented.','', '## Cohort AUC and paired uncertainty','']
    for kind,t in d['types'].items():
        for co,methods in t['cohorts'].items():
            lines += [f'### {kind} / {co}', '', '| Method | n | Positive | AUC [95% cluster CI] | Δ selected [paired 95% CI] |','|---|---:|---:|---|---|']
            for m,v in methods.items():lines.append(f"| {m} | {v['n']} | {v['positive']} | {f(v['auc'])} {ci(v['ci95'])} | {f(v['delta'])} {ci(v['paired_ci95'])} |")
            lines.append('')
    ad=d['types']['address']
    lines+=['## Address repair','',
      'Country hints come from visible country text. Unit/house/postcode/sub-building vetoes require explicit '
      'text evidence, not merely a libpostal label. An unlabeled house number cannot become a unit. '
      'One-sided missing units never conflict; no arbitrary parsed building-name veto remains.', '',
      f"False positive-pair veto counts: `{ad['false_conflicts']}` (zero). True apartment conflicts: "
      f"{ad['true_apartment_conflicts']['zero']}/{ad['true_apartment_conflicts']['n']} score zero. "
      f"Positive pairs with a unit absent on at least one side: {ad['missing_unit_positive']}. "
      "'High Street 159' without a unit versus 'High Street 159, Flat 59' now has no unit conflict.", '',
      'Perfect practice AUC/degenerate bootstrap intervals do not establish perfect unseen-address quality.', '',
      '## Phone audit: fixture validity defect','',
      'All 1,050 nonempty observations agree with **phonenumbers 9.0.43**, the exact reference metadata version: '
      'GB 408 valid / 102 invalid; DE 540 valid / 0 invalid; **zero parser validity mismatches**. '
      'E.164 conversion preserves reference validity. All 23 missed positive pairs are explained by these invalid GB values.', '',
      '`city_phone` in `tools/text_fixtures/dev_v3_macros.sql` appends arbitrary subscriber digits to an area prefix. '
      'The source does not designate invalid-phone challenge cases or rejection-sample valid numbers; fixture checks '
      'assert formatting, not validity. National-region handling is correct. Keep strict invalid handling; ask lane E '
      'to generate/reference-validate valid canonical and changed phones, then render national/E.164 formats. '
      '[Full record/pair audit for the handoff](phone-audit.json). No fixture was modified.', '',
      '## MAKT hard negatives by language','',
      '| Cohort/kind | n | Mean [95% cluster CI] | Max | Zero | >.50 | >.90 | AUC vs same-language positives |','|---|---:|---|---:|---:|---:|---:|---:|']
    for key,v in mt['hard_negatives'].items():
        auc=mt['hard_auc'][key]['auc'];lines.append(f"| {key} | {v['n']} | {f(v['mean'])} {ci(v['ci95'])} | {f(v['maximum'])} | {v['zero']} | {v['above_05']} | {v['above_09']} | {f(auc)} |")
    lines+=['','Each hard-slice AUC uses all 480 positives of its language; those positives repeat across slices. '
      'The negative-only means/counts are not AUCs. Score .50/.90 counts are diagnostics, not calibrated acceptance thresholds. '
      'All four explicit size/pressure/grade/rubber contradictions score zero (192 per kind per language). '
      'BOM/spare scores can remain high despite perfect within-language AUC; no truth-side BOM/MARA IDs enter features.','',
      '### Highest-scored hard examples','', '| Cohort/kind | Left | Right | Score |','|---|---|---|---:|']
    for key,v in mt['hard_examples'].items():lines.append(f"| {key} | {v['a']} | {v['b']} | {f(v['score'])} |")
    lines+=['','### Positive perturbations','', '| Cohort/perturbation | n | Mean [95% cluster CI] | Minimum |','|---|---:|---|---:|']
    for key,v in mt['positive_perturbations'].items():lines.append(f"| {key} | {v['n']} | {f(v['mean'])} {ci(v['ci95'])} | {f(v['minimum'])} |")
    cross=mt['cross_language_report_only']
    lines+=['', '### Cross-language pairs: report only','',
      f"n={cross['n']}, positives=192, negatives=0: **AUC undefined**. Mean={f(cross['mean'])}, "
      f"95% cluster CI {ci(cross['ci95'])}; minimum={f(cross['minimum'])}; {cross['above_09']}/192 scores exceed .90 (diagnostic).",'',
      f"Observed within-language separation margins (minimum positive minus maximum negative): `{mt['separation']}`. "
      'Small margins must not be interpreted as guaranteed rank preservation under model rounding or new families.','',
      '## Record application, unchanged aggregate weights','',
      'Task-15 aggregation (.50 person/.30 company/.10 address/.10 each strict field) was applied with the new '
      'fuzzy rules. This is descriptive practice evaluation, **not a new nested record CV or aggregation selection**. '
      'At least two jointly filled fields still required; no .75 coverage threshold.', '',
      '| Cohort | n scored | Positive | AUC [95% cluster CI] |','|---|---:|---:|---|']
    for co,v in d['record_application']['cohorts'].items():lines.append(f"| {co} | {v['n']} | {v['positive']} | {f(v['auc'])} {ci(v['ci95'])} |")
    lines+=['','Statuses remain 1,481 ok /119 invalid /0 insufficient /0 ambiguous under explicit kinds; '
      '23 EN positives remain missed. Do not silently drop them or claim the generator repair has already landed.','',
      '## Projected-catalogue mapping diagnostic','',
      'Unchanged Lane F rule: Granite cosine + .75 Tversky, catalogue-only penalty .25, score every key and '
      'take the maximum over its available descriptions. Uses the projected catalogue, **not full bilingual MAKT**. '
      'This diagnostic does not train the pair matcher, introduce a reranker, or change any #165 gate.', '',
      '| Direction | n | C-only top-1 | Fixed #165 top-1 [95% cluster CI] | Cosine recall@50 |','|---|---:|---:|---|---:|']
    for co,m in d['mapping_diagnostic'].items():lines.append(f"| {co} | {m['top1']['n']} | {f(m['cosine_top1']['mean'])} | {f(m['top1']['mean'])} {ci(m['top1']['ci95'])} | {f(m['cosine_recall50']['mean'])} |")
    lines+=['','DE_cross means DE→EN; EN_cross means EN→DE. Cross-language mapping is report-only. '
      'All requests are matched; no no-match rejection or precision estimate follows. Mapping floor decisions belong with lane F/owner.','',
      '## Freeze readiness and vendor request','',
      'Keep proposed pair AUC ≥.95 for mandatory EN/DE person/address/material cohorts and visible-link companies/vendors; '
      'require ≥20 positives and ≥20 negatives per mandatory AUC cohort. Add exact explicit-attribute conflict tests '
      'and ≥99% zero scores on the four contradiction slices (minimum 40 negatives per language/kind). '
      'Do not gate the positive-only cross-language pairs with AUC. Existing floors/verdicts remain untouched.', '',
      '**EN vendors:** 14 positives/48 negatives currently. Minimum addition: **6 positives from 6 new entities**. '
      'Recommended addition: **46 positives plus 138 negatives**, producing 60 positives/186 negatives (246 pairs), '
      'with independent source clusters and hard legal-form/prefix confusions. Lane E should reserve every new source entity in the ledger.', '',
      'Remaining freeze blockers: fixture phone repair and updated record evaluation; EN vendor support; owner sign-off '
      'on the evidence rules, profile-scoped Viton/FKM synonym and hard BOM/spare score interpretation. '
      'The expanded heldout6 exclusion ledger contains 8,512 entries; the exact proposed exam additions are in the linked dev note.']
    (a.output/'task16-results.md').write_text('\n'.join(lines)+'\n')

if __name__=='__main__':main()
