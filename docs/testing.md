# Testing and local listening

SuperCharm keeps project-file parsing out of the backend. The `.dsc`
interpreter lives only under `tests/integration/` and converts projects into
`supercharm-synthesis-request-v1` payloads before sending them to the normal
backend entry points.

## Test layout

- `tests/projects/`: known `.dsc` projects grouped by song or creation series
  (`卖房歌/`, `大平层/`, `美女诗仪TN是史上最美的/`, `还房贷/`).
- `tests/fixtures/voicebank/`: backend voicebank fixture (`tts-foundation-v1`
  and the unfiltered clear-fricative source) used by integration tests.
- `tests/fixtures/frontend/`: frontend-side G2P and lexicon fixture data used
  only by the test interpreter to build `phoneme_specs`.
- `tests/integration/dsc_interpreter.py`: test-only `.dsc` to standard-request
  converter. It handles:
  - the `.dsc` timeline and dual-singing rows (`跟随上一行一起播放`), splitting
    overlapping rows into separate lanes that the test runner mixes afterward;
  - instrumental rows (`纯音乐`), which are kept silent while preserving their
    timeline duration;
  - baked phoneme stages (`核心发音小段数组`) and per-note phoneme specs
    (lexicon/G2P first, per-note pronunciation fields as fallback), so English
    lyrics and voicebank-missing syllables still synthesize without being
    skipped;
  - timbre curves, timbre filters, techniques, and the follow-up transition
    segments (`后面的音节过度发音小段`).
- `tests/integration/daemon_integration_test.py`: resampler paths (one-shot
  `--resampler`, bare UTAU/OpenUtau positional invocation, HTTP daemon,
  lightweight client, TLS when built, and automatic daemon startup).
- `tests/integration/project_regression_test.py`: renders `.dsc` projects
  through `--synthesize` (CLI), daemon HTTP (`POST /v1/synthesize`), and
  `--client`, then compares outputs and mixes dual-singing lanes.

## Local full render and listening

Run the full-duration regression on CPU and write one WAV per project to
`test-output/wav/` (ignored by Git):

```bash
python tests/integration/project_regression_test.py \
  --exe build-release/SuperCharm.exe \
  --voicebank tests/fixtures/voicebank \
  --projects-dir tests/projects \
  --output-dir test-output/wav \
  --paths http \
  --device cpu:0 \
  --jobs 4 \
  --batch-size 8
```

- `--jobs N` sends up to `N` concurrent requests to the daemon; requests with
  the same timbre share the in-memory generated vocal model and can be batched
  by the device micro-batcher.
- `--batch-size N` submits projects together so identical timbres and devices
  can reuse/batch work.
- Omit `--device` to let the script detect available devices; when a GPU is
  available it runs CPU and GPU and prints the measured speedup (including
  values below `1.0x`). Use `--no-gpu-compare` to force CPU-only.
- `--paths cli,http,client` checks all synthesis entry points against each
  other. Use `--match` or `--limit` for a smaller subset.
- `--max-samples N` truncates each rendered project for quick checks; omit it
  for full-length WAV files.

## CI

The unit-test workflow runs CTest, including `dsc_project_smoke_test`.
The `dsc-projects` workflow job renders the whole `.dsc` corpus through the
HTTP daemon in parallel shards with a short per-project sample cap so every
known project is converted and synthesized in CI. Full-length WAV files are
for local runs and listening, not CI artifacts.
