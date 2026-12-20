import json
from pathlib import Path
import sys
import numpy as np
import onnx
import pytest
from safetensors.numpy import load_file
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from export import save_deterministic
from normalize import normalize
from reference import merge

def test_safetensors_byte_reproducibility(tmp_path):
    tensors={'b':np.array([3,4],np.float32),'a':np.array([1,2],np.uint8)}
    save_deterministic(tensors,tmp_path/'a',{'z':'last','a':'first'})
    save_deterministic(dict(reversed(list(tensors.items()))),tmp_path/'b',{'a':'first','z':'last'})
    assert (tmp_path/'a').read_bytes()==(tmp_path/'b').read_bytes()
    for key,value in load_file(tmp_path/'a').items():np.testing.assert_equal(value,tensors[key])

def test_rewrites_refuse_other_architectures():
    graph=onnx.helper.make_graph([], 'other', [], [])
    with pytest.raises(ValueError,match='Unrecognized'):
        normalize(onnx.helper.make_model(graph))

def test_merge_keeps_different_labels_and_best_boundary():
    spans=[dict(label='a',start=10,end=20,score=.7),dict(label='a',start=10,end=22,score=.8),dict(label='b',start=10,end=20,score=.6)]
    assert [(s['label'],s['end']) for s in merge(spans)]==[('b',20),('a',22)]
    assert merge(list(reversed(spans)))==merge(spans)
