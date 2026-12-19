# Changelog

## Unreleased

- `original` branch: added the faithful acceleration-matrix baseline
  (`AccelerationMatrix` loads original vocal/clear-fricative `.bin` matrices
  with dimensions from `voicebank.json` and evaluates linear row-interpolated
  responses), replacing the compact on-demand timbre model on this branch.
- Initialized the backend-only SuperCharm repository with `original` and `main`
  branch conventions.
- Added architecture, CLI, asset-cache, and branch-edition documentation.
- Added a CMake skeleton that requires Insight7 and builds `supercharm_core`
  on CPU.
- Added the NumPy prototype for fitting compact segmented-sinusoid timbre
  parameters from legacy acceleration matrices and evaluating them on demand.
- Added the Paddle-style pre-commit/lint configuration baseline.
- Added compact timbre model `.sctm` binary export, the `CompactTimbreModel`
  Insight7 evaluator (scalar and batched paths), device-selection helpers, a
  `SuperCharm` CLI entry (`--version`, `--list-devices`), and CTest coverage.
- Ported the non-matrix engine foundation modules (planning, expansion,
  envelopes, pitch, rasterization, lane environment, assets, SF2 playback)
  into `supercharm::engine`.
- Backend boundary: `.dsc` project parsing belongs exclusively to
  `SuperCharm-Frontend`; the backend never reads project files and accepts only
  the standard request payload (stdin or HTTP `POST`) or resampler arguments.
- Added `spectral_parameters`, `render`, and `synthesis` modules: the backend
  now synthesizes audio from a standard request using compact vocal and
  fricative timbre models.
- Added `supercharm-synthesis-request-v1` JSON input, WAV PCM16 output, and
  `SuperCharm.exe --synthesize` stdin mode.
- Compact model format v3 stores exact floating-point cycle counts and supports
  padded segments, allowing the same evaluator to serve both vocal and
  fricative responses.
- Added the HTTP daemon (`GET /v1/health`, `POST /v1/synthesize`), Bearer-token
  authentication, loopback-by-default binding checks, and the lightweight
  `--client` standard-request forwarder.
- Render now collects vocal/fricative response requests into batches evaluated
  through the Insight7-backed `CompactTimbreModel`; the daemon loads model
  replicas per selected device and distributes requests across devices.
- Compact timbre model files store the coefficient dtype as a readable name
  (`float32`/`float64`); validation errors report actual and supported values.
  Added `AGENTS.md` with the project's friendly-error standard.
- Added CUDA backend packaging for `SUPERCHARM_ENABLE_CUDA` (CPU/GPU Insight7
  backend DLLs are copied beside every runtime/test target), executable-local
  backend discovery, and `--list-devices` reporting the active GPU backend.
- Adopted GoogleTest for C++ unit tests and added the CPU GoogleTest CI
  workflow; `compact_timbre_model_test` now covers synthetic reference
  evaluation, friendly dtype errors, and optional GPU-vs-CPU device checks.
- Implemented UTAU/OpenUtau-compatible `--resampler` and
  `--resampler --client`, plus `POST /v1/resample`: WAV input parsing
  (PCM/float and channel downmix), int12 pitch decoding, automatic source pitch
  detection, phase-aligned granular pitch shifting, duration/consonant/cutoff/
  volume handling, and resampler client/server JSON transport.
- Added OpenUtau resampler manifest (`tools/openutau/SuperCharm.yaml`, copied
  beside the executable) and resampler flag handling for `t` pitch shift,
  `A` amplitude modulation, and `P` normalization.
- Added `--resampler-only` daemon mode and automatic detached daemon startup
  for loopback resampler clients when no daemon is listening.
- Added `daemon_integration_test` (registered with CTest when Python 3 is
  available) covering one-shot resampler vs HTTP/HTTPS client parity,
  Bearer-auth health checks, resampler-only synthesis rejection, idle exit,
  and POSIX client auto-start.
- Added `--idle-exit-seconds` for clean daemon shutdown after inactivity;
  auto-started resampler daemons use a 300-second idle timeout.
- Added cross-request micro-batching of timbre-response evaluation per device
  (`DeviceBatcher`, `--micro-batch-window-ms`, `--workers-per-device`), with
  GoogleTest coverage for chunked results and concurrent sampling; fixed the
  MSVC non-atomic `Array` refcount in Insight7 that surfaced under concurrent
  workers (Insight7 PR #57).
- Added built-in OpenSSL HTTPS for daemon and clients (`--tls`,
  `--tls-cert`, `--tls-key`) with Bearer auth support.
- Reworked daemon scheduling into a request queue with configurable batching
  window (`--scheduler-window-ms`), per-device worker threads, least-loaded
  device routing, and named multi-voicebank manifests
  (`--voicebank-manifest`).
- `SuperCharm.exe` now accepts UTAU/OpenUtau positional resampler arguments
  directly (no `--resampler` switch), matching OpenUtau's `ExeResampler`
  invocation; integration tests cover the bare invocation layout.
