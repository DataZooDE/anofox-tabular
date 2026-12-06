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
