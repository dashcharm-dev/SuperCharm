# 测试与试听

[文档目录](../README.md) · [English](../en/testing.md)

在已启用测试并完成构建的仓库根目录运行。将 build 换成本地构建目录。

```sh
ctest --test-dir build -LE full-render --output-on-failure
```

快速测试包含工程冒烟测试，试听文件位于 `build/test-output/smoke/`。完整渲染耗时更长，运行前请保存 `build/test-output/wav/` 中要保留的旧结果，测试会清理该输出目录。

```sh
ctest --test-dir build -R dsc_projects_full_render_test --output-on-failure
```

工程解析仅在测试辅助程序中进行。可运行 `python tests/integration/dsc_parity_test.py` 单独核对编辑器参考数据。要限制工程数量、指定设备或比较多个入口，参见[回归脚本参数](../en/testing.md#local-full-render-and-listening)。
