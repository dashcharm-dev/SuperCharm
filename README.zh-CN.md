[![EN](https://img.shields.io/badge/lang-EN-red.svg)](README.md)
[![简体中文](https://img.shields.io/badge/lang-简体中文-blue.svg)](README.zh-CN.md)
[![繁體中文](https://img.shields.io/badge/lang-繁體中文-green.svg)](README.zh-TW.md)

# SuperCharm（超市唱）

**SuperCharm（超市唱）** 是对大市唱（AllSing / Dashichang）歌声合成引擎与本地后端的彻底重建和优化项目。原网站 `dashichang.work` 目前仍会不时复活，但服务并不稳定。

项目处于早期开发阶段。后端正在重写为跨平台 C++ 应用，并使用 Insight7 作为数组计算与 GPU 执行层。

## 分支说明

- **`original`**：尽可能忠实复现大市唱行为与数据格式，保留原始加速缓存资产和行为基线。
- **`main`**：优化与重构版后端。去掉磁盘上的加速矩阵缓存，改为紧凑参数现场计算；提供现代 CLI、常驻 daemon 和 UTAU/OpenUtau 兼容的 resampler 接口。

## 后端优先

`SuperCharm.exe` 只做后端。编辑器界面独立为 `SuperCharm-Frontend` 仓库。

```text
# 一次性渲染（兼容 UTAU/OpenUtau 参数布局）
SuperCharm.exe --resampler <参数...>

# 轻量客户端：不加载 Insight7/GPU 模块，只转发给 daemon
SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 <参数...>

# 常驻后端 daemon
SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 --device auto
```

后端 daemon 默认监听 `127.0.0.1:8693`；`SuperCharm-Frontend` 的本地编辑器页面使用 `8694` 端口。监听非回环地址必须配置认证 Token；公网部署可使用内置 TLS 或反向代理终止 TLS。

## 设备与批处理

`main` 分支硬依赖 Insight7：

- `--device auto`：有 GPU 时使用 GPU，否则回退 CPU；
- `--device gpu`：使用全部可用 GPU；
- `--device gpu:0` / `--device gpu:1`：限定单张 GPU；
- `--device cpu:0`：强制 CPU。

当后端同时收到多个独立合成序列时，会把兼容的任务合成 batch，并智能调度到全部可用 GPU，不会逐个串行合成。

## 声库与资产

声库是用户提供的通用数据包，不会被硬编码进可执行文件。`main` 分支保存紧凑音色参数，在合成时现场计算频谱响应；不会分发 512MB/94MB 的预计算加速矩阵文件。

大资产通过 `assets/manifest.json` 描述，存放在本地缓存目录中；使用前会校验文件大小与 SHA-256。

## 文档

- [`docs/architecture.md`](docs/architecture.md)
- [`docs/cli.md`](docs/cli.md)
- [`docs/cache-strategy.md`](docs/cache-strategy.md)
- [`docs/editions.md`](docs/editions.md)
- [`docs/compact-timbre-model.md`](docs/compact-timbre-model.md)
- [`tools/proto/fit_compact_timbre_model.py`](tools/proto/fit_compact_timbre_model.py)

## 状态

仓库正在积极构建中。在后端接口稳定之前，API 和数据格式可能发生变化。
