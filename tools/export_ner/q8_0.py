# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy==2.5.5"]
# ///
"""Reference ggml q8_0 encoder: uv run tools/q8_0.py input.npy output.q8 [--transpose].

Each row must contain a multiple of 32 float32 values. MatMul B and Gemm transB=0
need --transpose; Gather and Gemm transB=1 use original rows. Output is little-endian.
No quantization metadata/header is added: callers retain the ONNX shape and layout.
"""
import argparse
from pathlib import Path
import numpy as np


def quantize_q8_0(values: np.ndarray) -> bytes:
    """The vendored quantize_row_q8_0_ref, including float32 intermediates and roundf ties away from zero."""
    values = np.asarray(values, dtype=np.float32)
    if values.ndim != 2 or not all(values.shape) or values.shape[1] % 32:
        raise ValueError("q8_0 requires a nonempty 2-D tensor with columns divisible by 32")
    if not np.isfinite(values).all():
        raise ValueError("q8_0 requires finite values")
    blocks = np.ascontiguousarray(values).reshape(-1, 32)
    amax = np.max(np.abs(blocks), axis=1)
    d = amax / np.float32(127)
    inv = np.zeros_like(d)
    with np.errstate(over="ignore", divide="ignore", under="ignore"):
        np.divide(np.float32(1), d, out=inv, where=amax != 0)
        scales = d.astype("<f2")
    if not np.isfinite(inv).all() or not np.isfinite(scales).all():
        raise ValueError("q8_0 scale or reciprocal is not finite")
    scaled = blocks * inv[:, None]
    # floor(abs(x)+0.5) in f32 can round just-below-half values up. Split the fraction instead.
    mag = np.abs(scaled)
    integral = np.floor(mag)
    rounded = np.copysign(integral + ((mag - integral) >= np.float32(.5)), scaled).astype(np.int8)
    packed = np.empty((len(blocks), 34), dtype=np.uint8)
    packed[:, :2] = scales.view(np.uint8).reshape(-1, 2)
    packed[:, 2:] = rounded.view(np.uint8)
    return packed.tobytes()


def golden_tensor() -> np.ndarray:
    """Exactly representable inputs: zero blocks, signs, ties and values on either side of ties."""
    values = np.zeros((8, 32), np.float32)
    values[1] = np.arange(-16, 16, dtype=np.float32) * np.float32(.25)
    values[2] = np.arange(-16, 16, dtype=np.float32) + np.float32(.5)
    values[2, -1] = 127
    values[3] = -values[2]
    values[4] = np.array([0, .5, -.5, 1.5, -1.5, 126.5, -126.5, 127] * 4, np.float32)
    values[5] = np.nextafter(values[4], np.float32(0))
    values[5, -1] = 127
    values[6] = np.nextafter(values[4], np.float32(np.inf))
    values[6, -1] = 127
    values[7] = np.arange(32, dtype=np.float32) * np.float32(1 / 1024)
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", nargs="?", type=Path)
    parser.add_argument("output", nargs="?", type=Path)
    parser.add_argument("--transpose", action="store_true")
    parser.add_argument("--write-golden", action="store_true")
    parser.add_argument("--check-golden", action="store_true")
    args = parser.parse_args()
    if args.write_golden or args.check_golden:
        path = Path(__file__).resolve().parents[1] / "test/fixtures/q8"
        values = golden_tensor()
        for name, data in [("reference.f32", values.astype("<f4").tobytes()), ("reference.q8", quantize_q8_0(values))]:
            target = path / name
            if args.check_golden:
                if target.read_bytes() != data:
                    raise SystemExit(f"{target}: differs")
            else:
                target.write_bytes(data)
        print("q8_0 reference: 256 values, 272 packed bytes, golden matches" if args.check_golden else "wrote q8_0 reference")
        return
    if args.input is None or args.output is None:
        parser.error("input.npy and output.q8 are required")
    values = np.load(args.input, allow_pickle=False)
    args.output.write_bytes(quantize_q8_0(values.T if args.transpose else values))


if __name__ == "__main__":
    main()
