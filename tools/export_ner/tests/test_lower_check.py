"""Exercise pre-packed Q6_K injection through the standalone C++ loader."""
import json
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import numpy as np
import onnx
from onnx import helper, numpy_helper
import pytest
from safetensors.numpy import save_file
from q6_k import quantize_q6_k

EXECUTABLE = Path('/home/jr/Projects/datazoo/anofox-ggml-adapter-q8/build/ner_lower_check/ner_lower_check')


def test_prepacked_gather_uses_q6_with_f32_automatic_setting(tmp_path):
    if not EXECUTABLE.exists():
        pytest.skip('Build lower_check first')
    values = np.ones((2, 256), np.float32)
    raw = np.frombuffer(quantize_q6_k(values), np.uint8)
    tensor = numpy_helper.from_array(values, 'word')
    tensor.ClearField('raw_data')
    tensor.data_location = onnx.TensorProto.EXTERNAL
    e = tensor.external_data.add()
    e.key, e.value = 'location', 'model.q8_0.safetensors'
    graph = helper.make_model(helper.make_graph([helper.make_node('Gather', ['word', 'input_ids'], ['logits'])], 'q6',
        [helper.make_tensor_value_info('input_ids', onnx.TensorProto.INT64, ['B','T'])],
        [helper.make_tensor_value_info('logits', onnx.TensorProto.FLOAT, ['B','T',256])], [tensor]),
        opset_imports=[helper.make_opsetid('',17)])
    onnx.save(graph, tmp_path/'graph.onnx')
    meta = dict(logical_shape=[2,256], ggml_type='q6_K', transposed=False)
    save_file({'word':raw}, tmp_path/'model.q8_0.safetensors', metadata={
        'format':'anofox-ner-weights-v2', 'tensor:word':json.dumps(meta)})
    (tmp_path/'tensor_map.json').write_text(json.dumps(dict(format_version=2,
        initializers={'word':dict(key='word', **meta)})))
    cases = dict(records=[dict(id='fixture', inputs={'input_ids':[[0,1]]},
        quantized_logits=[values.tolist()], special_tokens_mask=[0,0])])
    (tmp_path/'cases.json').write_text(json.dumps(cases))
    run = subprocess.run([str(EXECUTABLE), str(tmp_path), str(tmp_path/'cases.json'), str(tmp_path/'result.json')],
                         text=True, capture_output=True)
    result = json.loads((tmp_path/'result.json').read_text())
    assert run.returncode == 0, result
    assert result['status'] == 'ok'
    assert result['resident_weight_bytes'] == 420
    assert result['injected_formats'] == {'q6_K':1}
    assert result['gather_weight_type'] == 'F32'
    assert result['max_abs_logit_diff_vs_dequantized_ort'] < .001
