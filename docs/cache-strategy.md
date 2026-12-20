# Cache and Asset Strategy

## No acceleration-matrix files on disk

The `main` branch does not ship or cache these files:

```text
female1-current-vocal-acceleration-1000.bin   # ~512 MB
clear-fricative-acceleration-1000.bin         # ~94 MB
```

The vocal spectral-response layer remains part of synthesis, but it is
generated from the request's six timbre curves during rendering. The exact
64000 x 1000 matrix exists only as a transient in-memory buffer for the
request; it is never persisted as an acceleration-matrix cache file.

The clear-fricative spectral-response layer is generated from the voicebank's
`unfiltered-clear-fricative.bin` source asset when the voicebank is loaded.
Its envelope normalization and 8 Hz band accumulation produce the 11772 x 1000
matrix in memory only; the matrix is discarded with the voicebank state. The
`original` branch keeps the original files for faithful baseline behavior.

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
