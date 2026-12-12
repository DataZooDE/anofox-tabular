"""HF CrossEncoder fp32 oracle. Explicit activation and truncation contracts."""
import json
import math
from pathlib import Path
import torch
from sentence_transformers import CrossEncoder
from download import verify, sha, PINS

REVISION=PINS['revision']

def write(path, obj):
    Path(path).write_text(json.dumps(obj,ensure_ascii=False,sort_keys=True,indent=2,allow_nan=False)+'\n')

def sigmoid(x):
    if not math.isfinite(x): raise ValueError('nonfinite logit')
    return 1/(1+math.exp(-x)) if x>=0 else math.exp(x)/(1+math.exp(x))

def load(source):
    verify(source)
    torch.set_num_threads(4)
    torch.set_num_interop_threads(1)
    model=CrossEncoder(str(source),device='cpu',max_length=512,
        local_files_only=True, model_kwargs={'attn_implementation':'eager'})
    model.model.float().eval()
    assert model.model.config.type_vocab_size==1
    assert model.model.config.num_labels==1
    return model

def encode(tokenizer,a,b,limit=512,policy='half',truncate=True):
    if not 4<=limit<=512: raise ValueError('token window must be between 4 and 512')
    if policy=='longest_first':
        # HF's scalar text_pair='' path drops B; list inputs preserve the pair,
        # as CrossEncoder.predict and the backend tokenizer do.
        full={k:v[0] for k,v in tokenizer([a],[b],return_token_type_ids=True).items()}
        if not truncate and len(full['input_ids'])>limit: raise ValueError('pair exceeds window')
        return {k:v[0] for k,v in tokenizer([a],[b],truncation='longest_first',max_length=limit,return_token_type_ids=True).items()}
    if policy!='half': raise ValueError('unknown policy')
    left=tokenizer(a,add_special_tokens=False)['input_ids']
    right=tokenizer(b,add_special_tokens=False)['input_ids']
    budget=(limit-4)//2
    if not truncate and max(len(left),len(right))>budget: raise ValueError('side exceeds half budget')
    ids=tokenizer.build_inputs_with_special_tokens(left[:budget],right[:budget])
    types=tokenizer.create_token_type_ids_from_sequences(left[:budget],right[:budget])
    return dict(input_ids=ids,attention_mask=[1]*len(ids),token_type_ids=types)

class Graph(torch.nn.Module):
    def __init__(self,model):
        super().__init__();self.model=model
    def forward(self,input_ids,attention_mask,token_type_ids):
        return self.model(input_ids=input_ids,attention_mask=attention_mask,token_type_ids=token_type_ids).logits

def feed(tokenizer,rows):
    enc=[encode(tokenizer,r['a'],r['b'],r.get('limit',512),r.get('policy','half')) for r in rows]
    return tokenizer.pad(enc,padding=True,return_tensors='pt'),enc

def predict(model,rows,batch_size=16):
    result=[]
    for start in range(0,len(rows),batch_size):
        chunk=rows[start:start+batch_size]
        inputs,enc=feed(model.tokenizer,chunk)
        with torch.inference_mode(): logits=model.model(**inputs).logits[:,0].tolist()
        for row,tokens,logit in zip(chunk,enc,logits):
            result.append(dict(row,encoding=dict(tokens),logit=logit,score=sigmoid(logit)))
        if start%256==0: print('HF pairs',start,'/',len(rows),flush=True)
    return result
