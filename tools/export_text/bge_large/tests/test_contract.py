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

def test_vocab_only_q8_preserves_linear_weights():
    import numpy as np
    from vocab_q8 import quantize_vocabulary
    name='model.roberta.embeddings.word_embeddings.weight'
    tensors={name:np.arange(64,dtype=np.float32).reshape(2,32),
             'linear':np.ones((32,32),dtype=np.float32)}
    mapping={'format_version':2,'initializers':{k:dict(key=k,logical_shape=list(v.shape),ggml_type='f32',transposed=False) for k,v in tensors.items()}}
    packed,out=quantize_vocabulary(tensors,mapping,name)
    assert packed[name].dtype==np.uint8
    assert packed[name].size==68
    assert packed['linear'].tobytes()==tensors['linear'].tobytes()
    assert out['initializers']['linear']['ggml_type']=='f32'
    assert out['initializers'][name]['ggml_type']=='q8_0'
    assert mapping['initializers'][name]['ggml_type']=='f32'

def test_frozen_quality_floor_detects_failure_without_retuning():
    import copy
    from assessment import frozen_floors,assess
    floors=frozen_floors();original=copy.deepcopy(floors)
    metrics={'materials':{c:{'candidate_recall':1.,'top1':1.} for c in ('EN','DE','EN_cross','DE_cross')},
             'gleif':{'other_alias':{'auc':1.}},'vendors':{'all':{'n':2,'positive':1,'auc':1.},'country:PL':{'n':1,'positive':0,'auc':None}}}
    assert assess(metrics,floors)['all_gates_pass']
    metrics['materials']['DE']['top1']=.84
    result=assess(metrics,floors)
    assert not result['all_gates_pass']
    assert [g['metric'] for g in result['gates'] if not g['passed']]==['material.DE.top1']
    assert result['unavailable_auc_cohorts'][0]['cohort']=='country:PL'
    assert floors==original

def test_checkpoint_excludes_concurrent_evaluation(tmp_path):
    from checkpoint import Checkpoints
    store=Checkpoints(tmp_path,'worker',{'inputs':'fixed'})
    with pytest.raises(BlockingIOError):Checkpoints(tmp_path,'worker',{'inputs':'fixed'})
    store.close()

def test_gleif_overlap_strata_and_legal_form_diagnostic():
    from pair_inputs import overlap_counts
    pairs=[dict(legal_name='Alpha GmbH',variant_name='Beta GmbH',is_match='false',is_rename='false'),
           dict(legal_name='Müller AG',variant_name='Mu\u0308ller',is_match='true',is_rename='false'),
           dict(legal_name='Old name',variant_name='New company',is_match='true',is_rename='true')]
    result=overlap_counts(pairs)
    assert result['all']==dict(n=3,zero_token_overlap=1,zero_without_legal_form_tokens=2)
    assert result['alias']['zero_token_overlap']==0
    assert result['rename']['zero_token_overlap']==1
    assert result['negative']['zero_without_legal_form_tokens']==1

def test_durable_checkpoint_resume_and_plan_lock(tmp_path):
    from checkpoint import Checkpoints
    plan={'inputs':'pinned','batch':16}
    store=Checkpoints(tmp_path,'test',plan)
    assert store.read(0) is None
    store.write(0,{'records':[{'id':'one','logit':.25}]})
    with pytest.raises(FileExistsError):store.write(0,{})
    store.close()
    resumed=Checkpoints(tmp_path,'test',plan)
    assert resumed.read(0)['records'][0]['logit']==.25
    resumed.close()
    with pytest.raises(ValueError):Checkpoints(tmp_path,'test',{'inputs':'changed'})

def test_checkpoint_recovers_complete_temporary_but_rejects_partial(tmp_path):
    from checkpoint import Checkpoints
    store=Checkpoints(tmp_path,'test',{'plan':'fixed'})
    (store.path/'0.json.tmp').write_text('{"records":[1]}')
    assert store.read(0)=={'records':[1]}
    assert (store.path/'0.json').exists()
    (store.path/'16.json.tmp').write_text('{"records":[')
    with pytest.raises(ValueError):store.read(16)
    store.close()

def test_hf_resume_does_not_load_or_rescore_completed_pairs(tmp_path,monkeypatch):
    import json
    import once_reference
    from checkpoint import Checkpoints
    from reference import sha
    inputs=tmp_path/'pairs.json'
    inputs.write_text(json.dumps({'split':'heldout2','records':[{'id':'synthetic'}]}))
    plan=dict(inputs_sha256=sha(inputs),source_pins=sha(Path(once_reference.__file__).with_name('source.json')),batch_size=16)
    store=Checkpoints(tmp_path,'hf-bge',plan)
    store.write(0,{'records':[{'id':'synthetic','logit':0.,'score':.5}]});store.close()
    def forbidden(*args):raise AssertionError('completed pair was re-scored')
    monkeypatch.setattr(once_reference,'load',forbidden)
    once_reference.hf(tmp_path,tmp_path)
    assert json.loads((tmp_path/'hf.json').read_text())['records'][0]['score']==.5

def test_descriptive_intervals_do_not_change_gate_values():
    from uncertainty import wilson,auc_interval
    interval=wilson(85,100)
    assert interval['low']==pytest.approx(.7671644,abs=1e-6)
    assert interval['high']==pytest.approx(.9069401,abs=1e-6)
    interval=auc_interval([({'label':1},.9),({'label':1},.3),({'label':0},.5),({'label':0},.1)])
    assert interval['n']==4 and interval['positive']==2
    assert interval['low'] < .75 <= interval['high']
