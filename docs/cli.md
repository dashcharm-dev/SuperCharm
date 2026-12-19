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
  --vocal-model <vocal.bin> --fricative-model <fricative.bin> \
  --output <out.wav | ->
```

Reads one `supercharm-synthesis-request-v1` JSON payload from standard input
(see [standard-request.md](standard-request.md)) and writes a 16 kHz mono
16-bit PCM WAV. `--output -` writes binary WAV data to stdout. The model paths
point to the original Dashichang acceleration matrices; matrix dimensions are
read from `<voicebank-dir>/voicebank.json` when present (otherwise the standard
64000×1000 vocal / 11772×1000 fricative dimensions are assumed).

`--voicebank-manifest <path>` can be used instead of the three single-bank
flags to select a named bank from a JSON manifest (see below).

### One-shot resampler

```text
SuperCharm.exe --resampler <UTAU/OpenUtau arguments...>
```

Accepts the external-resampler positional layout used by UTAU/OpenUtau:

```text
<input.wav> <output.wav> <tone> <velocity> [flags] [offset_ms] [required_ms]
[consonant_ms] [cutoff_ms] [volume] [modulation] [!tempo_bpm] [pitch_int12]
```

The input WAV is read and resampled to the target tone, duration, consonant,
cutoff, volume, and pitch curve (UTAU `base64-int12` RLE format), writing a
mono 16-bit WAV at 44.1 kHz. Pitch estimation is automatic and the renderer
uses overlap-add granular pitch shifting with phase-period alignment. Missing
optional arguments use UTAU defaults (`required_ms=1000`, `tempo=120`,
`pitch=AA`), and the classic unquoted empty-flags 12-argument quirk is
accepted. Supported resampler flags include `t` (pitch shift in 10-cent
steps), `A` (amplitude modulation following the pitch derivative), and `P`
(peak normalization, optional 0-100 strength). Other UTAU flags are accepted
and ignored.

A matching OpenUtau manifest is shipped at `tools/openutau/SuperCharm.yaml`
and copied beside the built executable; place it next to the executable in
OpenUtau's Resamplers folder so OpenUtau can discover the exposed expressions.
OpenUtau and UTAU invoke external resamplers without any mode switch, so
`SuperCharm.exe` also accepts the positional layout directly (without
`--resampler`) when at least two positional arguments are present.

### Resampler client

```text
SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 <arguments...>
```

The client path does not initialize Insight7, CUDA/GPU contexts, voicebanks,
or engine modules. It reads the input WAV, sends a
`supercharm-resampler-request-v1` JSON payload to `POST /v1/resample`, and
writes the returned WAV to `<output.wav>`. When the target is loopback plain
HTTP and no daemon is listening, the client automatically starts a detached
same-executable daemon with `--resampler-only --idle-exit-seconds 300` (stdio
redirected away from the caller) and retries the request; the auto-started
daemon exits after five minutes without connections.

`--host` defaults to `127.0.0.1`; `--port` defaults to `8693`. Pass `--tls`
for HTTPS, and pass the token through `--auth-token-file <path>` or
`SUPERCHARM_AUTH_TOKEN`. For clients, `--tls-cert <pem>` is the CA/trust file
used to verify the daemon certificate (omit it to use the system trust store).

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
  --voicebank <dir> --vocal-model <vocal.bin> --fricative-model <fricative.bin>
```

Loads Insight7 and shared models once and serves `GET /v1/health`,
`POST /v1/synthesize`, and `POST /v1/resample`. With `--resampler-only` (or
when auto-started by a resampler client) no synthesis voicebanks are loaded;
`POST /v1/resample` remains available and `/v1/synthesize` returns a clear
error until a daemon with voicebanks is started.

Requests are queued and dispatched through a short configurable batching
window (`--scheduler-window-ms`, default `2` ms) to per-device worker threads
(`--workers-per-device`, default `2`) while devices run in parallel. On each
device, concurrent workers serialize timbre-response model evaluation through
a cross-request micro-batcher (`--micro-batch-window-ms`, default `1` ms) that
merges `sample_at_rows` calls from different requests into shared batches of
up to 2048 rows. Requests are routed to the least-loaded device using
estimated note/stage workload. `--idle-exit-seconds <n>` exits the daemon
cleanly after `n` seconds with no active connections (default `0` disables
idle exit).

Non-loopback binds require an authentication token. Built-in TLS is enabled
with `--tls --tls-cert <cert.pem> --tls-key <key.pem>`. Plain HTTP on a
non-loopback address requires `--allow-insecure-remote` and is intended only
for trusted debugging; TLS may also be terminated by a reverse proxy.

### Multiple voicebanks

```text
SuperCharm.exe --backend-daemon --voicebank-manifest <voices.json> ...
```

`voices.json` format:

```json
{
  "format": "supercharm-voicebank-manifest-v1",
  "banks": [
    {
      "name": "zhaolei",
      "voicebank": "assets/voicebank/zhaolei",
      "vocal_model": "assets/models/zhaolei-vocal-acceleration-1000.bin",
      "fricative_model": "assets/models/clear-fricative-acceleration-1000.bin"
    }
  ]
}
```

The daemon preloads every bank for each selected device. A standard synthesis
request selects a bank with the optional string field `"voicebank": "<name>"`;
omitting it uses the first bank. Unknown names return a friendly error listing
available bank names. Paths in the manifest are resolved relative to the
current working directory (absolute paths are recommended).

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
--tls-cert <cert.pem>      # server certificate chain; client CA file
--tls-key <key.pem>        # server private key
--tls                      # enable HTTPS for client or daemon
--allow-insecure-remote
```

A non-loopback bind without a token is rejected. Built-in TLS requires a build
with OpenSSL (`SUPERCHARM_ENABLE_TLS=ON`, the default when OpenSSL is found).
The frontend repository owns its own port `8694`; it is not served by
`SuperCharm.exe`.

## Assets

```text
--assets-dir <path>       # override assets/cache
--manifest <path>         # override assets/manifest.json
```

Large assets are never downloaded implicitly when the manifest is empty or the
AI Studio repository is not configured; the missing-file error tells the user
where to place or fetch the asset.
