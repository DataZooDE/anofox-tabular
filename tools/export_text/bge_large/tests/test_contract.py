import sys
from pathlib import Path
import pytest
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from reference import encode, sigmoid
from quality import auc, freeze, evaluate

def test_score():
    assert sigmoid(0) == .5
    assert sigmoid(1000) == 1
    assert sigmoid(-1000) == 0
    with pytest.raises(ValueError): sigmoid(float('nan'))

def test_auc_ties_and_invalid_cohorts():
    assert auc([1,0,1,0],[.9,.5,.5,.1]) == .875
    assert auc([1,0],[.5,.5]) == .5
    assert auc([1,1],[.4,.8]) is None

def test_freeze_is_immutable_and_requires_validation(tmp_path):
    path=tmp_path/'gates.json'
    with pytest.raises(ValueError): freeze(path, {'split':'heldout'})
    report={'split':'validation','metrics':{}}
    freeze(path,report)
    with pytest.raises(FileExistsError): freeze(path,report)

def test_ranking_ties_and_blocker_misses():
    rows=[dict(task='materials',group='x',id='b',label=1,cohort='EN'),
          dict(task='materials',group='x',id='a',label=0,cohort='EN'),
          dict(task='materials',group='y',id='c',label=0,cohort='DE')]
    result=evaluate(rows,[.5,.5,.9])
    assert result['materials']['all']['top1'] == 0
    assert result['materials']['all']['candidate_recall'] == .5

def test_model_pair_template_and_half_budget():
    import json
    from transformers import PreTrainedTokenizerFast
    from tokenizers import Tokenizer
    fixture=Path(__file__).resolve().parents[4]/'test/data/text_match/contract-tokenizer.json'
    data=json.loads(fixture.read_text())
    # The C++ loader only needs pad_id; HF requires its complete serialized padding schema.
    data['padding']=None
    for spec in data['post_processor']['special_tokens'].values():
        spec['id']='<s>' if spec['ids']==[0] else '</s>'
        spec['tokens']=[spec['id']]
    backend=Tokenizer.from_str(json.dumps(data))
    # Use the actual XLM-R Python template helpers, not generic fast-tokenizer defaults.
    from transformers import XLMRobertaTokenizerFast
    tok=XLMRobertaTokenizerFast(tokenizer_object=backend,bos_token='<s>',eos_token='</s>',pad_token='<pad>',unk_token='<unk>')
    assert encode(tok,'aaaaaa','b',8)['input_ids']==[0,4,4,2,2,5,2]
    assert encode(tok,'aaaaaa','b',8,'longest_first')['input_ids']==[0,4,4,4,2,2,5,2]
    assert encode(tok,'','',4)['input_ids']==[0,2,2,2]
    assert encode(tok,'','',4,'longest_first')['input_ids']==[0,2,2,2]
    with pytest.raises(ValueError): encode(tok,'aaa','b',8,truncate=False)
    assert not any(encode(tok,'a','b')['token_type_ids'])

def test_export_deterministic_and_standard_reader(tmp_path):
    import numpy as np
    from safetensors.numpy import load_file
    from export import save_deterministic
    tensors={'b':np.array([3,4],np.float32),'a':np.array([[1,2]],np.float32)}
    save_deterministic(tensors,tmp_path/'a')
    save_deterministic(dict(reversed(list(tensors.items()))),tmp_path/'b')
    assert (tmp_path/'a').read_bytes()==(tmp_path/'b').read_bytes()
    for key,value in load_file(tmp_path/'a').items(): np.testing.assert_equal(value,tensors[key])

def test_freeze_preserves_other_lane(tmp_path):
    import json
    path=tmp_path/'gates.json'
    path.write_text(json.dumps({'text_extract':{'exact_f1_min':.8}}))
    freeze(path,{'split':'validation','metrics':{}})
    gates=json.loads(path.read_text())
    assert gates['text_extract']=={'exact_f1_min':.8}
    assert gates['text_match']['models']['bge-reranker-large']['vendor']['overall_auc_min']==.95
