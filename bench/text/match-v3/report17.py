"""Render evidence without changing the frozen selection or rules."""
from run17 import *
r=load(OUT/'results.json');rejected=load(OUT/'rejected-diagnostics.json');probes=load(OUT/'probes.json');freeze=r['selection']
rows=load(STAGE.parent/'task16/materials.json');ev=load(STAGE/'evidence.json')
base=np.array([0 if x['conflicts'] else .6*x['features']['C']+.1*x['features']['JW']+.3*x['features']['ME'] for x in rows])
configs={m:c['config'] for m,c in freeze['selected'].items() if c};configs.update({m:x['config'] for m,x in rejected.items()})
scores={m:np.array([min(b,c['cap']) if conflict(e,c) else b for e,b in zip(ev,base)]) for m,c in configs.items()}
def f(x):return f'{x:.6f}'
def ci(x,key='mean'):return f"{f(x[key])} [{f(x['ci95'][0])}, {f(x['ci95'][1])}]"
lines=['# Task 17: material product-kind development experiment','','Development only; no product code, exam access, floor change or benchmark. Fixed task-16 base: `.60 C + .10 JW + .30 ME`, after the existing explicit attribute veto. Granite HF fp32, pinned `a9cb5338491faf32b73dd17b714a31821c021bbf`; 8 CPU threads. Existing task-16 input hashes identify the read-only lane-E c75c71f material data.','','## Recommendation','','Recommend **C (AND)** as a limited, development-selected BOM cap: both heads available, head cosine < .80, and different nearest prototype kinds; cap at .25. The selected prototype margin is **zero**, so it is agreement between two weak signals, not a calibrated confident kind classifier. Do not describe this as a solved assembly/spare veto or freeze a generalisation floor yet. It misses every spare-vs-finished negative and all three novel negative probes.','','A: head cosine < .80, cap .75. B and high-confidence OR have no beneficial admissible setting; their strongest rejected settings are shown explicitly below, never recommended. The safe B/OR result is no-op. No coefficients were fitted; only the declared threshold/cap grid was selected.','','## Fixed methods and protocol','','`kind17.py` contains the complete reviewed root lexicon and abbreviation table. It segments compounds recursively, allowing empty/n/s/en/es/er/e links, and takes the last recognised noun before for/of/with/für/mit. KR-PUMPE, GLRD, C-pump, Impell. and O-Rg are expanded. This is a conservative lexicon-assisted head approximation, not a full German compound or English POS parser. Unknown heads abstain; unknown modifiers, typos and noun ordering remain limitations. The lexicon maps words to heads, never to kinds.','','Attribute-like tokens containing digits and standalone unit labels are removed for the new signals; the pre-existing attribute parser still governs the score veto. This deliberately conservative stripping can also discard product codes. Series names are not enumerated or used as labels. B uses the remaining phrase without A’s abbreviation expansion. Each prototype kind is an equally averaged, normalized DE/EN vector; nearest kind and top-two cosine margin are reported, not probabilities. Component and spare are overlapping concepts.','','Prototypes:']
for k,v in PROTOTYPES.items():lines.append(f'- **{k}:** '+ ' / '.join(v))
lines+=['','C_AND requires A and B. C_OR_HIGH uses head threshold minus .10 OR prototype margin plus .05. All four candidates were specified before scores. The protocol is in `../protocol17.json`: five repeats × three source-MATNR grouped folds; macro validation-fold reduction across EN/DE × BOM/spare; one-SE simplification B→A→AND→OR, then conservative constants. Admission across development validation predictions: ≤1% positives capped and mean drop ≤.005 per language, AUC drop ≤.001, ≤2.5% capped per perturbation. No check/exam rows. Admission and selection reuse development folds, so these are selection estimates, not nested unbiased accuracy estimates. Source grouping is conditional on the fixed candidate pool; right-side entities may recur across folds.','','10,000 paired source-cluster bootstrap draws give descriptive 95% intervals. Labels/languages of a source remain together. Per-kind AUC compares that negative kind against all 480 positives of its language; shared positives make the rows dependent. Perfect [1,1] empirical bootstrap intervals do not establish perfect population accuracy. Cross-language has 192 positives and no negatives: AUC cannot be estimated.','','## Chosen constants and CV reduction','','| Candidate | Constants | Macro reduction ± repeat SE | Status |','|---|---|---|---|']
for m,c in freeze['selected'].items():lines.append(f"| {m} | {c['config'] if c else 'no-op'} | {f(c['mean'])+' ± '+f(c['se']) if c else '0'} | {'admitted' if c else 'no beneficial admissible setting'} |")
lines+=['','## AUC by language','','Each language: n=2,208, 480 positives / 1,728 negatives. B* and OR* mean strongest rejected diagnostics.','','| Method | EN AUC [95% CI] | DE AUC [95% CI] |','|---|---|---|']
for m in ('base','A','B','C_and','C_or_high'):
    x=rejected[m] if m in rejected else r['methods'][m]
    lines.append(f"| {m+('*' if m in rejected else '')} | {ci(x['cohorts']['EN'],'auc')} | {ci(x['cohorts']['DE'],'auc')} |")
lines+=['','## BOM/spare scores and reductions','','| Method | Language/kind | n | Mean score [95% CI] | Mean drop [paired 95% CI] | Capped |','|---|---|---|---|---|---|']
for m in ('base','A','B','C_and','C_or_high'):
    groups=rejected[m]['groups'] if m in rejected else r['methods'][m]['hard_negatives']
    for key,x in groups.items():
        if 'bom_' not in key and 'spare_' not in key:continue
        value=x['score'] if m in rejected else x
        lines.append(f"| {m+('*' if m in rejected else '')} | {key} | {value['n']} | {ci(value)} | {ci(x['drop'])} | {x['capped']} |")
lines+=['','## AUC by negative kind and language','','| Cohort/kind | Base | A | B* | AND | OR* |','|---|---|---|---|---|---|']
for key in r['methods']['base']['hard_negatives']:
    vals=[]
    for m in ('base','A','B','C_and','C_or_high'):
        x=rejected[m]['groups'][key] if m in rejected else r['methods'][m]['hard_negatives'][key]
        vals.append(ci(x['auc'],'auc'))
    lines.append('| '+key+' | '+' | '.join(vals)+' |')
lines+=['','## Duplicate loss (all six perturbations, n=80 each/language)','','Entries are capped count / mean score drop. B*/OR* remain rejected.','','| Cohort/perturbation | A | B* | AND | OR* |','|---|---|---|---|---|']
for key in r['methods']['base']['positives']:
    vals=[]
    for m in ('A','B','C_and','C_or_high'):
        x=rejected[m]['groups'][key] if m in rejected else r['methods'][m]['positives'][key]
        vals.append(f"{x['capped']}/80 / {f(x['drop']['mean'])}")
    lines.append('| '+key+' | '+' | '.join(vals)+' |')
lines+=['','Full mean-loss and score intervals are in `results.json` and `rejected-diagnostics.json`. AND loses zero across all 960 same-language positives; A caps four. B* caps 62 positives (typos and abbreviations); OR* caps four. Attribute contradictions remain zero.','','## Cross-language (report only)','','| Method | Mean score [95% CI] | Mean loss [paired 95% CI] |','|---|---|---|']
for m in ('base','A','B','C_and','C_or_high'):
    if m in rejected:
        ix=[i for i,x in enumerate(rows) if x['partition']=='diagnostic'];rs=[rows[i] for i in ix];x=dict(score=mean_ci(rs,scores[m][ix]),drop=mean_ci(rs,base[ix]-scores[m][ix]))
    else:x=r['methods'][m]['cross_language_report_only']
    lines.append(f"| {m+('*' if m in rejected else '')} | {ci(x['score'])} | {ci(x['drop'])} |")
# Deliberately include successes, missed hard negatives, worst positive damage and all perturbations.
indices=[]
for co in ('EN','DE'):
    for criterion in ('bom_success','spare_failure'):
        ix=[i for i,x in enumerate(rows) if x['cohort']==co and ('bom' in x['difficulty'] if criterion=='bom_success' else 'spare' in x['difficulty'])]
        indices.append(max(ix,key=lambda i:base[i]-scores['C_and'][i] if criterion=='bom_success' else base[i]))
for m in ('A','B','C_or_high'):
    ix=[i for i,x in enumerate(rows) if x['label'] and i not in indices];indices.append(max(ix,key=lambda i:base[i]-scores[m][i]))
for d in sorted({x['difficulty'] for x in rows if x['label'] and x['partition']=='dev'}):
    indices.append(next(i for i,x in enumerate(rows) if x['difficulty']==d and i not in indices))
indices.extend([next(i for i,x in enumerate(rows) if x['partition']=='diagnostic'),next(i for i,x in enumerate(rows) if x['conflicts'])])
examples=[dict(a=rows[i]['a'],b=rows[i]['b'],id=rows[i]['id'],label=rows[i]['label'],evidence=ev[i],base=float(base[i]),scores={m:float(v[i]) for m,v in scores.items()}) for i in indices];assert len(examples)==15
dump(OUT/'examples.json',examples)
lines+=['','## Fifteen before/after examples, including failures','','B*/OR* are rejected settings. Evidence (heads, cosine, kinds, margins) is in `examples.json`.','','| Label | A text | B text | Before | A | B* | AND | OR* |','|---|---|---|---|---|---|---|---|']
for x in examples:lines.append('| '+str(x['label'])+' | '+x['a']+' | '+x['b']+' | '+f(x['base'])+' | '+' | '.join(f(x['scores'][m]) for m in ('A','B','C_and','C_or_high'))+' |')
novel=['wechselkassette','austauschpatrone','bundle'];corpus=' '.join(x[k].casefold() for x in rows for k in ('a','b'))+' '+str(PROTOTYPES).casefold()+' '+str(ROOTS).casefold()
assert all(w not in corpus for w in novel)
lines+=['','## Reserved synthetic generalisation probes','','Authored before scoring, encoded only after `selection-freeze.json` was written; its SHA256 is recorded in `probes.json`. Wechselkassette, Austauschpatrone and bundle do not occur in the development texts, head lexicon or prototypes. Baugruppe would not be an honest unseen word because it is a requested prototype. These are self-authored diagnostics, not independent blind evidence or words unseen by pretrained Granite. No rule changed after the probe outcomes.','','All three uppercase/reordered positive probes are preserved. **All three assembly-versus-new-spare negatives are missed by the selected AND rule**, because A abstains. Granite B assigns the novel words to spare with margins .0855–.1199, versus assembly for the full pumps; B therefore shows useful semantic generalisation, but its development false positives prevent enabling it alone. These probes test conflict activation, not fresh full C/JW/ME scores.','','| Label | A | B | AND conflict | Prototype kinds |','|---|---|---|---|---|']
for p in probes['rows']:lines.append(f"| {p['label']} | {p['a']} | {p['b']} | {p['conflicts']['C_and']} | {' / '.join(x['kind'] for x in p['evidence']['prototypes'])} |")
lines+=['','## Decisions and limits','','- Adopted: conservative address evidence veto from task16; preserve units/sub-building evidence, country hints, and no conflict from a missing unit. Strict-invalid phones remain invalid. Fixture repairs and 46 EN vendor positives are pending lane E; no unannounced replacement data was assumed.','- Recommend AND only as an explicitly limited BOM safeguard; keep spare detection unresolved. Alternative: retain the attribute-only baseline until broader component/spare development data are available. Do not enable prototype-only or OR.','- Owner decision: whether the limited safeguard is useful enough to freeze. Recommendation: retain it as the leading development candidate, request broader unknown-head and complete-versus-spare positives/negatives before freezing a general product-kind rule. A zero prototype margin is not defensible as standalone confidence.','- Proposed AUC/attribute floors from task16 stay proposals and unchanged. No BOM/spare or novel-word floor is justified by these data; do not lower an exam floor to accommodate these failures.','- No product code, learned weights, new model, commits, uploads or throughput claims. Reproduction: run `run17.py`, then `rejected17.py`, then `report17.py` in the pinned uv export environment with all thread limits set to 8. The local selection artifact precedes probes; it is not an owner gate-freeze commit.']
(OUT/'report.md').write_text('\n'.join(lines)+'\n')
dump(OUT/'provenance.json',dict(input_sha256=hashlib.sha256((STAGE.parent/'task16/materials.json').read_bytes()).hexdigest(),probe_novelty_checked=novel,model='ibm-granite/granite-embedding-278m-multilingual',revision='a9cb5338491faf32b73dd17b714a31821c021bbf',threads=8))
print('report written')
