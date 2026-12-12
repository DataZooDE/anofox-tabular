"""Launch the heldout2 ggml scorer once, retaining its raw output on gate failure."""
import argparse
import json
import os
import subprocess
from pathlib import Path
from checkpoint import Checkpoints
from assessment import ROOT,frozen_floors
from reference import sha,write
p=argparse.ArgumentParser();p.add_argument('--directory',type=Path,required=True);p.add_argument('--assets',type=Path,required=True);p.add_argument('--decision',type=Path,required=True);a=p.parse_args()
frozen_floors();decision=json.loads(a.decision.read_text())
if (a.directory/'ggml.json').exists() and (a.directory/'ggml.exit.json').exists():
    raise FileExistsError('Evaluation is complete; report the saved scores instead of restarting')
assert decision['split']=='validation' and not decision['heldout2_accessed']
mode='f32' if decision['decision']=='fp32' else 'q8_vocab'
if mode=='q8_vocab':assert decision['accepted'] and decision['parity_pass'] and decision['all_gates_pass']
hf=json.loads((a.directory/'hf.json').read_text());assert hf['split']=='heldout2'
provenance=json.loads((a.directory/'provenance.json').read_text());assert provenance['decision_sha256']==sha(a.decision)
plan=dict(inputs_sha256=sha(a.directory/'hf.json'),binary_sha256=sha(ROOT/'build/release/test/unittest'),artifacts={name:sha(a.assets/name) for name in ('graph.onnx',mode+'.safetensors',mode+'.map.json')},batch_size=16,threads=16)
store=Checkpoints(a.directory,'ggml',plan)
env=dict(os.environ,DATAZOO_DISABLE_TELEMETRY='1',ANOFOX_TEXT_MATCH_FIXTURES=str(a.assets),
    ANOFOX_TEXT_MATCH_GOLDENS=str(a.directory/'hf.json'),ANOFOX_TEXT_MATCH_OUTPUT=str(a.directory/'ggml.json'),
    ANOFOX_TEXT_MATCH_MODE=mode,ANOFOX_TEXT_MATCH_THREADS='16',ANOFOX_TEXT_MATCH_BATCH='16',ANOFOX_TEXT_MATCH_CHECKPOINTS=str(store.path))
with (a.directory/'ggml.log').open('a') as log:
    result=subprocess.run([str(ROOT/'build/release/test/unittest'),'[text-match-evaluate]'],env=env,stdout=log,stderr=subprocess.STDOUT,pass_fds=(store.lock.fileno(),))
store.close()
# Each batch was durably saved before reporting ranking/numerical failures.
# Preserve those failures; never re-run or silently replace their outputs.
write(a.directory/'ggml.exit.json',dict(exit_code=result.returncode,mode=mode,
    binary_sha256=sha(ROOT/'build/release/test/unittest'),
    artifacts={name:sha(a.assets/name) for name in ('graph.onnx',mode+'.safetensors',mode+'.map.json')},
    output_sha256=sha(a.directory/'ggml.json') if (a.directory/'ggml.json').exists() else None))
print('ggml one-shot exit',result.returncode,flush=True)
raise SystemExit(result.returncode)
