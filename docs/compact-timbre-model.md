# Compact Timbre Model Format

The compact timbre model is a small binary file (`.sctm`) generated from a
legacy acceleration matrix by `tools/proto/fit_compact_timbre_model.py` with
`--binary-out`. It replaces the 512 MB / 94 MB matrix files on disk while
keeping the same phase plus band-weights interface.

## Layout

All integers and floats are little-endian.

```text
offset  size  field
0       8     magic = "SCTM0003"
8       4     version = 3
12      16    coefficient dtype: ASCII name, null-padded ("float32" or "float64")
28      8     rows
36      8     cols
44      8     block_width
52      8     segments
60      8     segment_length (ceil(rows / segments))
68      8     active_bands
76      8     ref_f0 (float64)
84      8     rms_rel (float64)
92      8     max_band_rel (float64)
100     4*A   active_bands: uint32[A]
...     8*A   cycles: float64[A]
...     coeff c1: dtype[A][segments], band-major
...     coeff c2: dtype[A][segments], band-major
```

Segment layout is valid when
`(segments - 1) * segment_length < rows <= segments * segment_length`; the
last segment may be padded. The fitted coefficient arrays always cover
`segments` segments, while evaluation only addresses rows below `rows`.

For each active band `i` and segment `s`, the fitted response at matrix row `r`
is:

```text
pred(r) = c1[i, s] * sin(omega_i * r) + c2[i, s] * cos(omega_i * r)
omega_i = 2 * pi * cycles[i] / rows
```

`sample_at_phase(phase, band_weights, row_mult)` maps phase to a fractional row
just like the legacy matrix sampler, linearly interpolates the prediction at
the two neighboring rows, and accumulates the active-band response weighted by
`band_weights[active_bands[i]]`. `sample_at_row(row_position, band_weights)`
does the same for direct row coordinates (used by the clear-fricative
response).

The vocal model uses `layout=block`, `rows=64000`, `cycles_per_band=8.0`. The
clear-fricative model uses `layout=row`, `rows=11772`,
`cycles_per_band=5.886`, and `segments=256` (segment length 46).

## C++ evaluator

`supercharm::engine::CompactTimbreModel` loads the format and provides both:

- `sample_at_phase`: scalar host reference path.
- `sample_at_phases`: batched Insight7 path (`ins::Array` + elementwise ops +
  gather + reduction) on the selected `ins::Place` (`cpu:0` or `gpu:N`).

The batched evaluator accepts `N` phases and `N * cols` band weights and
returns `N` samples, allowing the scheduler to group multiple sequences into
one tensor batch.
