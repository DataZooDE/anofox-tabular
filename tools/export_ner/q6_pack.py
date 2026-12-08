"""Use the adapter's Q6_K helper for bulk packing, checked against its Python reference.

Set ANOFOX_NER_Q6_LIBRARY to a rebuilt libner_quant_reference.so. If the default
library is absent, use the vendored q6_k.py encoder directly (slow for checkpoints).
"""
import ctypes
from functools import lru_cache
import os
from pathlib import Path
import sys
import numpy as np
from q6_k import golden_tensor, quantize_q6_k

DEFAULT_LIBRARY = Path('/home/jr/Projects/datazoo/anofox-ggml-adapter-q8/build/ner_lower_check/libner_quant_reference.so')


def _pack(lib, values):
    values = np.ascontiguousarray(values, dtype=np.float32)
    if values.ndim != 2 or not all(values.shape) or values.shape[1] % 256:
        raise ValueError('q6_K requires nonempty rows divisible by 256')
    output = np.empty(values.size // 256 * 210, np.uint8)
    status = lib.ner_q6_pack(values.ctypes.data_as(ctypes.POINTER(ctypes.c_float)),
        *values.shape, output.ctypes.data_as(ctypes.POINTER(ctypes.c_uint8)), output.size)
    if status:
        raise ValueError('Adapter QuantizeQ6_K rejected the weights')
    return output.tobytes()


@lru_cache(maxsize=1)
def native_library():
    path = Path(os.environ.get('ANOFOX_NER_Q6_LIBRARY', DEFAULT_LIBRARY))
    if not path.is_file():
        if 'ANOFOX_NER_Q6_LIBRARY' in os.environ:
            raise FileNotFoundError(path)
        print('Q6_K: native helper absent; using slow vendored Python reference', file=sys.stderr, flush=True)
        return None
    if sys.byteorder != 'little':
        raise ValueError('Native packing requires a little-endian host')
    lib = ctypes.CDLL(str(path.resolve()))
    lib.ner_q6_pack.argtypes = [ctypes.POINTER(ctypes.c_float), ctypes.c_size_t, ctypes.c_size_t,
                              ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t]
    lib.ner_q6_pack.restype = ctypes.c_int
    reference = golden_tensor()
    if _pack(lib, reference) != quantize_q6_k(reference):
        raise ValueError('Adapter Q6_K bytes differ from the vendored Python reference')
    print(f'Q6_K: adapter helper {path}; Python reference byte parity passed', file=sys.stderr, flush=True)
    return lib


def quantize_q6(values):
    lib = native_library()
    return quantize_q6_k(values) if lib is None else _pack(lib, values)
