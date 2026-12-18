# Changelog

## Unreleased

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
  envelopes, pitch, rasterization, lane environment, row mapping, assets, SF2
  playback) into `supercharm::engine`.
- Compact timbre model files store the coefficient dtype as a readable name
  (`float32`/`float64`); validation errors report actual and supported values.
  Added `AGENTS.md` with the project's friendly-error standard.
