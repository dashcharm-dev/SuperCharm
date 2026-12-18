# Cache and Asset Strategy

## Original acceleration-matrix files

The `original` branch keeps and loads the original acceleration-matrix files
for faithful baseline behavior:

```text
female1-current-vocal-acceleration-1000.bin   # ~512 MB, 8-byte header + block-major f64
clear-fricative-acceleration-1000.bin         # ~94 MB, headerless row-major f64
```

Matrix dimensions and block width are read from `voicebank.json`
(`dsc-voicebank-1`), falling back to the standard Dashichang dimensions when
the file is absent. The `main` branch replaces these files with compact timbre
parameters evaluated on demand; see [compact-timbre-model.md](compact-timbre-model.md).

## Shared assets

The repository tracks only `assets/manifest.json` and documentation. Downloaded
or manually copied payloads live in the ignored `assets/cache/` directory.

```text
assets/
├── manifest.json
└── cache/          # ignored by git
```

Each manifest entry records:

```json
{
  "path": "mandarin-stage-templates.json",
  "size": 838535,
  "sha256": "...",
  "source": "AI Studio dataset"
}
```

At configure/build time a CMake script checks each file in `assets/cache/`:

1. File exists and size matches.
2. SHA-256 matches.
3. If both match, use the file and skip downloading.
4. If missing or mismatched, remove the invalid entry and fetch it into a
   temporary location; verify again and move it into place atomically.

Users may copy assets manually into `assets/cache/` to skip the remote step.
Deleting `assets/cache/` forces a fresh fetch when AI Studio is configured.

AI Studio integration is intentionally deferred until the dataset service is
stable again. The local cache and verification path are implemented first.
`SUPERCHARM_ASSET_DIR` can override the cache directory for a local checkout.
