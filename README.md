[![EN](https://img.shields.io/badge/lang-EN-red.svg)](README.md)
[![简体中文](https://img.shields.io/badge/lang-简体中文-blue.svg)](README.zh-CN.md)
[![繁體中文](https://img.shields.io/badge/lang-繁體中文-green.svg)](README.zh-TW.md)

# SuperCharm

**SuperCharm** (Chinese: 超市唱) is a clean-room reconstruction and optimization project for the AllSing / Dashichang singing synthesis engine and local backend. 超市唱 is shortened from 超级大市唱. The original service `dashichang.work` is still revived from time to time, but remains unstable.

This repository is the backend of the SuperCharm project, implemented as a cross-platform C++ application.

## Build and run

### Requirements

- CMake 3.20 or newer
- A C++17 compiler (such as GCC 11+, Clang 14+, or MSVC 2022+)
- Git
- Ninja (recommended; omit `-G Ninja` to use the default generator)
- Optional: NVIDIA driver and CUDA Toolkit 12.x, or another GPU backend supported by Insight7
- Optional: Python 3 for integration tests
- OpenSSL 1.1.1 or newer for built-in TLS (pass `-DSUPERCHARM_ENABLE_TLS=OFF` to configure without TLS)

### Build from source

```bash
git clone https://github.com/dashcharm-dev/SuperCharm.git
cd SuperCharm
git clone --depth 1 --recurse-submodules https://github.com/dashcharm-dev/Insight7.git third_party/Insight7

# CPU build (add -DSUPERCHARM_ENABLE_TLS=OFF if OpenSSL is not installed;
# if OpenSSL is installed in a non-default prefix such as vcpkg, add
# -DCMAKE_PREFIX_PATH=<openssl-prefix> to the configure command)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=OFF
cmake --build build

# Optional: CPU tests (renders every .dsc project in full to build/test-output/wav, which is slow; add -LE full-render to skip the full listening render)
# ctest --test-dir build --output-on-failure

# Optional: NVIDIA GPU backend (requires an NVIDIA driver and CUDA Toolkit 12.x; keep commented if not needed)
# cmake -S . -B build-gpu -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=ON
# cmake --build build-gpu

# Optional: Iluvatar CoreX GPU backend (days 天数智芯, requires the CoreX SDK at /usr/local/corex;
# the hardware has no FP64, so FP64 operators fall back to the CPU backend)
# cmake -S . -B build-ixuca -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=OFF -DSUPERCHARM_ENABLE_IXUCA=ON
# cmake --build build-ixuca

# Optional: GPU build tests (keep commented if not needed)
# ctest --test-dir build-gpu --output-on-failure
```

On Windows, run these commands from a Visual Studio developer command prompt (or another shell where CMake can find the C++ compiler). The executable and its runtime libraries are placed together in `build\bin` (`build/bin` on Linux/macOS); the executable is `build\bin\SuperCharm.exe` on Windows and `build/bin/SuperCharm` on Linux/macOS. Copy that directory to distribute the backend.

## Branches

- **`main`** — the refactored and optimized backend, providing a modern CLI, resident daemon, multi-device batching, and a UTAU/OpenUtau-compatible resampler interface.
- **`original`** — a faithful reconstruction of Dashichang behavior and data formats, kept as a behavioral reference baseline.

## Project overview

This repository is the backend of the SuperCharm project. `SuperCharm.exe` provides singing synthesis, a resident HTTP daemon, and a UTAU/OpenUtau-compatible resampler interface. The frontend lives in the [SuperCharm-Frontend](https://github.com/dashcharm-dev/SuperCharm-Frontend) repository.

```text
# One-shot renderer (UTAU/OpenUtau-compatible argument layout)
SuperCharm.exe --resampler <arguments...>

# Lightweight client: forwards to a daemon without loading Insight7/GPU modules
SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 <arguments...>

# Resident backend daemon
SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 --device auto
```

The backend daemon listens on `127.0.0.1:8693` by default. The frontend serves its local editor on port `8694`. Non-loopback bindings require an authentication token; TLS is supported for direct public deployment or can be terminated by a reverse proxy.

## Devices and batching

SuperCharm uses [Insight7](https://github.com/dashcharm-dev/Insight7) as its backend compute runtime. Insight7 is a device-agnostic, language-agnostic computing framework; because Insight7 supports CPU and GPU execution, SuperCharm likewise supports both CPU and GPU devices.

- `--device auto` uses available GPUs, otherwise CPU.
- `--device gpu` uses all available GPUs.
- `--device gpu:0` / `--device gpu:1` uses GPU 0 or GPU 1.
- `--device cpu:0` forces CPU execution.

When several independent synthesis sequences arrive together, the daemon batches compatible work and schedules batches across the selected devices instead of running them one by one.

## Documentation

- [`docs/architecture.md`](docs/architecture.md) — backend architecture, synthesis pipeline, execution scheduling, and client/daemon boundaries.
- [`docs/cli.md`](docs/cli.md) — command-line options, resampler/daemon usage, multi-voicebank setup, and remote deployment.
- [`docs/editions.md`](docs/editions.md) — positioning and differences between the `main` and `original` branches.
- [`docs/testing.md`](docs/testing.md) — `.dsc` project regression, test scripts, and local WAV listening workflow.
