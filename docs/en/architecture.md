# SuperCharm Backend Architecture

[Documentation](../README.md) · [简体中文](../zh-CN/architecture.md)

## Scope

SuperCharm is a backend-only executable. It provides synthesis, a resident
HTTP daemon, and a lightweight client for UTAU/OpenUtau style resampler calls.
The editor UI lives in the separate `SuperCharm-Frontend` repository.

The backend does not detect, read, or parse `.dsc` project files. Project
loading and `.dsc` parsing belong to `SuperCharm-Frontend`; the frontend
translates a project into the backend's standard request format. Language-side
work also belongs to frontends: lyric-to-phoneme conversion (G2P) and syllable
stage template expansion produce the request's `phoneme_specs` and
`baked_stages`. The backend accepts only that standard request format through
stdin or HTTP POST (plus the UTAU/OpenUtau external-resampler argument
convention for `--resampler`), and its voicebank loader only reads the engine
assets (`tts-foundation-v1.json.gz` and the unfiltered clear-fricative source).

## Synthesis pipeline

The singing synthesis backend follows the Dashichang reconstruction pipeline:

```text
standard request (stdin or HTTP POST) or resampler arguments
        |
        v
frontend-provided phoneme specs + baked stages
        |
        v
stage and formant-slot expansion
        |
        v
f0, phase, envelopes, technique events
        |
        +--> voiced response: phase + band weights -> timbre response -> sample
        |
        +--> fricative response: source position + band weights -> sample
        |
        v
normalization, lane mixing, WAV output
```

### Timbre response computed on demand

The standard request carries six vocal timbre curves. They define a logical
64000 x 1000 response matrix. The harmonic bins populate only the first 504
columns. The engine derives this width from the bin ranges and materializes
only that prefix on the chosen device. The remaining columns contribute zero.
Each F64 model therefore uses 258,048,000 bytes for its matrix.

The daemon shares concurrent builds of the same timbre on a device and keeps
up to four completed models per device in least-recently-used order. CPU
spectrum tables are initialized once per harmonic and shared across models.
These caches are in memory. The backend never reads `.dsc` project files.

For the clear-fricative response, the backend reads the voicebank's
`unfiltered-clear-fricative.bin` source asset and generates the 11772 x 1000
clear-fricative matrix in memory when the voicebank is loaded: the source's
31 envelope control points are evaluated with a natural cubic spline to
normalize its 5885 spectral pairs, which are then accumulated into 8 Hz bands.
The matrix is used for the request and discarded with the voicebank state.

The implementation is split into two layers:

- **Engine logic** (`src/engine/timbre_curves.cpp`,
  `src/engine/vocal_timbre_generator.cpp`,
  `src/engine/fricative_timbre_generator.cpp`) owns curve parsing, source
  asset parsing, harmonic table layout, breakpoint counts, and synthesis
  orchestration. It does not contain dense numerical loops or trigonometric
  kernels.
- **Operator layer** (`include/supercharm/ops/`, `src/ops/`) owns the math:
  - vectorized array math (shape normalization, centering, cumulative phase,
    Hann window, per-bin sin/cos tables, envelope normalization,
    tiled transpose, periodic row sampling) is expressed with Insight7
    operations;
  - sequential or memory-heavy fused kernels (seeded rejection sampling,
    circular sentinel fill, natural cubic spline evaluation, windowed block
    DFT/reconstruction, clear-fricative band accumulation) live in
    `src/ops/cpu/` (with room for CUDA kernels under `src/ops/cuda/`).

The original acceleration-matrix files remain available in the `original`
branch as the behavioral baseline.

## Execution and scheduling

The backend daemon owns a request queue and per-device worker pools. Incoming
HTTP requests are collected over a short configurable batching window
(`--scheduler-window-ms`) and dispatched to the least-loaded device using
estimated sample/stage workload. Each device runs `--workers-per-device`
worker threads (default 2) and merges timbre-response model evaluations from
concurrent requests on that device/model through a cross-request micro-batcher
(`--micro-batch-window-ms`, default 1 ms, up to 2048 rows per batch); devices
run in parallel. Each synthesis job packs up to 2048 events per lane.
A row records its sample position and an interval of weights. Consecutive
cache hits reuse the same interval. Insight7 interpolates and reduces the
rows in one kernel, reusing the device workspace on the batch worker. Whole-request dispatch
preserves run boundaries used by normalization, so the scheduler does not
split arbitrary samples across jobs.

Scheduling properties:

1. **All eligible devices** — `auto` and `gpu` discover every available GPU;
   only explicit `gpu:N` pins work to one device.
2. **Load balancing** — requests go to the device with the lowest estimated
   queued workload instead of a blind round-robin counter.
3. **Batching window** — concurrent requests arriving within the window are
   grouped for dispatch; one-shot CLI synthesis does not wait for unrelated
   jobs.
4. **Multi-voicebank routing** — `--voicebank-manifest` preloads named banks on
   each device, and requests select a bank via `"voicebank"`.

## Client and daemon boundary

- `--resampler` resamples the input UTAU/OpenUtau WAV locally and exits.
- `--resampler --client` skips Insight7, GPU, voicebank, and engine loading and
  forwards the resampler request (including input WAV bytes and parsed
  parameters) to the daemon's `/v1/resample` endpoint over HTTP or HTTPS.
- `--backend-daemon` loads Insight7 and voicebanks once and serves requests
  until stopped.

```text
SuperCharm-Frontend (port 8694)
        |
        v
SuperCharm.exe --client --host ... --port 8693
        |
        v
SuperCharm.exe --backend-daemon (port 8693)
```

## Device and transport rules

- Default daemon bind: `127.0.0.1:8693`.
- Non-loopback binding requires an authentication token supplied through a
  file or environment variable. Built-in TLS is available with
  `--tls --tls-cert <cert.pem> --tls-key <key.pem>`; plain HTTP on a
  non-loopback address requires explicit `--allow-insecure-remote` debugging.
  TLS may also be terminated by a reverse proxy.
- `--device auto` falls back to CPU when no GPU is available.
- `--device gpu` uses all GPUs; `--device gpu:0` and `--device gpu:1` pin one.
- `--device cpu:0` forces CPU.
