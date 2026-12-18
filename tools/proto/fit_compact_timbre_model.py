#!/usr/bin/env python3
"""Fit a compact on-the-fly spectral response model.

The input is either a block-major vocal acceleration matrix (8-byte header +
rows x cols float64 values) or a row-major acceleration matrix without a
header. The output is a compact per-band segmented-sinusoid model that can be
evaluated during synthesis without storing the full matrix on disk.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import time
from pathlib import Path

import numpy as np

BINARY_MAGIC = b"SCTM0003"
BINARY_VERSION = 3
SUPPORTED_DTYPES = ("float32", "float64")
BINARY_DTYPE_FIELD_SIZE = 16


def load_matrix(
    path: Path, rows: int, cols: int, block_width: int, layout: str
) -> np.ndarray:
    expected = rows * cols
    if layout == "block":
        if cols % block_width != 0:
            raise ValueError(f"block_width {block_width} does not divide cols {cols}")
        values = np.memmap(path, dtype="<f8", mode="r", offset=8)
        if values.size != expected:
            raise ValueError(f"expected {expected} float64 values, got {values.size}")
        blocks = cols // block_width
        return values.reshape(blocks, rows, block_width)
    if layout == "row":
        values = np.memmap(path, dtype="<f8", mode="r")
        if values.size != expected:
            raise ValueError(f"expected {expected} float64 values, got {values.size}")
        return values.reshape(rows, cols)
    raise ValueError(f"unsupported matrix layout {layout!r}; supported: block, row")


def band_values(
    matrix: np.ndarray, band: int, block_width: int, layout: str
) -> np.ndarray:
    if layout == "block":
        block = band // block_width
        col = band % block_width
        return matrix[block, :, col]
    return matrix[:, band]


def find_active_bands(
    matrix: np.ndarray, rows: int, cols: int, block_width: int, layout: str
) -> np.ndarray:
    energies = np.zeros(cols, dtype=np.float64)
    if layout == "block":
        blocks, _rows, width = matrix.shape
        for block in range(blocks):
            chunk = np.asarray(matrix[block], dtype=np.float64)
            energies[block * width : (block + 1) * width] = np.einsum(
                "ij,ij->j", chunk, chunk
            )
    else:
        for start in range(0, rows, 1024):
            chunk = np.asarray(matrix[start : start + 1024], dtype=np.float64)
            energies += np.einsum("ij,ij->j", chunk, chunk)
    return np.flatnonzero(energies > 0).astype(np.int32)


def fit_model(
    matrix: np.ndarray,
    active_bands: np.ndarray,
    segments: int,
    rows: int,
    block_width: int,
    layout: str,
    dtype: np.dtype,
    cycles_per_band: float,
) -> tuple[np.ndarray, np.ndarray, float, float, np.ndarray, int]:
    segment_length = math.ceil(rows / segments)
    padded_rows = segments * segment_length
    if rows > padded_rows or rows <= (segments - 1) * segment_length:
        raise ValueError(
            f"invalid segment layout: rows={rows}, segments={segments}, "
            f"segment_length={segment_length}"
        )
    active_bands = np.asarray(active_bands, dtype=np.int32)
    cycles = cycles_per_band * active_bands.astype(np.float64)
    c1 = np.empty((active_bands.size, segments), dtype=np.float64)
    c2 = np.empty((active_bands.size, segments), dtype=np.float64)
    r = np.arange(padded_rows, dtype=np.float64)

    total_energy = 0.0
    residual_energy = 0.0
    max_band_rel = 0.0

    for i, band in enumerate(active_bands):
        x = np.asarray(
            band_values(matrix, int(band), block_width, layout), dtype=np.float64
        )
        if padded_rows > rows:
            x = np.concatenate([x, np.zeros(padded_rows - rows, dtype=np.float64)])
        omega = 2.0 * math.pi * float(cycles[i]) / rows
        sin_r = np.sin(omega * r).reshape(segments, segment_length)
        cos_r = np.cos(omega * r).reshape(segments, segment_length)
        y = x.reshape(segments, segment_length)

        s00 = np.sum(sin_r * sin_r, axis=1)
        s11 = np.sum(cos_r * cos_r, axis=1)
        s01 = np.sum(sin_r * cos_r, axis=1)
        y0 = np.sum(y * sin_r, axis=1)
        y1 = np.sum(y * cos_r, axis=1)
        det = s00 * s11 - s01 * s01
        safe_det = np.where(np.abs(det) < 1e-18, 1.0, det)
        c1_i = (y0 * s11 - y1 * s01) / safe_det
        c2_i = (y1 * s00 - y0 * s01) / safe_det
        c1[i] = c1_i
        c2[i] = c2_i

        pred = c1_i.astype(dtype).astype(np.float64)[:, None] * sin_r
        pred += c2_i.astype(dtype).astype(np.float64)[:, None] * cos_r
        residual = y.reshape(-1)[:rows] - pred.reshape(-1)[:rows]
        original = x[:rows]
        band_energy = float(np.dot(original, original))
        band_residual = float(np.sum(residual * residual))
        total_energy += band_energy
        residual_energy += band_residual
        if band_energy > 0:
            max_band_rel = max(max_band_rel, math.sqrt(band_residual / band_energy))

    rms_rel = math.sqrt(residual_energy / total_energy) if total_energy else 0.0
    return (
        c1.astype(dtype),
        c2.astype(dtype),
        rms_rel,
        max_band_rel,
        cycles,
        segment_length,
    )


def write_compact_model(
    path: Path,
    *,
    rows: int,
    cols: int,
    block_width: int,
    segments: int,
    segment_length: int,
    ref_f0: float,
    dtype: np.dtype,
    active_bands: np.ndarray,
    cycles: np.ndarray,
    c1: np.ndarray,
    c2: np.ndarray,
    rms_rel: float,
    max_band_rel: float,
) -> None:
    active_bands = np.asarray(active_bands, dtype="<u4")
    cycles = np.asarray(cycles, dtype="<f8")
    if active_bands.shape != cycles.shape or active_bands.ndim != 1:
        raise ValueError("active_bands and cycles must be equal-length 1D arrays")
    if c1.shape != (active_bands.size, segments) or c2.shape != c1.shape:
        raise ValueError("c1 and c2 must have shape (active_bands, segments)")
    if dtype.name not in SUPPORTED_DTYPES:
        supported = ", ".join(SUPPORTED_DTYPES)
        raise ValueError(
            f"unsupported coefficient dtype {dtype.name!r}; supported dtypes: {supported}"
        )
    coeff_fmt = "<f4" if dtype.name == "float32" else "<f8"
    dtype_text = dtype.name.encode("ascii")
    if len(dtype_text) >= BINARY_DTYPE_FIELD_SIZE:
        raise ValueError(
            f"dtype name {dtype.name!r} does not fit in {BINARY_DTYPE_FIELD_SIZE} bytes"
        )
    dtype_field = dtype_text.ljust(BINARY_DTYPE_FIELD_SIZE, b"\0")
    header = struct.pack(
        "<8sI16sQQQQQQddd",
        BINARY_MAGIC,
        BINARY_VERSION,
        dtype_field,
        rows,
        cols,
        block_width,
        segments,
        segment_length,
        active_bands.size,
        ref_f0,
        rms_rel,
        max_band_rel,
    )
    with path.open("wb") as handle:
        handle.write(header)
        handle.write(active_bands.tobytes())
        handle.write(cycles.tobytes())
        handle.write(np.asarray(c1, dtype=coeff_fmt).tobytes())
        handle.write(np.asarray(c2, dtype=coeff_fmt).tobytes())


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--matrix", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--layout", choices=("block", "row"), default="block")
    parser.add_argument("--segments", type=int, default=256)
    parser.add_argument("--dtype", choices=("float32", "float64"), default="float32")
    parser.add_argument("--rows", type=int, default=64000)
    parser.add_argument("--cols", type=int, default=1000)
    parser.add_argument("--block-width", type=int, default=250)
    parser.add_argument("--cycles-per-band", type=float, default=8.0)
    parser.add_argument("--binary-out", type=Path, default=None)
    parser.add_argument("--report", type=Path, default=None)
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    if args.segments <= 0:
        raise ValueError(f"segments must be positive, got {args.segments}")
    started = time.perf_counter()
    matrix = load_matrix(
        args.matrix, args.rows, args.cols, args.block_width, args.layout
    )
    active_bands = find_active_bands(
        matrix, args.rows, args.cols, args.block_width, args.layout
    )
    dtype = np.dtype(args.dtype)
    c1, c2, rms_rel, max_band_rel, cycles, segment_length = fit_model(
        matrix,
        active_bands,
        args.segments,
        args.rows,
        args.block_width,
        args.layout,
        dtype,
        args.cycles_per_band,
    )

    args.out.parent.mkdir(parents=True, exist_ok=True)
    np.savez(
        args.out,
        format=np.array("supercharm-compact-timbre-v1"),
        rows=np.int64(args.rows),
        cols=np.int64(args.cols),
        block_width=np.int64(args.block_width),
        ref_f0=np.float64(80.0),
        segments=np.int64(args.segments),
        segment_length=np.int64(segment_length),
        dtype=np.array(dtype.name),
        active_bands=active_bands,
        cycles=cycles,
        c1=c1,
        c2=c2,
        rms_rel=np.float64(rms_rel),
        max_band_rel=np.float64(max_band_rel),
    )

    if args.binary_out is not None:
        args.binary_out.parent.mkdir(parents=True, exist_ok=True)
        write_compact_model(
            args.binary_out,
            rows=args.rows,
            cols=args.cols,
            block_width=args.block_width,
            segments=args.segments,
            segment_length=segment_length,
            ref_f0=80.0,
            dtype=dtype,
            active_bands=active_bands,
            cycles=cycles,
            c1=c1,
            c2=c2,
            rms_rel=rms_rel,
            max_band_rel=max_band_rel,
        )

    elapsed = time.perf_counter() - started
    report = {
        "matrix": str(args.matrix),
        "layout": args.layout,
        "cycles_per_band": args.cycles_per_band,
        "model": str(args.out),
        "model_bytes": args.out.stat().st_size,
        "active_bands": int(active_bands.size),
        "segments": args.segments,
        "segment_length": segment_length,
        "dtype": dtype.name,
        "rms_rel": rms_rel,
        "max_band_rel": max_band_rel,
        "elapsed_seconds": elapsed,
    }
    if args.binary_out is not None:
        report["binary_model"] = str(args.binary_out)
        report["binary_model_bytes"] = args.binary_out.stat().st_size
    print(json.dumps(report, ensure_ascii=False, indent=2))
    if args.report is not None:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(
            json.dumps(report, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )


if __name__ == "__main__":
    main()
