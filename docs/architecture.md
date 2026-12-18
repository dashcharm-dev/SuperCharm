# SuperCharm Backend Architecture

## Scope

SuperCharm is a backend-only executable. It provides synthesis, a resident
HTTP daemon, and a lightweight client for UTAU/OpenUtau style resampler calls.
The editor UI lives in the separate `SuperCharm-Frontend` repository.

The backend does not detect, read, or parse `.dsc` project files. Project
loading and `.dsc` parsing belong to `SuperCharm-Frontend`; the frontend
translates a project into the backend's standard request format. The backend
accepts only that standard request format through stdin or HTTP POST (plus the
UTAU/OpenUtau external-resampler argument convention for `--resampler`).

## Synthesis pipeline

The singing synthesis backend follows the Dashichang reconstruction pipeline:

```text
standard request (stdin or HTTP POST) or resampler arguments
        |
        v
phoneme planning / templates / G2P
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
normalization, lane mixing, instrument rows, WAV output
```

### Compact timbre response computed on demand

The `main` branch does not store precomputed 512 MB / 94 MB acceleration
matrices on disk. The timbre spectral response is represented by compact
parameters and evaluated during synthesis.

The compact representation is intentionally suitable for NumPy and Insight7:

- phase/band evaluation is expressed as batched elementwise operations and
  reductions;
- multiple sequences can share one tensor batch;
- no per-sample recursive filter state is required by the response layer.

The prototype used to validate the model lives in
`tools/proto/fit_compact_timbre_model.py`. The original acceleration-matrix
files remain available in the `original` branch as the behavioral baseline.

## Execution and scheduling

The backend daemon owns a job queue. Requests may contain one sequence or many
independent sequences (for example, rows or lines from the editor frontend or
multiple concurrent resampler clients).

Scheduling goals:

1. **Dynamic micro-batching** — group compatible jobs by voicebank, input
   shape, and length bucket; pad with masks; size batches by available memory.
2. **All eligible devices** — `auto` and `gpu` discover every available GPU.
   Only explicit `gpu:N` requests pin work to one device.
3. **Load balancing** — assign batches to the least-loaded GPU using estimated
   sample/stage workload; never run every request serially on GPU 0.
4. **Safe splitting** — split work at row/sequence boundaries. Do not split
   arbitrary samples when normalization spans a run.
5. **Latency** — a short configurable batching window may combine concurrent
   requests. One-shot CLI calls do not wait for unrelated jobs.

## Client and daemon boundary

- `--resampler` runs a full local synthesis and exits.
- `--resampler --client` skips Insight7, GPU, voicebank, and engine loading and
  forwards the resampler request over HTTP to a daemon.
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
  file or environment variable. Plain HTTP on public networks produces a clear
  warning and is intended only behind a TLS reverse proxy or explicit
  `--allow-insecure-remote` debugging.
- `--device auto` falls back to CPU when no GPU is available.
- `--device gpu` uses all GPUs; `--device gpu:0` and `--device gpu:1` pin one.
- `--device cpu:0` forces CPU.
