[![EN](https://img.shields.io/badge/lang-EN-red.svg)](README.md)
[![简体中文](https://img.shields.io/badge/lang-简体中文-blue.svg)](README.zh-CN.md)
[![繁體中文](https://img.shields.io/badge/lang-繁體中文-green.svg)](README.zh-TW.md)

# SuperCharm（超市唱）

**SuperCharm（超市唱）** 是对大市唱（AllSing / Dashichang）歌声合成引擎与本地后端的彻底重建和优化项目。“超市唱”是“超级大市唱”的简写。原网站 `dashichang.work` 目前仍会不时复活，但服务并不稳定。

本仓库是超市唱项目的后端，采用跨平台 C++ 实现。

## 编译与使用

### 编译环境

- CMake 3.20 或更高版本
- 支持 C++17 的编译器（如 GCC 11+、Clang 14+ 或 MSVC 2022+）
- Git
- Ninja（推荐；未安装时可去掉 `-G Ninja`，改用系统默认生成器）
- 可选：NVIDIA 显卡驱动与 CUDA Toolkit 12.x，或其他由 Insight7 支持的 GPU 后端
- 可选：Python 3，用于集成测试
- OpenSSL 1.1.1 或更高版本，用于内置 TLS（不需要 TLS 时可在配置时加 `-DSUPERCHARM_ENABLE_TLS=OFF`）

### 从源码编译

```bash
git clone https://github.com/dashcharm-dev/SuperCharm.git
cd SuperCharm
git clone --depth 1 --recurse-submodules https://github.com/dashcharm-dev/Insight7.git third_party/Insight7

# CPU 构建（未安装 OpenSSL 时请在配置命令末尾加 -DSUPERCHARM_ENABLE_TLS=OFF；
# 已安装但位于非默认位置（例如 vcpkg）时，请在配置命令加 -DCMAKE_PREFIX_PATH=<OpenSSL 前缀>）
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=OFF
cmake --build build

# 可选：CPU 测试（包含完整渲染全部 .dsc 到 build/test-output/wav，耗时较长；加 -LE full-render 可跳过完整试听渲染）
# ctest --test-dir build --output-on-failure

# 可选：编译 NVIDIA GPU 后端（需要 NVIDIA 显卡驱动与 CUDA Toolkit 12.x；不需要时请保持注释）
# cmake -S . -B build-gpu -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=ON
# cmake --build build-gpu

# 可选：编译天数智芯 CoreX GPU 后端（需要 /usr/local/corex 下的 CoreX SDK；
# 该硬件不支持 FP64，F64 算子会自动回退到 CPU 后端）
# cmake -S . -B build-ixuca -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=OFF -DSUPERCHARM_ENABLE_IXUCA=ON
# cmake --build build-ixuca

# 可选：GPU 构建下的测试（不需要时请保持注释）
# ctest --test-dir build-gpu --output-on-failure
```

Windows 请在 Visual Studio 开发者命令行中执行上述命令（或确保 CMake 能找到 C++ 编译器）。可执行文件与运行所需的动态库统一放在 `build\bin`（Linux/macOS 下为 `build/bin`），Windows 下可执行文件为 `build\bin\SuperCharm.exe`，Linux/macOS 下为 `build/bin/SuperCharm`；复制 `bin` 目录即可分发后端。

## 分支说明

- **`main`**：重构与优化版后端，提供现代 CLI、常驻 daemon、多设备批处理以及 UTAU/OpenUtau 兼容的 resampler 接口。
- **`original`**：尽可能忠实复现大市唱的行为与数据格式，作为行为参考基线。

## 项目说明

本仓库是超市唱项目的后端，`SuperCharm.exe` 提供歌声合成、常驻 HTTP daemon 与 UTAU/OpenUtau 兼容的 resampler 接口。前端位于 [SuperCharm-Frontend](https://github.com/dashcharm-dev/SuperCharm-Frontend) 仓库。

```text
# 一次性渲染（兼容 UTAU/OpenUtau 参数布局）
SuperCharm.exe --resampler <参数...>

# 轻量客户端：不加载 Insight7/GPU 模块，只转发给 daemon
SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 <参数...>

# 常驻后端 daemon
SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 --device auto
```

后端 daemon 默认监听 `127.0.0.1:8693`；前端本地编辑器页面使用 `8694` 端口。监听非回环地址必须配置认证 Token；公网部署可使用内置 TLS 或反向代理终止 TLS。

## 设备与批处理

本项目使用 [Insight7](https://github.com/dashcharm-dev/Insight7) 作为后端计算运行时。Insight7 是一个设备无关、语言无关的计算框架；由于 Insight7 支持使用 CPU 和 GPU 进行计算，本项目也同样支持使用 CPU 或 GPU。

- `--device auto`：有可用 GPU 时使用 GPU，否则回退到 CPU；
- `--device gpu`：使用全部可用 GPU；
- `--device gpu:0` / `--device gpu:1`：使用编号为 0 或 1 的 GPU；
- `--device cpu:0`：强制使用 CPU。

当后端同时收到多个独立合成序列时，会把兼容的任务合成 batch，并调度到所选设备，不会逐个串行合成。

## 文档

- [`docs/architecture.md`](docs/architecture.md)：后端架构、合成管线、执行调度以及客户端与 daemon 的边界说明。
- [`docs/cli.md`](docs/cli.md)：命令行参数、resampler/daemon 用法、多声库配置与远程部署说明。
- [`docs/editions.md`](docs/editions.md)：`main` 与 `original` 两条分支/版本的定位与差异。
- [`docs/testing.md`](docs/testing.md)：`.dsc` 项目回归、测试脚本与本地生成 WAV 试听方法。
