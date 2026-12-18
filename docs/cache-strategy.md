# Cache and Asset Strategy

## No acceleration-matrix files on disk

The `main` branch does not ship or cache these files:

```text
female1-current-vocal-acceleration-1000.bin   # ~512 MB
clear-fricative-acceleration-1000.bin         # ~94 MB
```

The spectral-response layer remains part of synthesis, but it is computed from
compact timbre parameters during rendering. Small transient buffers may exist
inside a process; they are never persisted as acceleration-matrix cache files.

The `original` branch keeps the original files for faithful baseline behavior.

`tools/proto/fit_compact_timbre_model.py --binary-out <file.sctm>` exports the
compact timbre model; see [compact-timbre-model.md](compact-timbre-model.md)
for the binary layout and evaluator contract.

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
