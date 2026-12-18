# Assets

`assets/manifest.json` is tracked by git. Payload files are placed under
`assets/cache/` (ignored by git) either by manual copy or by the configured
AI Studio fetch step.

The manifest format is:

```json
{
  "format": "supercharm-assets-v1",
  "assets": [
    {
      "path": "relative/path/to/file.bin",
      "size": 12345,
      "sha256": "hex digest",
      "source": "AI Studio dataset"
    }
  ]
}
```

Acceleration matrices are not listed in `main`; see
[`docs/cache-strategy.md`](../docs/cache-strategy.md).
