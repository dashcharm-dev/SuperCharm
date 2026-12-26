[![EN](https://img.shields.io/badge/lang-EN-red.svg)](README.md)
[![简体中文](https://img.shields.io/badge/lang-简体中文-blue.svg)](README.zh-CN.md)
[![繁體中文](https://img.shields.io/badge/lang-繁體中文-green.svg)](README.zh-TW.md)

# SuperCharm（超市唱）

**SuperCharm（超市唱）** 是對大市唱（AllSing / Dashichang）歌聲合成引擎與本地後端的徹底重建與最佳化專案。「超市唱」是「超級大市唱」的簡寫。原網站 `dashichang.work` 目前仍會不時復活，但服務並不穩定。

本倉庫是超市唱專案的後端，採用跨平台 C++ 實作。

## 編譯與使用

### 編譯環境

- CMake 3.20 或更新版本
- 支援 C++17 的編譯器（如 GCC 11+、Clang 14+ 或 MSVC 2022+）
- Git
- Ninja（建議；未安裝時可移除 `-G Ninja`，改用系統預設產生器）
- 選用：NVIDIA 顯示卡驅動程式與 CUDA Toolkit 12.x，或其他由 Insight7 支援的 GPU 後端
- 選用：Python 3，用於整合測試
- OpenSSL 1.1.1 或更新版本，用於內建 TLS（不需要 TLS 時可在設定時加入 `-DSUPERCHARM_ENABLE_TLS=OFF`）

### 從原始碼編譯

```bash
git clone https://github.com/dashcharm-dev/SuperCharm.git
cd SuperCharm
git clone --depth 1 --recurse-submodules https://github.com/dashcharm-dev/Insight7.git third_party/Insight7

# CPU 建置（未安裝 OpenSSL 時請在設定指令末尾加入 -DSUPERCHARM_ENABLE_TLS=OFF；
# 已安裝但位於非預設位置（例如 vcpkg）時，請在設定指令加入 -DCMAKE_PREFIX_PATH=<OpenSSL 前綴>）
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=OFF
cmake --build build

# 選用：CPU 測試（包含完整渲染全部 .dsc 到 build/test-output/wav，耗時較長；加上 -LE full-render 可略過完整試聽渲染）
# ctest --test-dir build --output-on-failure

# 選用：編譯 NVIDIA GPU 後端（需要 NVIDIA 顯示卡驅動程式與 CUDA Toolkit 12.x；不需要時請保持註解）
# cmake -S . -B build-gpu -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=ON
# cmake --build build-gpu

# 選用：編譯天數智芯 CoreX GPU 後端（需要 /usr/local/corex 下的 CoreX SDK；
# 該硬體不支援 FP64，F64 算子會自動回退到 CPU 後端）
# cmake -S . -B build-ixuca -G Ninja -DCMAKE_BUILD_TYPE=Release -DSUPERCHARM_ENABLE_CUDA=OFF -DSUPERCHARM_ENABLE_IXUCA=ON
# cmake --build build-ixuca

# 選用：GPU 建置下的測試（不需要時請保持註解）
# ctest --test-dir build-gpu --output-on-failure
```

Windows 請在 Visual Studio 開發人員命令提示字元中執行上述指令（或確保 CMake 能找到 C++ 編譯器）。可執行檔與執行所需的動態庫統一放在 `build\bin`（Linux/macOS 下為 `build/bin`），Windows 下可執行檔為 `build\bin\SuperCharm.exe`，Linux/macOS 下為 `build/bin/SuperCharm`；複製 `bin` 目錄即可分發後端。

## 分支說明

- **`main`**：重構與最佳化版後端，提供現代 CLI、常駐 daemon、多裝置批次處理以及 UTAU/OpenUtau 相容的 resampler 介面。
- **`original`**：盡可能忠實復現大市唱的行為與資料格式，作為行為參考基線。

## 專案說明

本倉庫是超市唱專案的後端，`SuperCharm.exe` 提供歌聲合成、常駐 HTTP daemon 與 UTAU/OpenUtau 相容的 resampler 介面。前端位於 [SuperCharm-Frontend](https://github.com/dashcharm-dev/SuperCharm-Frontend) 倉庫。

```text
# 一次性渲染（相容 UTAU/OpenUtau 參數佈局）
SuperCharm.exe --resampler <參數...>

# 輕量客戶端：不載入 Insight7/GPU 模組，只轉發給 daemon
SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 <參數...>

# 常駐後端 daemon
SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 --device auto
```

後端 daemon 預設監聽 `127.0.0.1:8693`；前端本地編輯器頁面使用 `8694` 埠。監聽非回環位址必須設定認證 Token；公網部署可使用內建 TLS 或反向代理終止 TLS。

## 裝置與批次處理

本專案使用 [Insight7](https://github.com/dashcharm-dev/Insight7) 作為後端運算執行環境。Insight7 是一個裝置無關、語言無關的計算框架；由於 Insight7 支援使用 CPU 與 GPU 進行運算，本專案同樣支援使用 CPU 或 GPU。

- `--device auto`：有可用 GPU 時使用 GPU，否則回退到 CPU；
- `--device gpu`：使用全部可用 GPU；
- `--device gpu:0` / `--device gpu:1`：使用編號為 0 或 1 的 GPU；
- `--device cpu:0`：強制使用 CPU。

當後端同時收到多個獨立合成序列時，會把相容的任務合成 batch，並調度到所選裝置，不會逐個串行合成。

## 文件

- [`docs/architecture.md`](docs/architecture.md)：後端架構、合成管線、執行排程以及用戶端與 daemon 的邊界說明。
- [`docs/cli.md`](docs/cli.md)：命令列參數、resampler/daemon 用法、多聲庫設定與遠端部署說明。
- [`docs/editions.md`](docs/editions.md)：`main` 與 `original` 兩條分支/版本的定位與差異。
- [`docs/testing.md`](docs/testing.md)：`.dsc` 專案回歸、測試腳本與本地產生 WAV 試聽方法。
