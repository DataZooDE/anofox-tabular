"""Value-verified initializer mapping, following anofox-decide export_julia/weight_free.py.

Constant folding puts Linear transposes directly in MatMul B, making the adapter's
packed-weight layout explicit. Every initializer must match a source parameter.
"""
import hashlib
import numpy as np
import onnx
from onnx import numpy_helper


def signature(a):
    return (a.shape, a.dtype.str, hashlib.sha256(np.ascontiguousarray(a).tobytes()).digest())


def tensor_map(proto, state):
    index = {}
    for key, a in state.items():
        index.setdefault(signature(a), []).append((key, False))
        if a.ndim == 2:
            index.setdefault(signature(a.T), []).append((key, True))
    result = {}
    for init in proto.graph.initializer:
        a = numpy_helper.to_array(init)
        named = init.name.removeprefix("model.")
        if named in state and np.array_equal(a, state[named]):
            key, transpose = named, False
        else:
            matches = index.get(signature(a), [])
            if len(matches) != 1:
                raise ValueError(f"{init.name}: expected unique source match, got {matches}")
            key, transpose = matches[0]
        expected = state[key].T if transpose else state[key]
        if a.shape != expected.shape or not np.array_equal(a, expected):
            raise ValueError(f"{init.name}: source mismatch")
        result[init.name] = dict(key=init.name, source_key=key, source_transposed=transpose, logical_shape=list(a.shape))
    return result


def externalize(proto):
    proto.doc_string = ""
    proto.graph.doc_string = ""
    for node in proto.graph.node:
        node.doc_string = ""
    for init in proto.graph.initializer:
        for field in ("raw_data", "float_data", "int32_data", "int64_data", "double_data"):
            init.ClearField(field)
        init.data_location = onnx.TensorProto.EXTERNAL
        del init.external_data[:]
        entry = init.external_data.add()
        entry.key, entry.value = "location", "model.q8_0.safetensors"
    return proto
