# 请求格式

[文档目录](../README.md) · [English](../en/standard-request.md)

前端负责解析工程、把歌词转成音素并展开音节阶段。后端通过标准输入或 `POST /v1/synthesize` 接收相同的 JSON。先看[完整字段示例](../en/standard-request.md#json-fields)，再逐项检查。

| 字段 | 用途 |
| --- | --- |
| `format` | 使用 `supercharm-synthesis-request-v1` |
| `voicebank` | 多声库时按名称选择，省略时使用第一项 |
| `notes` | 每个音符需要起止秒数，有歌词的音符 ID 必须唯一 |
| `pitch_notes` | 可选，省略时从音符得到音高轨迹 |
| `pitch_curve` | 可用连续或阶梯插值覆盖音高 |
| `timbre` | 计算音色的六条曲线，见[声源原理](voice-synthesis.md) |

服务健康检查使用 `GET /v1/health`。合成成功返回 WAV 和采样率、样本数响应头。失败时读取 JSON 中的 `error`。重采样器使用独立的 `POST /v1/resample` 和 `supercharm-resampler-request-v1`。
