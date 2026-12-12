"""Record the validation-only precision decision before any heldout2 access."""
import argparse
import csv
import json
from datetime import datetime,timezone
from pathlib import Path
from assessment import ROOT,frozen_floors,enrich_vendors,assess,compare
from reference import sha,write

p=argparse.ArgumentParser();p.add_argument('--stage',type=Path,required=True);p.add_argument('--spike',type=Path,required=True);a=p.parse_args()
floors=frozen_floors()
artifact=json.loads((a.stage/'stage-a/q8_vocab.manifest.json').read_text())
assert artifact['parent_fp32_sha256']==sha(a.stage/'stage-a/f32.safetensors')
for name,meta in artifact['files'].items():
    path=a.stage/'stage-a'/name
    assert path.stat().st_size==meta['bytes'] and sha(path)==meta['sha256'],name

rows=json.loads((a.stage/'validation/hf.json').read_text())['records']
with (a.spike/'validation/vendors.csv').open() as f:vendors=list(csv.DictReader(f))
assert all(r['split']=='validation' for r in vendors)
enrich_vendors(rows,vendors)
actual=json.loads((a.stage/'validation/ggml-q8-vocab.json').read_text())
metrics,hf=compare(rows,actual)
small=json.loads((a.stage/'parity-q8-vocab.json').read_text())
small_input=json.loads((ROOT/'test/data/text_match/bge_large.json').read_text())['records']
expected_rankings=len({r['group'] for r in small_input if r['task']=='materials'})
parity_pass=small['max_score_error']<=floors['fp32_score_max_error'] and small['rankings']==expected_rankings
quality=assess(metrics,floors)
accepted=parity_pass and quality['all_gates_pass']
report=dict(recorded_at=datetime.now(timezone.utc).isoformat(),freeze_commit='195f67e',split='validation',
    heldout2_accessed=False,decision='q8_vocab' if accepted else 'fp32',accepted=accepted,
    parity={k:small[k] for k in ('max_score_error','max_logit_error','rankings')},expected_rankings=expected_rankings,parity_pass=parity_pass,
    validation_parity={k:actual[k] for k in ('max_score_error','max_logit_error','rankings')},
    metrics=metrics,hf_metrics=hf,**quality,
    artifact=artifact,
    evidence_hashes={n:sha(a.stage/n) for n in ('parity-q8-vocab.json','validation/hf.json','validation/ggml-q8-vocab.json')})
write(ROOT/'bench/text/vocab-q8-decision.json',report)
print(json.dumps({k:report[k] for k in ('decision','parity_pass','all_gates_pass','parity')},indent=2))
