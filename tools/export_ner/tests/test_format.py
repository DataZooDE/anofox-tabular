"""Byte parity, storage layout and source-map contracts (no model downloads)."""
import json
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import numpy as np
import onnx
import pytest
from onnx import helper, numpy_helper
from q8_0 import golden_tensor, quantize_q8_0
from quantize import dequantize_q8_0, packed_layout
from weight_free import tensor_map, externalize


def test_cpp_reference_byte_parity():
    expected = Path(__file__).with_name("reference.q8").read_bytes()
    assert quantize_q8_0(golden_tensor()) == expected


@pytest.mark.parametrize("transpose", [False, True])
def test_dequantization_layout(transpose):
    original = np.random.default_rng(42).normal(size=(64, 96)).astype(np.float32)
    raw = np.frombuffer(quantize_q8_0(original.T if transpose else original), np.uint8)
    restored = dequantize_q8_0(raw, original.shape, transpose)
    assert restored.shape == original.shape
    assert np.max(np.abs(original-restored)) < .018


def test_keep_nonfinite_and_nonblockable_weights_out():
    with pytest.raises(ValueError):
        quantize_q8_0(np.ones((2, 33), np.float32))
    with pytest.raises(ValueError):
        quantize_q8_0(np.full((2, 32), np.nan, np.float32))


def test_graph_contract():
    weight = np.random.default_rng(1).normal(size=(8, 32)).astype(np.float32)
    init = numpy_helper.from_array(weight.T, "linear_transposed")
    graph = helper.make_graph([helper.make_node("MatMul", ["x", init.name], ["y"])], "test",
        [helper.make_tensor_value_info("x", onnx.TensorProto.FLOAT, ["B", 32])],
        [helper.make_tensor_value_info("y", onnx.TensorProto.FLOAT, ["B", 8])], [init])
    proto = helper.make_model(graph)
    mapping = tensor_map(proto, {"linear.weight": weight})
    assert mapping[init.name]["source_transposed"] is True
    assert packed_layout(proto, init, "linear.weight") is True
    externalize(proto)
    stub = proto.graph.initializer[0]
    assert stub.data_location == onnx.TensorProto.EXTERNAL and not stub.raw_data
    with pytest.raises(ValueError, match="unique source match"):
        tensor_map(helper.make_model(graph), {"wrong": weight+1})


def test_position_embeddings_stay_float():
    init = numpy_helper.from_array(np.ones((512, 32), np.float32), "pos")
    proto = helper.make_model(helper.make_graph([helper.make_node("Gather", ["pos", "ids"], ["y"])], "g",
        [helper.make_tensor_value_info("ids", onnx.TensorProto.INT64, ["B", "T"])], [], [init]))
    assert packed_layout(proto, init, "embeddings.position_embeddings.weight") is None
    assert packed_layout(proto, init, "embeddings.word_embeddings.weight") is False


def test_mixed_export_keeps_other_weights_unchanged(tmp_path):
    from quantize import pack
    from safetensors import safe_open
    weights = {
        'embeddings.word_embeddings.weight': np.arange(512, dtype=np.float32).reshape(2, 256) / 512,
        'embeddings.position_embeddings.weight': np.ones((2, 256), np.float32),
        'embeddings.token_type_embeddings.weight': np.ones((2, 256), np.float32),
        'linear.weight': np.ones((256, 64), np.float32),
        'norm.weight': np.ones(256, np.float32),
    }
    nodes = [helper.make_node('Gather', [n, 'ids'], [n + '.out']) for n in list(weights)[:3]]
    nodes += [helper.make_node('MatMul', ['x', 'linear.weight'], ['linear.out']),
              helper.make_node('Mul', ['x', 'norm.weight'], ['norm.out'])]
    proto = helper.make_model(helper.make_graph(nodes, 'mixed',
        [helper.make_tensor_value_info('ids', onnx.TensorProto.INT64, ['B', 'T']),
         helper.make_tensor_value_info('x', onnx.TensorProto.FLOAT, ['B', 'T', 256])], [],
        [numpy_helper.from_array(a, n) for n, a in weights.items()]))
    full = tmp_path / 'fp32.onnx'
    onnx.save(proto, full)
    mapping = {'format_version': 1, 'initializers': {n: dict(key=n, source_key=n,
        source_transposed=False, logical_shape=list(a.shape)) for n, a in weights.items()}}
    (tmp_path / 'tensor_map.json').write_text(json.dumps(mapping))
    pack(full, tmp_path)
    mapping = json.loads((tmp_path / 'tensor_map.json').read_text())
    with safe_open(tmp_path / 'model.q8_0.safetensors', framework='numpy') as packed:
        entry = mapping['initializers']['embeddings.word_embeddings.weight']
        assert entry['ggml_type'] == 'q6_K'
        assert entry['transposed'] is False
        assert packed.get_tensor(entry['key']).shape == (420,)
        assert mapping['format_version'] == 2
        assert packed.metadata()['format'] == 'anofox-ner-weights-v2'
        for n in ['embeddings.position_embeddings.weight', 'embeddings.token_type_embeddings.weight', 'norm.weight']:
            assert mapping['initializers'][n]['ggml_type'] == 'f32'
            np.testing.assert_array_equal(packed.get_tensor(n), weights[n])
        assert mapping['initializers']['linear.weight']['ggml_type'] == 'q8_0'
        assert packed.get_tensor('linear.weight').tobytes() == quantize_q8_0(weights['linear.weight'].T)


def test_q6_python_cpp_fixture_and_decoder():
    from q6_k import golden_tensor as q6_golden, quantize_q6_k
    from quantize import dequantize_q6_k
    expected = Path(__file__).with_name('reference.q6').read_bytes()
    values = q6_golden()
    assert quantize_q6_k(values) == expected
    restored = dequantize_q6_k(np.frombuffer(expected, np.uint8), values.shape, False)
    assert restored.dtype == np.float32
    assert np.linalg.norm(restored-values) / np.linalg.norm(values) < .03
    np.testing.assert_array_equal(restored[0], np.zeros(512, np.float32))
    with pytest.raises(ValueError):
        dequantize_q6_k(np.frombuffer(expected, np.uint8), values.shape, True)
    with pytest.raises(ValueError):
        dequantize_q6_k(np.zeros(210, np.uint8), (1, 256*2), False)
    with pytest.raises(ValueError):
        dequantize_q6_k(np.zeros(210, np.uint8), (2, 128), False)


def test_q6_native_matches_python_and_independent_decoder():
    from q6_pack import native_library, quantize_q6
    from q6_k import quantize_q6_k
    from quantize import dequantize_q6_k
    import ctypes
    lib = native_library()
    if lib is None:
        pytest.skip('Build lower_check to test the native helper')
    ptr = ctypes.POINTER(ctypes.c_float)
    lib.ner_q6_roundtrip.argtypes = [ptr, ptr, ctypes.c_size_t]
    lib.ner_q6_roundtrip.restype = ctypes.c_int
    values = np.random.default_rng(952).normal(size=(3, 768)).astype(np.float32)
    raw = quantize_q6(values)
    assert raw == quantize_q6_k(values)
    restored = dequantize_q6_k(np.frombuffer(raw, np.uint8), values.shape, False)
    native = np.empty_like(values)
    assert lib.ner_q6_roundtrip(values.ctypes.data_as(ptr), native.ctypes.data_as(ptr), values.size) == 0
    np.testing.assert_array_equal(restored, native)
