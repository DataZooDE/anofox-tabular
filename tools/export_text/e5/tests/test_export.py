import sys
from pathlib import Path
import numpy as np
import onnx
import pytest
from onnx import helper, numpy_helper
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from export import pack, save_deterministic
from e5_common import sha

def model():
    weights = [numpy_helper.from_array(np.ones((2,384),np.float32), 'embeddings.word_embeddings.weight'),
               numpy_helper.from_array(np.ones((384,384),np.float32), 'linear')]
    return helper.make_model(helper.make_graph([
        helper.make_node('Gather',['embeddings.word_embeddings.weight','input_ids'],['x']),
        helper.make_node('MatMul',['x','linear'],['hidden'])], 'test',
        [helper.make_tensor_value_info('input_ids',onnx.TensorProto.INT64,[1,3])],
        [helper.make_tensor_value_info('hidden',onnx.TensorProto.FLOAT,[1,3,384])],weights))

def test_vocab_only_and_reproducibility(tmp_path):
    import json
    from safetensors.numpy import load_file
    a=tmp_path/'a'; b=tmp_path/'b';a.mkdir();b.mkdir()
    pack(model(),a);pack(model(),b)
    for name in ('graph.onnx','f32.safetensors','q8.safetensors','f32.map.json','q8.map.json'):
        assert sha(a/name)==sha(b/name)
    mapping=json.loads((a/'q8.map.json').read_text())['initializers']
    assert mapping['embeddings.word_embeddings.weight']['ggml_type']=='q8_0'
    assert mapping['linear']['ggml_type']=='f32'
    assert np.array_equal(load_file(a/'f32.safetensors')['linear'],load_file(a/'q8.safetensors')['linear'])

def test_q6_rejected_for_384_columns():
    sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'export_ner'))
    from q6_k import quantize_q6_k
    with pytest.raises(ValueError,match='256'):
        quantize_q6_k(np.ones((2,384),np.float32))

def test_score_and_auc_ties():
    from evaluate import auc, retrieval
    assert auc([1.,2.],[0.,1.]) == .875
    assert auc([], [0.]) is None
    assert retrieval([1,2,10,11]) == dict(n=4,recall_at_1=.25,recall_at_10=.75)

def test_splits_are_disjoint_and_features_do_not_include_truth():
    from evaluate import prepare
    a,at=prepare('validation');b,bt=prepare('heldout')
    ai={r['record_id'] for r in a['records'] if not r['record_id'].startswith('cat:')}
    bi={r['record_id'] for r in b['records'] if not r['record_id'].startswith('cat:')}
    assert not ai & bi
    assert all(set(r)=={'record_id','text','kind'} for r in a['records']+b['records'])
    assert len(at['materials'])==309 and len(bt['materials'])==291

def test_absolute_and_quantization_gates():
    from evaluate import verdict
    m=dict(materials=dict(all=dict(n=2,recall_at_10=.9)),vendors={},gleif={},minimum_cosine=1)
    gates={'text_embed':{'floors':{'materials.all.recall_at_10':.8}}}
    assert verdict({'hf':m,'f32':m,'q8':m},gates)['q8']['passed']
    import copy
    bad=copy.deepcopy(m);bad['materials']['all']['recall_at_10']=.89
    assert not verdict({'hf':m,'f32':m,'q8':bad},gates)['q8']['passed']
