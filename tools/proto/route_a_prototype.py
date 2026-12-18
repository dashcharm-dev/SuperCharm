#!/usr/bin/env python3
"""Route A prototype: fit a compact on-the-fly spectral response model.

The input is the legacy block-major vocal acceleration matrix
(8-byte header + 64000 x 1000 float64 values).  The output is a compact
per-band segmented-sinusoid model that can be evaluated during synthesis
without storing the full matrix on disk.
"""

from __future__ import annotations

import argparse
import json
import math
import time
from pathlib import Path

import numpy as np


def load_vocal_matrix(path: Path, rows: int, cols: int, block_width: int) -> np.ndarray:
    if cols % block_width != 0:
        raise ValueError("cols must be divisible by block_width")
    values = np.memmap(path, dtype="<f8", mode="r", offset=8)
    expected = rows * cols
    if values.size != expected:
        raise ValueError(f"expected {expected} f64 values, got {values.size}")
    blocks = cols // block_width
    return values.reshape(blocks, rows, block_width)


def find_active_bands(matrix: np.ndarray) -> np.ndarray:
    blocks, _rows, block_width = matrix.shape
    energies = np.zeros(blocks * block_width, dtype=np.float64)
    for block in range(blocks):
        chunk = np.asarray(matrix[block], dtype=np.float64)
        energies[block * block_width : (block + 1) * block_width] = np.einsum(
            "ij,ij->j", chunk, chunk
        )
    return np.flatnonzero(energies > 0).astype(np.int32)


def fit_model(
    matrix: np.ndarray,
    active_bands: np.ndarray,
    segments: int,
    rows: int,
    block_width: int,
    dtype: np.dtype,
) -> tuple[np.ndarray, np.ndarray, float, float, np.ndarray]:
    if rows % segments != 0:
        raise ValueError("rows must be divisible by segments")
    segment_length = rows // segments
    active_bands = np.asarray(active_bands, dtype=np.int32)
    cycles = 8 * active_bands.astype(np.int64)
    c1 = np.empty((active_bands.size, segments), dtype=np.float64)
    c2 = np.empty((active_bands.size, segments), dtype=np.float64)
    r = np.arange(rows, dtype=np.float64)

    total_energy = 0.0
    residual_energy = 0.0
    max_band_rel = 0.0

    for i, band in enumerate(active_bands):
        block = int(band) // block_width
        col = int(band) % block_width
        x = np.asarray(matrix[block, :, col], dtype=np.float64)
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
        residual = y - pred
        band_energy = float(np.dot(x, x))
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
    )


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--matrix", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--segments", type=int, default=256)
    parser.add_argument("--dtype", choices=("float32", "float64"), default="float32")
    parser.add_argument("--rows", type=int, default=64000)
    parser.add_argument("--cols", type=int, default=1000)
    parser.add_argument("--block-width", type=int, default=250)
    parser.add_argument("--report", type=Path, default=None)
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    started = time.perf_counter()
    matrix = load_vocal_matrix(args.matrix, args.rows, args.cols, args.block_width)
    active_bands = find_active_bands(matrix)
    dtype = np.dtype(args.dtype)
    c1, c2, rms_rel, max_band_rel, cycles = fit_model(
        matrix,
        active_bands,
        args.segments,
        args.rows,
        args.block_width,
        dtype,
    )

    args.out.parent.mkdir(parents=True, exist_ok=True)
    np.savez(
        args.out,
        format=np.array("supercharm-route-a-v1"),
        rows=np.int64(args.rows),
        cols=np.int64(args.cols),
        block_width=np.int64(args.block_width),
        ref_f0=np.float64(80.0),
        segments=np.int64(args.segments),
        segment_length=np.int64(args.rows // args.segments),
        dtype=np.array(dtype.name),
        active_bands=active_bands,
        cycles=cycles,
        c1=c1,
        c2=c2,
        rms_rel=np.float64(rms_rel),
        max_band_rel=np.float64(max_band_rel),
    )

    elapsed = time.perf_counter() - started
    report = {
        "matrix": str(args.matrix),
        "model": str(args.out),
        "model_bytes": args.out.stat().st_size,
        "active_bands": int(active_bands.size),
        "segments": args.segments,
        "dtype": dtype.name,
        "rms_rel": rms_rel,
        "max_band_rel": max_band_rel,
        "elapsed_seconds": elapsed,
    }
    print(json.dumps(report, ensure_ascii=False, indent=2))
    if args.report is not None:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(
            json.dumps(report, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )


if __name__ == "__main__":
    main()
