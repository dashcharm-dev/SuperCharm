# SuperCharm CLI

`SuperCharm.exe` is a single backend executable with three execution modes.

## Input boundary

The backend never reads, detects, or parses `.dsc` project files or the
frontend's internal project schema. Project files are parsed by
`SuperCharm-Frontend`, which converts them into the backend's standard request
format.

Backend requests are accepted only as:

- the standard request payload on standard input (`stdin`), or
- the standard request payload in an HTTP `POST` body sent to the daemon, or
- UTAU/OpenUtau external-resampler arguments for the one-shot/client resampler
  modes.

## Modes

### Standard stdin synthesis

```text
SuperCharm.exe --synthesize --voicebank <dir> \
  --vocal-model <vocal.sctm> --fricative-model <fricative.sctm> \
  --output <out.wav | ->
```

Reads one `supercharm-synthesis-request-v1` JSON payload from standard input
(see [standard-request.md](standard-request.md)) and writes a 16 kHz mono
16-bit PCM WAV. `--output -` writes binary WAV data to stdout.

### One-shot renderer

```text
SuperCharm.exe --resampler <UTAU/OpenUtau arguments...>
```

Accepts the external-resampler argument layout used by UTAU/OpenUtau, loads
Insight7 and the requested voicebank, renders the output WAV, and exits.

### Lightweight client

```text
SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 <arguments...>
```

The client path must not initialize Insight7, CUDA/GPU contexts, voicebanks,
or engine modules. It forwards the request to a daemon and writes the returned
WAV to the requested output path.

`--host` defaults to `127.0.0.1`; `--port` defaults to `8693`. Use `--tls` for
HTTPS, and pass the token through `--auth-token-file <path>` or
`SUPERCHARM_AUTH_TOKEN` rather than command-line arguments.

### Standard request client

```text
SuperCharm.exe --client --host 127.0.0.1 --port 8693 --output <out.wav | ->
```

Reads a `supercharm-synthesis-request-v1` JSON payload from stdin and forwards
it to the daemon's `POST /v1/synthesize` endpoint. It does not initialize
Insight7 or load voicebanks/models.

### Resident daemon

```text
SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 --device auto \
  --voicebank <dir> --vocal-model <vocal.sctm> --fricative-model <fricative.sctm>
```

Loads Insight7 and shared models once and serves `GET /v1/health` and
`POST /v1/synthesize`. Non-loopback binds without a token are refused; plain
HTTP on a non-loopback address additionally requires
`--allow-insecure-remote` until built-in TLS is implemented. TLS can be
terminated by a reverse proxy.

## Device flags

```text
--device auto       # default: all available GPUs, otherwise cpu:0
--device gpu        # all available GPUs
--device gpu:0      # one explicit GPU
--device gpu:1      # another explicit GPU
--device cpu:0      # CPU only
--list-devices
```

## Remote deployment flags

```text
--auth-token-file <file>
--tls-cert <cert.pem>
--tls-key <key.pem>
--allow-insecure-remote
```

A non-loopback bind without a token is rejected. TLS may be terminated by the
daemon or by a reverse proxy. The frontend repository owns its own port
`8694`; it is not served by `SuperCharm.exe`.

## Assets

```text
--assets-dir <path>       # override assets/cache
--manifest <path>         # override assets/manifest.json
```

Large assets are never downloaded implicitly when the manifest is empty or the
AI Studio repository is not configured; the missing-file error tells the user
where to place or fetch the asset.
