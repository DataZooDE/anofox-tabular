"""Regenerate the existing small validation-only pair set with pinned HF fp32."""
import argparse,json
from pathlib import Path
from reference import load,predict,write,REVISION
p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
a=p.parse_args();root=Path(__file__).resolve().parents[3]
rows=json.loads((root/'test/data/text_match/xlm_roberta_pairs.json').read_text())['records']
m=load(a.source)
write(a.output,dict(revision=REVISION,split='validation',records=predict(m,rows,4)))
