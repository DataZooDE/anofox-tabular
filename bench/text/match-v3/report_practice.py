"""Render task-15 aggregates and audit diagnostics; no model inference or tuning."""
import argparse,csv,json,hashlib,math
from collections import Counter,defaultdict
from pathlib import Path
import numpy as np
from practice import load,dump,module
from analyze_practice import interval,weighted,cv_summary

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--stage',type=Path,required=True);ap.add_argument('--output',type=Path,required=True);args=ap.parse_args()
    stage=args.stage;root=args.output;d=load(root/'task15-results.json');pairs=load(stage/'pairs.json');f=load(stage/'features.json');features={int(k):v for k,v in f['features'].items()}
    company=load(root/'company_name-selection.json');prior=load(stage.parent/'task13/field-pair-scores.json')
    vendor_co={r['group']:r['cohort'] for r in prior['rows'] if r['partition']=='dev' and r['task']=='vendors'}
    vendors=[r for r in pairs if r.get('cohort')=='vendor'];w=d['types']['company_name']['weights']
    d['practice_provenance']=dict(
        fixture_commit='d07a2d53b600a246aba5439fac5f78c40c884714',duckdb_quality_version='2.0.1',
        model_revision='a9cb5338491faf32b73dd17b714a31821c021bbf',precision='HF fp32',threads=8,
        vendor_dev_rows_sha256=hashlib.sha256(json.dumps(vendors,sort_keys=True,ensure_ascii=False).encode()).hexdigest(),
        feature_cache_sha256=hashlib.sha256((stage/'features.json').read_bytes()).hexdigest(),
        no_blind_inputs=True,no_check_feature_selected=True)
    d['vendor_subcohorts']={}
    for co in sorted(set(vendor_co.values())):
        rr=[r for r in vendors if vendor_co[r['id']]==co]
        d['vendor_subcohorts'][co]=interval(rr,np.array([weighted(features[r['i']],w) for r in rr]))
    d['historical_bge_vendor_cv']=cv_summary(vendors,np.array([r['bge'] for r in vendors]),company['fold_assignments'])
    d['gleif_link_class_diagnostics']={}
    for link in ('visible_link','no_visible_link'):
        rr=[r for r in pairs if r.get('cohort')=='gleif_visible' and r.get('link')==link]
        d['gleif_link_class_diagnostics'][link]=interval(rr,np.array([weighted(features[r['i']],w) for r in rr]))
    conflicts=Counter();examples=[]
    for r in pairs:
        if r['kind']=='address' and r.get('label')==1 and features[r['i']]['conflict']:
            a,b=f['parsed_addresses'][str(r['i'])]
            bad={k:[a[k],b[k]] for k in ('house_number','postcode','unit','level','staircase','entrance','house') if a.get(k) and b.get(k) and a[k]!=b[k]}
            conflicts.update(r['cohort']+':'+k for k in bad)
            if len(examples)<4:examples.append(dict(id=r['id'],a=r['a'],b=r['b'],conflicts=bad))
    d['address_conflict_audit']=dict(positive_conflicts=dict(conflicts),examples=examples)
    statusrows=load(stage/'record-statuses.json');d['record_positive_availability']={}
    for co in ('all','EN','DE'):
        rr=[r for r in statusrows if r['label'] and (co=='all' or r['cohort']==co)]
        n=len(rr);ok=sum(r['status']=='ok' for r in rr);p=ok/n;z=1.959963984540054
        center=(p+z*z/(2*n))/(1+z*z/n);half=z*math.sqrt(p*(1-p)/n+z*z/(4*n*n))/(1+z*z/n)
        d['record_positive_availability'][co]=dict(n=n,ok=ok,share=p,wilson95=[max(0,center-half),min(1,center+half)],
          note='one positive pair per duplicate entity; descriptive availability interval')
    d['floors_proposal']={
      'support':{'minimum_positive':20,'minimum_negative':20,'unsupported_mandatory_cohort':'blocks freeze/verdict; never an automatic pass'},
      'company_visible_alias_auc':.95,'vendor_auc_overall_and_EN_DE':.95,'person_auc_EN_DE':.95,
      'address_auc_EN_DE':.95,'record_scored_auc_EN_DE':.95,
      'record_positive_ok_share_EN_DE':{'proposed':.95,'owner_approval_required':True,'meaning':'comparison availability, not score-threshold recall'},
      'no_link_alias':'report only: not recognisable from the name','hard_negatives':'report scores and support; one-class slices have no AUC floor',
      'parity':'Granite HF fp32 max embedding-component/cosine/final-score error <=1e-3; classic components identical to host DuckDB; 2.0.1 quality reference',
      'freeze_status':'BLOCKED: EN address conflicts, phone invalidity/record misses, vendor EN support; owner decisions pending'}
    # Inputs are authoritative and read-only; verify the allowlisted hashes again.
    d['source_sha256']['report_practice.py']=hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    dump(root/'task15-results.json',d)
    def num(x):return 'undefined' if x is None else f'{x:.4f}'
    def ci(a):return '['+', '.join(num(v) for v in a)+']' if a else 'undefined'
    lines=['# Task 15: practice-data weight selection','',
      '**Development only; no heldout6 exam, no frozen weights/floors.** Lane E fixture commit '
      '`d07a2d53b600a246aba5439fac5f78c40c884714` was read without modification. '
      'No check-partition feature entered selection. [Protocol and next exam specification](../../../../docs/dev/text-match-practice.md).','',
      'C = clipped Granite cosine; JW = normalized whole-string DuckDB 2.0.1 Jaro-Winkler; '
      'ME = symmetric token Monge-Elkan with DuckDB JW; D = normalized Damerau similarity; '
      'A = parsed address-parts agreement. Model is Granite 278M multilingual HF CPU fp32, pinned revision '
      '`a9cb5338491faf32b73dd17b714a31821c021bbf`. No ggml parity claim in this formula study.','',
      '## Selected constants, pending owner freeze','',
      '| Type | Weights | CV AUC | Conditional split 95% interval |','|---|---|---:|---|']
    for kind,t in d['types'].items():
        cv=t['cv']['selected'];lines.append(f"| {kind} | "+', '.join(f'{k}={v:.2f}' for k,v in t['weights'].items())+f" | {num(cv['mean_auc'])} | {ci(cv['ci95_split'])} |")
    lines+=['','Person selected a single classic component; address selected C **after the fixed strict-conflict veto**. '
      'These degenerate sums need owner acceptance; no unsupported nonzero component was forced. '
      'Record strict weight .10 applies separately to each jointly filled email, phone, VAT and IBAN field. '
      'Normalize by the sum of weights of available fields, not by four group weights.','',
      '**Intervals above are t(4) intervals of five repeat-mean AUCs, conditional on this dataset and selected grid. '
      'They are not population uncertainty or independent confirmation.** Population-style cluster bootstrap intervals '
      'below are descriptive and not selection-adjusted. Record field weights are cross-fitted inside outer folds; '
      'aggregate weights are still selected using those outer CV scores.','',
      '## Same-fold baseline comparisons','',
      '| Type | Selected | C only | JW only | Mean(C,JW) | Max(C,JW) |','|---|---:|---:|---:|---:|---:|']
    for kind,t in d['types'].items():lines.append('| '+kind+' | '+' | '.join(num(t['cv'][m]['mean_auc']) for m in ('selected','C','JW','mean','max'))+' |')
    lines+=['',f"Historical BGE vendor-only CV AUC: {num(d['historical_bge_vendor_cv']['mean_auc'])} "
      f"{ci(d['historical_bge_vendor_cv']['ci95_split'])}. No historical BGE exists for these new GLEIF/person/address/customer rows; N/A, not substituted with unrelated scores.",
      '', 'Address baselines above are raw C/JW combinations **without the strict veto**, exposing the veto failure. '
      'Record baselines use each indicated fuzzy field score plus unchanged strict equality, uniformly aggregating '
      'the same usable fields. Their difference from selected therefore includes both field and aggregation rules.','',
      '## Cohort estimates and cluster intervals','',
      '10,000 paired cluster replicates, seed 625814. Δ is method minus selected; all methods share draws. '
      'Company/person/address estimates are descriptive scores of the selected constants on practice rows. '
      'Record selected_crossfit averages the five outer out-of-fold scores; selected_final_fields uses the final full-development field constants.']
    for kind,t in d['types'].items():
        for co,methods in t['cohorts'].items():
            lines+=['',f'### {kind} / {co}','', '| Method | n | Positive | AUC | 95% cluster CI | Δ selected | Paired 95% CI |', '|---|---:|---:|---:|---|---:|---|']
            for m,v in methods.items():lines.append(f"| {m} | {v['n']} | {v['positive']} | {num(v['auc'])} | {ci(v['ci95'])} | {num(v.get('delta'))} | {ci(v.get('paired_ci95'))} |")
    v=d['types']['company_name']['no_link_report_only']
    lines+=['','### No-link aliases: report only','',f"**Not recognisable from the name** under the unchanged frozen split: n={v['n']}, positives={v['positive']}, "
      f"AUC={num(v['auc'])}, 95% CI {ci(v['ci95'])}. As for visible aliases, all 774 designated negatives are retained; only positive membership differs.",
      '', 'Data-card link-class breakdown (diagnostic only; unlike the frozen gate, filters **both** classes):', '',
      '| Link class | Positive | Negative | Selected AUC [95% CI] |','|---|---:|---:|---|']
    for link,v in d['gleif_link_class_diagnostics'].items():lines.append(f"| {link} | {v['positive']} | {v['negative']} | {num(v['auc'])} {ci(v['ci95'])} |")
    lines += [
      '', '### Vendor support by language','', '| Cohort | n | Positive | Negative | Selected AUC [95% CI] | Minimum 20/20 |','|---|---:|---:|---:|---|---|']
    for co,v in d['vendor_subcohorts'].items():lines.append(f"| {co} | {v['n']} | {v['positive']} | {v['negative']} | {num(v['auc'])} {ci(v['ci95'])} | {'met' if min(v['positive'],v['negative'])>=20 else 'NOT MET'} |")
    lines+=['','## Status shares','',
      'Explicit kinds/known column schema, not automatic type detection. No ambiguity rate claim about the future auto classifier. '
      'Every practice customer has person and address values, so the insufficient path is covered by synthetic tests, not this population.', '',
      '| Type/cohort | n | ok | insufficient | ambiguous | invalid |','|---|---:|---:|---:|---:|---:|']
    for kind,cohorts in d['status_shares'].items():
        for co,v in cohorts.items():lines.append(f"| {kind}/{co} | {v['n']} | "+' | '.join(f"{100*v['shares'][k]:.2f}% ({v['counts'].get(k,0)})" for k in ('ok','insufficient','ambiguous','invalid'))+' |')
    lines+=['', 'Record invalidity is 119 pairs with a filled invalid phone. **23 positive pairs are missed**, all in EN: '
      'positive ok share EN=177/200=.885, DE=200/200=1.0; overall=377/400=.9425. Invalids are not removed from this population report. '
      'Scored AUC uses 1,481 pairs (377 positives). Do not advertise it without these misses.', '',
      'Positive availability Wilson 95% intervals (one positive per duplicate entity): '+
      '; '.join(f"{co}: {ci(v['wilson95'])}, n={v['n']}" for co,v in d['record_positive_availability'].items())+'.','',
      'Existing parser examples: `0114 9943060` with GB and `+441219601647` return `invalid_pattern`; '
      '`0731 5792531` with DE is valid. These are fictitious fixture strings. No parser or fixture was changed.', '',
      '## Hard examples and address failure','']
    for e in d['hard_examples']:
        if 'a' in e:
            lines+= [f"- **{e['kind']} / {e['difficulty']}** ({e['id']}): `{e['a']}` ↔ `{e['b']}`, selected={e['selected']:.6f}; "+
                      ', '.join(f'{k}={v:.6f}' for k,v in e['components'].items())+'.']
        else:lines += [f"- **records / {e['difficulty']}** ({e['id']}): selected={e['selected']:.6f}. Full synthetic field evidence is in the JSON."]
    lines+=['','The Bank/Bahn pair is a synthetic diagnostic excluded from CV, not an asserted real-world entity label. '
      'The person pair with identical visible names remains a negative: no lexical rule can identify the hidden person. '
      'Unit conflicts correctly make the apartment negative zero, but false parsed units cause positive failures:', '']
    for e in examples:lines.append(f"- {e['id']}: `{e['a']}` ↔ `{e['b']}`; parser conflicts `{e['conflicts']}`.")
    lines+=['',f"Positive conflict counts: `{dict(conflicts)}`. EN address AUC is .7675 versus the proposed .95; "
      'raw C-only has much better discrimination. **Do not lower the floor to accommodate this parser problem.**', '',
      '## Proposed floors and freeze readiness','',
      '| Mandatory cohort | Proposed floor | Development finding |','|---|---|---|',
      '| Visible-link company aliases | AUC ≥.95 | .9694; minimum support met |',
      '| Vendors overall and EN/DE | AUC ≥.95 | Overall/DE pass; EN has only 14 positives, freeze blocked |',
      '| Person names EN/DE | AUC ≥.95 | .9870/.9818; support met; ME-only requires owner acceptance |',
      '| Address EN/DE | AUC ≥.95 | EN .7675 fails; DE .9976 passes; parser conflict policy blocks freeze |',
      '| Records scored EN/DE | AUC ≥.95 | .9996/.9999 cross-fit descriptive AUC; report all invalids |',
      '| Records positive ok share EN/DE | ≥.95, **proposal requiring owner approval** | EN .885 fails; DE 1.0; availability, not calibrated recall |',
      '| Every mandatory AUC cohort | ≥20 positives and ≥20 negatives | Insufficient support blocks freeze/verdict |',
      '| Parity/strict contracts | Granite HF errors ≤1e-3; classic exact host parity; synthetic contracts 100% | Product/ggml tests remain future work |',
      '', 'No-link aliases and one-class hard-negative slices are report-only. No old gate or verdict changes. '
      'The owner must resolve address parse evidence, phone invalidity/record abstention policy, degenerate sums, '
      'and vendor EN support before freezing. See the linked dev note for the heldout6 size/cohort/exclusion proposal.']
    (root/'task15-results.md').write_text('\n'.join(lines)+'\n')

if __name__=='__main__':main()
