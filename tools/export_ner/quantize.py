"""Pack only compatible Linear matrices and the word-embedding Gather table."""
import argparse
import json
from pathlib import Path
import numpy as np
import onnx
from onnx import numpy_helper
from safetensors.numpy import save_file
from common import FILES, MODELS, sha256, write_json
from q8_0 import quantize_q8_0


def packed_layout(proto, init, source_key):
    if len(init.dims) != 2 or init.data_type != onnx.TensorProto.FLOAT:
        return None
    layouts = []
    for node in proto.graph.node:
        attrs = {a.name: onnx.helper.get_attribute_value(a) for a in node.attribute}
        for i, name in enumerate(node.input):
            if name != init.name:
                continue
            if node.op_type in ("MatMul", "Gemm") and i == 1:
                layouts.append(node.op_type == "MatMul" or attrs.get("transB", 0) == 0)
            elif (node.op_type == "Gather" and i == 0 and attrs.get("axis", 0) in (0, -2)
                  and source_key.endswith("word_embeddings.weight")
                  and node.input[1] in {v.name for v in proto.graph.input}):
                layouts.append(False)
            else:
                return None
    if not layouts or len(set(layouts)) != 1:
        return None
    transposed = layouts[0]
    return transposed if init.dims[0 if transposed else 1] % 32 == 0 else None


def dequantize_q8_0(raw, shape, transposed):
    """Independent numpy decoder; undo storage transpose to obtain the ONNX tensor."""
    raw = np.asarray(raw, dtype=np.uint8)
    if raw.size != int(np.prod(shape)) // 32 * 34:
        raise ValueError("q8_0 byte length does not match logical shape")
    blocks = raw.reshape(-1, 34)
    scales = blocks[:, :2].copy().view("<f2").astype(np.float32)
    values = blocks[:, 2:].view(np.int8).astype(np.float32) * scales
    values = values.reshape(tuple(reversed(shape)) if transposed else shape)
    return np.ascontiguousarray(values.T if transposed else values)


def pack(full, target):
    proto = onnx.load(full)
    mapping = json.loads((target / "tensor_map.json").read_text())
    tensors, metadata = {}, {"format": "anofox-ner-weights-v1"}
    for init in proto.graph.initializer:
        entry = mapping["initializers"][init.name]
        a = numpy_helper.to_array(init)
        transpose = packed_layout(proto, init, entry["source_key"])
        key = entry["key"]
        entry.update(ggml_type="f32" if transpose is None else "q8_0", transposed=bool(transpose))
        if transpose is None:
            if a.dtype != np.float32:
                raise ValueError(f"Unexpected initializer dtype: {init.name} {a.dtype}")
            tensors[key] = np.ascontiguousarray(a)
        else:
            # Bound temporary packing memory for the multilingual embedding table.
            matrix = np.ascontiguousarray(a.T if transpose else a)
            tensors[key] = np.frombuffer(b"".join(quantize_q8_0(matrix[i:i+1024])
                for i in range(0, len(matrix), 1024)), dtype=np.uint8)
        metadata[f"tensor:{key}"] = json.dumps({k: entry[k] for k in ("logical_shape", "ggml_type", "transposed")}, sort_keys=True)
    save_file(tensors, target / "model.q8_0.safetensors", metadata=metadata)
    write_json(target / "tensor_map.json", mapping)
    print(f"Packed {target.name}: {sum(a.nbytes for a in tensors.values()):,} tensor bytes", flush=True)


def manifest(out):
    result = dict(format_version=1, repository="DataZooDE/anofox-ner-models", hf_revision=None, models={})
    for name, (repo, revision, license_id) in MODELS.items():
        target = out / name
        if not all((target / f).is_file() for f in FILES):
            continue
        files = {f: dict(size=(target / f).stat().st_size, sha256=sha256(target / f)) for f in FILES}
        result["models"][name] = dict(source_repo=repo, source_revision=revision, license=license_id,
            files=files, total_bytes=sum(f["size"] for f in files.values()))
    result["root_files"] = {"README.md": dict(size=(out / "README.md").stat().st_size, sha256=sha256(out / "README.md"))}
    write_json(out / "manifest.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--full", type=Path, required=True)
    parser.add_argument("--target", type=Path, required=True)
    args = parser.parse_args()
    pack(args.full, args.target)
    manifest(args.target.parent)
