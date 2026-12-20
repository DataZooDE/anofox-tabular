"""Small independent one-/three-label and empty-input graph contract cases."""
import argparse
from pathlib import Path
import torch
from reference import load, Graph, batch, decode, write, REVISION
p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
m=load(a.source);g=Graph(m).eval();records=[]
cases=[('one-label','Send 3 steel bolts.',['product']),('three-label','Bitte 5 Schrauben nach München liefern.',['product','quantity','city']),('empty','',['city'])]
with torch.inference_mode():
    for rid,text,labels in cases:
        b,meta,feed=batch(m,text,labels);logits,counts=g(**feed)
        decoded=decode(m,b,meta,text,labels,logits,counts)
        public=m.batch_extract_entities([text],labels,threshold=.5,include_spans=True,include_confidence=True)[0]['entities']
        expected={(l,len(text[:s['start']].encode()),len(text[:s['end']].encode())) for l,ss in public.items() for s in ss}
        assert expected=={(s['label'],s['start'],s['end']) for s in decoded}
        record=dict(byte_offset=0,text=text,schema_tokens=b.schema_tokens_list[0][0],words=b.text_tokens[0],word_offsets=[[len(text[:start].encode()),len(text[:end].encode())] for start,end in zip(b.start_mappings[0],b.end_mappings[0])],inputs={k:dict(shape=list(v.shape),data=v.flatten().tolist()) for k,v in feed.items()},logits=logits.flatten().tolist(),counts=counts.flatten().tolist(),decoded=decoded)
        records.append(dict(record_id=rid,text=text,labels=labels,windows=[record]))
write(a.output,dict(source_revision=REVISION,records=records))
