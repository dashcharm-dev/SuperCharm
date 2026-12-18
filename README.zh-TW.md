[![EN](https://img.shields.io/badge/lang-EN-red.svg)](README.md)
[![简体中文](https://img.shields.io/badge/lang-简体中文-blue.svg)](README.zh-CN.md)
[![繁體中文](https://img.shields.io/badge/lang-繁體中文-green.svg)](README.zh-TW.md)

# SuperCharm（超市唱）

**SuperCharm（超市唱）** 是對大市唱（AllSing / Dashichang）歌聲合成引擎與本地後端的徹底重建與優化專案。原網站 `dashichang.work` 目前仍會不時復活，但服務並不穩定。

專案處於早期開發階段。後端正在重寫為跨平台 C++ 應用，並使用 Insight7 作為陣列計算與 GPU 執行層。

## 分支說明

- **`original`**：盡可能忠實復現大市唱行為與資料格式，保留原始加速快取資產與行為基線。
- **`main`**：最佳化與重構版後端。移除磁碟上的加速矩陣快取，改為緊湊參數即時計算；提供現代 CLI、常駐 daemon 與 UTAU/OpenUtau 相容的 resampler 介面。

## 後端優先

`SuperCharm.exe` 只做後端。編輯器介面獨立為 `SuperCharm-Frontend` 倉庫。

```text
# 一次性渲染（相容 UTAU/OpenUtau 參數佈局）
SuperCharm.exe --resampler <參數...>

# 輕量客戶端：不載入 Insight7/GPU 模組，只轉發給 daemon
SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 <參數...>

# 常駐後端 daemon
SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 --device auto
```

後端 daemon 預設監聽 `127.0.0.1:8693`；`SuperCharm-Frontend` 的本地編輯器頁面使用 `8694` 埠。監聽非回環位址必須設定認證 Token；公網部署可使用內建 TLS 或反向代理終止 TLS。

## 裝置與批次處理

`main` 分支硬依賴 Insight7：

- `--device auto`：有 GPU 時使用 GPU，否則回退 CPU；
- `--device gpu`：使用全部可用 GPU；
- `--device gpu:0` / `--device gpu:1`：限定單張 GPU；
- `--device cpu:0`：強制 CPU。

當後端同時收到多個獨立合成序列時，會把相容的任務合成 batch，並智慧調度到全部可用 GPU，不會逐個串行合成。

## 聲庫與資產

聲庫是使用者提供的通用資料包，不會被硬編碼進可執行檔。`main` 分支儲存緊湊音色參數，在合成時即時計算頻譜響應；不會分發 512MB/94MB 的預計算加速矩陣檔案。

大型資產透過 `assets/manifest.json` 描述，存放在本地快取目錄中；使用前會校驗檔案大小與 SHA-256。

## 文件

- [`docs/architecture.md`](docs/architecture.md)
- [`docs/cli.md`](docs/cli.md)
- [`docs/cache-strategy.md`](docs/cache-strategy.md)
- [`docs/editions.md`](docs/editions.md)
- [`docs/compact-timbre-model.md`](docs/compact-timbre-model.md)
- [`tools/proto/fit_compact_timbre_model.py`](tools/proto/fit_compact_timbre_model.py)

## 狀態

倉庫正在積極構建中。在後端介面穩定之前，API 與資料格式可能發生變化。
