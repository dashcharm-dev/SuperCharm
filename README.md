[![EN](https://img.shields.io/badge/lang-EN-red.svg)](README.md)
[![简体中文](https://img.shields.io/badge/lang-简体中文-blue.svg)](README.zh-CN.md)
[![繁體中文](https://img.shields.io/badge/lang-繁體中文-green.svg)](README.zh-TW.md)

# SuperCharm

**SuperCharm** (Chinese: 超市唱) is a clean-room reconstruction and optimization project for the AllSing / Dashichang singing synthesis engine and local backend. The original service `dashichang.work` is still revived from time to time, but remains unstable.

The project is in early development. The backend is being rebuilt as a portable C++ application, with Insight7 as the array/GPU execution layer.

## Branches

- **`original`** — faithful reconstruction of Dashichang behavior and data formats. It keeps the original acceleration cache assets and original behavior as a baseline.
- **`main`** — the optimized and refactored backend. It removes disk acceleration-matrix caches, computes the timbre response on the fly in compact form, and provides a modern CLI, daemon, and UTAU/OpenUtau-compatible resampler interface.

## Backend first

`SuperCharm.exe` is a backend-only executable. The editor UI is a separate repository, `SuperCharm-Frontend`.

```text
# One-shot renderer (UTAU/OpenUtau-compatible argument layout)
SuperCharm.exe --resampler <arguments...>

# Lightweight client: forwards to a daemon without loading Insight7/GPU modules
SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 <arguments...>

# Resident backend daemon
SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 --device auto
```

The backend daemon listens on `127.0.0.1:8693` by default. `SuperCharm-Frontend` serves its local editor on port `8694`. Non-loopback bindings require an authentication token; TLS is supported for direct public deployment or can be terminated by a reverse proxy.

## Devices and batching

Insight7 is a required dependency of the `main` backend.

- `--device auto` uses available GPUs, otherwise CPU.
- `--device gpu` uses all available GPUs.
- `--device gpu:0` / `--device gpu:1` pins synthesis to one GPU.
- `--device cpu:0` forces CPU execution.

When several independent synthesis sequences arrive together, the daemon batches compatible work and schedules batches across all selected GPUs instead of running them one by one.

## Voicebanks and assets

Voicebanks are user-supplied data packages; they are not hard-coded into the executable. The `main` branch stores compact timbre parameters and computes the spectral response during synthesis; 512 MB/94 MB precomputed acceleration matrices are not distributed as disk assets.

Large shared assets are referenced by `assets/manifest.json` and stored in a local cache directory. Files are verified by size and SHA-256 before use.

## Documentation

- [`docs/architecture.md`](docs/architecture.md)
- [`docs/cli.md`](docs/cli.md)
- [`docs/cache-strategy.md`](docs/cache-strategy.md)
- [`docs/editions.md`](docs/editions.md)
- [`docs/compact-timbre-model.md`](docs/compact-timbre-model.md)
- [`tools/proto/fit_compact_timbre_model.py`](tools/proto/fit_compact_timbre_model.py)

## Status

The repository is under active construction. APIs and data-file formats may change until the backend interface is stable.
