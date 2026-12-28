# 命令行

[文档目录](../README.md) · [English](../en/cli.md)

以下示例在 Windows 的 cmd.exe 中运行。准备好声库目录 voicebank 和前端生成的 [request.json](standard-request.md) 后，单次合成可用

```bat
SuperCharm.exe --synthesize --voicebank voicebank --output out.wav < request.json
```

重复合成时可让服务常驻。在第一个终端启动服务，在第二个终端运行客户端。

```bat
SuperCharm.exe --backend-daemon --voicebank voicebank --host 127.0.0.1 --port 8693
```

```bat
SuperCharm.exe --client --host 127.0.0.1 --port 8693 --output out.wav < request.json
```

- 指定 CPU 或首张 GPU 可用 `--device cpu:0` 或 `--device gpu:0`。默认双精度，单精度可用 `--dtype f32`。
- UTAU/OpenUtau 可以直接传入重采样器的位置参数，也可以显式指定 `--resampler`。
- 多声库可用 `--voicebank-manifest`。部署前请查阅[远程访问与认证选项](../en/cli.md#remote-deployment-flags)。
