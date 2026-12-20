# Changelog

## Unreleased

- Optimized CPU and GPU synthesis: parallelized harmonic timbre generation,
  added a fused Insight7 `row_lerp_dot` indexing kernel for batched timbre
  sampling, accelerated band-weight construction and filtering, and reduced
  per-sample render overhead while keeping output byte-identical.
- Initialized the backend-only SuperCharm repository with `original` and `main`
  branch conventions.
- Added architecture, CLI, and branch-edition documentation.
- Added a CMake skeleton that requires Insight7 and builds `supercharm_core`
  on CPU.
- Added the Paddle-style pre-commit/lint configuration baseline.
- Added the Insight7-backed timbre response evaluator (scalar and batched
  paths), device-selection helpers, a `SuperCharm` CLI entry (`--version`,
  `--list-devices`), and CTest coverage.
- Ported the non-matrix engine foundation modules (planning, expansion,
  envelopes, pitch, rasterization, lane environment, voicebank loading)
  into `supercharm::engine`.
- Backend boundary: `.dsc` project parsing belongs exclusively to
  `SuperCharm-Frontend`; the backend never reads project files and accepts only
  the standard request payload (stdin or HTTP `POST`) or resampler arguments.
- Added `spectral_parameters`, `render`, and `synthesis` modules: the backend
  now synthesizes audio from a standard request using in-memory vocal and
  fricative timbre responses.
- Added `supercharm-synthesis-request-v1` JSON input, WAV PCM16 output, and
  `SuperCharm.exe --synthesize` stdin mode.
- Added on-demand timbre generation: vocal responses are computed from the
  request's six timbre curves, and clear-fricative responses are computed from
  the voicebank's `unfiltered-clear-fricative.bin` source asset.
- Added the HTTP daemon (`GET /v1/health`, `POST /v1/synthesize`), Bearer-token
  authentication, loopback-by-default binding checks, and the lightweight
  `--client` standard-request forwarder.
- Render now collects vocal/fricative response requests into batches evaluated
  through the Insight7-backed `TimbreModel`; the daemon maintains per-device
  fricative responses and distributes requests across devices.
  Added `AGENTS.md` with the project's friendly-error standard.
- Added CUDA backend packaging for `SUPERCHARM_ENABLE_CUDA` (CPU/GPU Insight7
  backend DLLs are copied beside every runtime/test target), executable-local
  backend discovery, and `--list-devices` reporting the active GPU backend.
- Adopted GoogleTest for C++ unit tests and added the CPU GoogleTest CI
  workflow; `timbre_model_test` covers synthetic reference evaluation and
  optional GPU-vs-CPU device checks.
- Implemented UTAU/OpenUtau-compatible `--resampler` and
  `--resampler --client`, plus `POST /v1/resample`: WAV input parsing
  (PCM/float and channel downmix), int12 pitch decoding, automatic source pitch
  detection, phase-aligned granular pitch shifting, duration/consonant/cutoff/
  volume handling, and resampler client/server JSON transport.
- Added resampler flag handling for `t` pitch shift, `A` amplitude modulation,
  and `P` normalization.
- Added `--resampler-only` daemon mode and automatic detached daemon startup
  for loopback resampler clients when no daemon is listening.
- Added `daemon_integration_test` (registered with CTest when Python 3 is
  available) covering one-shot resampler vs HTTP/HTTPS client parity,
  Bearer-auth health checks, resampler-only synthesis rejection, idle exit,
  and POSIX client auto-start.
- Added `--idle-exit-seconds` for clean daemon shutdown after inactivity;
  auto-started resampler daemons use a 300-second idle timeout.
- Tightened synthesis request validation (negative `total_seconds`, empty or
  duplicate lyric-note ids, non-positive `pitch_notes` durations, and clearer
  missing phoneme diagnostics); `DeviceBatcher` now propagates evaluation
  errors instead of silently returning incomplete rows.
- Moved G2P and syllable stage template expansion out of the backend: voicebank
  loading now requires only `tts-foundation-v1.json.gz`; requests must carry
  per-note `phoneme_specs` (`sym`/`role`/`natural`/`stretch`) and expanded
  `baked_stages` (the old lyric-keyed `phoneme_fields` path was removed).
- Removed environment-variable-gated tests that required external
  clear-fricative reference binaries; the default CTest suite now runs without
  skipped tests.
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
- Backend request properties and stage types are now English-only:
  timbre curves use `amplitude`, `amplitude_speed`, `amplitude_random`,
  `frequency`, `frequency_speed`, `frequency_random` (with `min_value`,
  `max_value`, `points`, `harmonic`, `value`); baked stage `type` values map
  to `StageType` enum identifiers such as `voiced_core`, `voiced_transition`,
  and `voiced_consonant`. Unknown stage type strings are rejected with a clear
  field error. Updated README/testing fixtures and `docs/standard-request.md`.
- Build outputs now place executables and runtime libraries together in
  `build/bin`, making the runnable directory easy to copy.
- Added `dsc_projects_full_render_test` (`full-render` label), which renders
  every `.dsc` project in full with device batching into
  `build/test-output/wav/` using the same directory hierarchy as
  `tests/projects/`; `--device auto` selects GPU when available, otherwise
  CPU. The quick smoke WAV moved to `build/test-output/smoke/`.
