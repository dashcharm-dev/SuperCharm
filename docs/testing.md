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

CTest renders every `.dsc` project in full into `build/test-output/wav/`
(ignored by Git), mirroring the subdirectories of `tests/projects/` so each
project has one full-length WAV:

```bash
ctest --test-dir build -R dsc_projects_full_render_test --output-on-failure
```

The same test runs with `ctest --test-dir build --output-on-failure`; add
`-LE full-render` to run only the fast tests. `dsc_project_smoke_test` is a
short check that writes its single WAV under `build/test-output/smoke/`.

The underlying command (adjust `--device` to `cpu:0`, `gpu:0`, or leave it
unset to compare CPU and GPU and print the speedup):

```bash
python tests/integration/project_regression_test.py \
  --exe build/bin/SuperCharm.exe \
  --voicebank tests/fixtures/voicebank \
  --projects-dir tests/projects \
  --output-dir build/test-output/wav \
  --paths http \
  --device auto \
  --jobs 8 \
  --batch-size 16 \
  --clean-output
```

- `--device auto` picks the first available GPU, otherwise CPU, for a single
  batched render. Omit `--device` to run CPU and every available GPU and
  compare their outputs and speedup; use `--no-gpu-compare` to force CPU-only.
- `--jobs N` sends up to `N` concurrent requests to the daemon; requests with
  the same timbre share the in-memory generated vocal model and are merged by
  the device micro-batcher.
- `--batch-size N` submits projects together so identical timbres and devices
  can reuse/batch work.
- `--clean-output` clears the output directory first so stale files do not
  remain; the full render test uses it.
- `--paths cli,http,client` checks all synthesis entry points against each
  other. Use `--match` or `--limit` for a smaller subset.
- `--max-samples N` truncates each rendered project for quick checks; omit it
  for full-length WAV files.

## CI

The unit-test workflow runs CTest with `-LE full-render`, including
`dsc_project_smoke_test`. The `dsc-projects` workflow job renders the whole
`.dsc` corpus through the HTTP daemon in parallel shards with a short
per-project sample cap so every known project is converted and synthesized in
CI. Full-length WAV files are for local runs and listening, not CI artifacts.
