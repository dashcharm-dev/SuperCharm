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

### Original acceleration-matrix response

The `original` branch is the faithful behavior and data-format baseline. It
loads the original Dashichang acceleration matrices directly:

- the vocal matrix (8-byte header followed by block-major `float64` rows) is
  read with the dimensions in `voicebank.json` (`vocalAccelerationRowCount`,
  `vocalAccelerationBandCount`, `vocalAccelerationBlockWidth`,
  `vocalAccelerationReferenceFundamentalHz`);
- the headerless row-major clear-fricative matrix is read using
  `clearFricativeAccelerationRowCount` / `clearFricativeAccelerationBandCount`;
- voiced and fricative responses are evaluated by linear row interpolation
  against the filled band weights, preserving the original matrix semantics.

The `main` branch replaces these disk matrices with compact timbre parameters
evaluated on demand through Insight7.

## Execution and scheduling

The backend daemon owns a request queue and per-device worker pools. Incoming
HTTP requests are collected over a short configurable batching window
(`--scheduler-window-ms`) and dispatched to the least-loaded device using
estimated sample/stage workload. Each device runs `--workers-per-device`
worker threads (default 2) and merges timbre-response model evaluations from
concurrent requests on that device/model through a cross-request micro-batcher
(`--micro-batch-window-ms`, default 1 ms, up to 2048 rows per batch); devices
run in parallel. Inside a synthesis job the engine already batches
timbre-response evaluation (512 events per call). Whole-request dispatch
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
