# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy==2.5.5"]
# ///
"""Reference ggml q6_K encoder for Gather tables: uv run tools/q6_k.py table.npy table.q6.

A literal float32 implementation of quantize_row_q6_K_ref and its make_qx_quants
(rmse_type=1, no importance weights) in vendor/ggml/src/ggml-quants.c. Rows must
contain a multiple of 256 values. Output is little-endian block_q6_K, with no
container header. This correctness reference is intentionally slow; use the C++
QuantizeQ6_K helper for full checkpoints. See vendor/ggml/LICENSE (MIT).
"""
# Reference algorithm: Copyright (c) 2023-2026 The ggml authors.
# SPDX-License-Identifier: MIT (see vendor/ggml/LICENSE).
import argparse
from pathlib import Path
import numpy as np

F = np.float32
EPS = F(1e-15)


def nearest_int(value):
    """ggml's float32 bias-and-bit-extract rounding, including nearest-even ties."""
    biased = F(F(value) + F(12582912))
    return (int(biased.view(np.uint32)) & 0x007fffff) - 0x00400000


def make_qx_quants(x):
    """16 values, nmax=32, rmse_type=1: weighted scale search, in C evaluation order."""
    amax, signed_max = F(0), F(0)
    for value in x:
        if abs(value) > amax:
            amax, signed_max = abs(value), value
    if amax < EPS:
        return F(0), [0] * 16

    def evaluate(iscale):
        levels, sumlx, suml2 = [], F(0), F(0)
        for value in x:
            level = max(-32, min(31, nearest_int(F(iscale * value))))
            levels.append(level + 32)
            weight = F(value * value)
            sumlx = F(sumlx + F(F(weight * value) * F(level)))
            suml2 = F(suml2 + F(F(weight * F(level)) * F(level)))
        return levels, sumlx, suml2

    levels, sumlx, suml2 = evaluate(F(F(-32) / signed_max))
    scale = F(sumlx / suml2) if suml2 else F(0)
    best = F(scale * sumlx)
    for step in range(-9, 10):
        if step == 0:
            continue
        iscale = F(-F(F(32) + F(F(.1) * F(step))) / signed_max)
        candidate, sumlx, suml2 = evaluate(iscale)
        if suml2 > 0 and F(sumlx * sumlx) > F(best * suml2):
            levels = candidate
            scale = F(sumlx / suml2)
            best = F(scale * sumlx)
    return scale, levels


def quantize_q6_k(values: np.ndarray) -> bytes:
    """Pack fp32 ONNX rows exactly as ggml's unweighted q6_K reference quantizer."""
    values = np.asarray(values, dtype=np.float32)
    if values.ndim != 2 or not all(values.shape) or values.shape[1] % 256:
        raise ValueError("q6_K requires a nonempty 2-D tensor with columns divisible by 256")
    # The reference compares squares of weighted sums of x^3; extreme values overflow those f32 intermediates.
    if not np.isfinite(values).all() or np.max(np.abs(values)) > F(1e5):
        raise ValueError("q6_K requires finite weights with absolute value <= 1e5")
    output = bytearray()
    for block in np.ascontiguousarray(values).reshape(-1, 256):
        scales, levels = [], []
        max_abs_scale, max_scale = F(0), F(0)
        for group in block.reshape(16, 16):
            scale, group_levels = make_qx_quants(group)
            scales.append(scale)
            levels.extend(group_levels)
            if abs(scale) > max_abs_scale:
                max_abs_scale, max_scale = abs(scale), scale
        if max_abs_scale < EPS:
            output.extend(bytes(210))
            continue
        iscale = F(F(-128) / max_scale)
        d = np.array(F(F(1) / iscale), dtype="<f2")
        quant_scales = [min(127, nearest_int(F(iscale * scale))) for scale in scales]
        for j in range(16):
            group_d = F(F(d) * F(quant_scales[j]))
            if group_d == 0:
                continue
            for i in range(16):
                level = nearest_int(F(block[16 * j + i] / group_d))
                levels[16 * j + i] = max(-32, min(31, level)) + 32
        ql, qh = bytearray(128), bytearray(64)
        for j in range(0, 256, 128):
            for i in range(32):
                a, b, c, e = (levels[j + i + offset] for offset in (0, 32, 64, 96))
                ql[j // 2 + i] = (a & 15) | ((c & 15) << 4)
                ql[j // 2 + i + 32] = (b & 15) | ((e & 15) << 4)
                qh[j // 4 + i] = (a >> 4) | ((b >> 4) << 2) | ((c >> 4) << 4) | ((e >> 4) << 6)
        output.extend(ql)
        output.extend(qh)
        output.extend(np.array(quant_scales, dtype=np.int8).tobytes())
        output.extend(d.tobytes())
    return bytes(output)


def golden_tensor():
    rng = np.random.default_rng(815)
    values = rng.standard_normal((8, 512)).astype(np.float32)
    values[0] = 0
    values[1] = np.tile(np.arange(-128, 128, dtype=np.float32) / F(32), 2)
    values[2, :256] = F(1e-16)
    values[2, 256:] = F(-1e-14)
    values[3, :256] *= F(1e-8)  # half scale underflow retains the initial group levels
    values[3, 256:] = -values[1, :256]
    for group in range(32):
        values[4, group * 16:(group + 1) * 16] *= F(2.0 ** (group % 12 - 6))
    values[5, :256] = 1
    values[5, 256:] = -1
    values[6, :16] = np.array([-.5, .5, -1.5, 1.5, -15.5, 15.5, -31.5, 31.5] * 2, np.float32)
    values[6, 16:32] = np.nextafter(values[6, :16], F(0))
    values[6, 32:48] = np.nextafter(values[6, :16], F(np.inf))
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", nargs="?", type=Path)
    parser.add_argument("output", nargs="?", type=Path)
    parser.add_argument("--write-golden", action="store_true")
    parser.add_argument("--check-golden", action="store_true")
    args = parser.parse_args()
    if args.write_golden or args.check_golden:
        path = Path(__file__).resolve().parents[1] / "test/fixtures/q6"
        values = golden_tensor()
        for name, data in [("reference.f32", values.astype("<f4").tobytes()), ("reference.q6", quantize_q6_k(values))]:
            target = path / name
            if args.check_golden:
                if target.read_bytes() != data:
                    raise SystemExit(f"{target}: differs")
            else:
                path.mkdir(exist_ok=True)
                target.write_bytes(data)
        print("q6_K reference: 4096 values, 3360 packed bytes, golden matches" if args.check_golden else "wrote q6_K reference")
        return
    if args.input is None or args.output is None:
        parser.error("input.npy and output.q6 are required")
    args.output.write_bytes(quantize_q6_k(np.load(args.input, allow_pickle=False)))


if __name__ == "__main__":
    main()
