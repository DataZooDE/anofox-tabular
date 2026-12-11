"""Render complete backend/language/label F1 tables from measured JSON, without rounding gates."""
import argparse
import csv
import json
from pathlib import Path
from reference import LABELS
p=argparse.ArgumentParser();p.add_argument('--root',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--before-rule',type=Path);a=p.parse_args()
backends=['pytorch','ggml-f32','ggml-q8'];data={b:json.loads((a.root/(b+'-metrics.json')).read_text()) for b in backends}
a.output.mkdir(parents=True,exist_ok=True)
rows=[dict(backend=b,**r) for b in backends for r in data[b]['metrics']]
with (a.output/'f1.csv').open('w',newline='') as f:
    w=csv.DictWriter(f,fieldnames=list(rows[0]));w.writeheader();w.writerows(rows)
lines=['# GLiNER2 quality results','', 'Threshold 0.5. Exact means identical label and UTF-8 byte bounds. Relaxed means', 'maximum one-to-one matching of the same label at byte IoU ≥ 0.5. Unseen surfaces', 'are label-specific, compared only with validation notes. Detailed counts, precision', 'and recall are in `f1.csv`. These are synthetic integration fixtures.', '']
if a.before_rule:
    lines += ['Results below apply the frozen optional unit-period rule. PyTorch rows mean',
              'upstream raw oracle spans followed by the same C++ post-processing pass.',
              'Raw graph logits/decoded spans remain independently parity-checked.',
              'See [the protocol](rule-protocol.md) and [before-rule tables](before-rule/quality.md).', '',
              '## Before rule / after rule', '',
              '| Backend | Split/cohort | Language | Exact before | Exact after | Relaxed before | Relaxed after |',
              '|---|---|---|---:|---:|---:|---:|']
    for b in backends:
        old=json.loads((a.before_rule/(b+'-metrics.json')).read_text())['metrics']
        for split,cohort in [('validation','all'),('heldout','all'),('heldout','unseen_surface')]:
            for lang in ['EN','DE']:
                def value(rows,kind):
                    return next(r['f1'] for r in rows if r['split']==split and r['cohort']==cohort and r['label']=='all' and r['language']==lang and r['kind']==kind)
                vals=[value(rows,kind) for kind in ['exact','relaxed'] for rows in [old,data[b]['metrics']]]
                lines.append('| '+b+' | '+split+'/'+cohort+' | '+lang+' | '+' | '.join(f'{v:.6f}' for v in vals)+' |')
    lines.append('')
for b in backends:
    lines+=['## '+b,'']
    for split,cohort in [('validation','all'),('heldout','all'),('heldout','unseen_surface')]:
        lines+=['### '+split+' / '+cohort,'','| Label | EN exact | EN relaxed | DE exact | DE relaxed |','|---|---:|---:|---:|---:|']
        for label in ['all']+LABELS:
            vals=[next(r['f1'] for r in data[b]['metrics'] if r['split']==split and r['cohort']==cohort and r['label']==label and r['language']==lang and r['kind']==kind) for lang in ['EN','DE'] for kind in ['exact','relaxed']]
            lines.append('| '+label+' | '+' | '.join(f'{v:.4f}' for v in vals)+' |')
        lines.append('')
    lines+=['### Known boundary weaknesses (held-out)','','| Slice | Gold | Exact hits | Relaxed hits | Exact recall |','|---|---:|---:|---:|---:|']
    for name,r in data[b]['weaknesses'].items():
        recall=f"{r['exact_recall']:.4f}" if r['expected'] else 'not represented'
        lines.append(f"| {name} | {r['expected']} | {r['exact']} | {r['relaxed']} | {recall} |")
    lines.append('')
lines+=['## Boundary policy and possible future changes','',
'Validation annotates German `Stk.` (76) and `St.` (70), including the period.',
'Held-out instead annotates `Stk` (99; 45 followed by a sentence period) and',
'`Stck.` (99). The Stk slice selects those 45 visible `Stk.` contexts but scores the',
'original gold bounds; there are no held-out `St.` spans to measure. This boundary',
'difference makes unconditional period extension particularly inappropriate.', '',
('Only the frozen, flag-controlled unit-period rule was applied; see rule-protocol.md.' if a.before_rule else 'No correction rules were applied.'),
'No DN correction was applied. A future dimension parser or training/schema change',
'would require separate owner approval and validation. Existing boundary errors',
'are retained honestly; no rule was tuned on the new held-out results.']
(a.output/'quality.md').write_text('\n'.join(lines)+'\n')
for b in backends:
    (a.output/(b+'-metrics.json')).write_text(json.dumps(data[b],sort_keys=True,separators=(',',':'))+'\n')
