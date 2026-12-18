# Standard Synthesis Request

The backend accepts its own engine-facing request format and never reads
`.dsc` project files. Project parsing belongs to `SuperCharm-Frontend`, which
converts a project into `supercharm-synthesis-request-v1`.

## Transport

- One-shot: `SuperCharm.exe --synthesize --voicebank <dir> --vocal-model
  <vocal.sctm> --fricative-model <fricative.sctm> --output <out.wav | ->` reads
  one JSON request from stdin and writes a 16-bit mono WAV at 16 kHz.
- Daemon: the resident HTTP daemon accepts the same JSON body on
  `POST /v1/synthesize` and returns `audio/wav` plus
  `X-SuperCharm-Sample-Rate` and `X-SuperCharm-Samples` headers. Errors are
  returned as JSON: `{"error":"<human-readable message>"}`.
- Lightweight client:
  `SuperCharm.exe --client --host 127.0.0.1 --port 8693 --output <out.wav | ->`
  reads the same JSON from stdin, POSTs it to `/v1/synthesize`, and writes the
  returned WAV without initializing Insight7 or loading voicebank/models.
- Health check: `GET /v1/health` returns a small JSON status document.
- Authentication: when a token is configured (`--auth-token-file` or
  `SUPERCHARM_AUTH_TOKEN`), requests must send `Authorization: Bearer <token>`.
  Built-in TLS is not implemented yet; use a TLS reverse proxy for encrypted
  remote access.

The request format is independent of any project-file dialect and can be
produced by any frontend or tool.

## JSON fields

```json
{
  "format": "supercharm-synthesis-request-v1",
  "sample_rate": 16000,
  "total_seconds": 0.7,
  "notes": [
    {
      "id": "n0",
      "lyric": "一",
      "midi": 60,
      "start_seconds": 0.05,
      "end_seconds": 0.55,
      "transition_left_seconds": 0.04,
      "transition_right_seconds": 0.04,
      "put_clear_in_previous_note": false,
      "coda_stage": false
    }
  ],
  "pitch_notes": [],
  "voice": {
    "formant_width": 3.0,
    "high_formant_shift": -0.2,
    "height": 150.1,
    "preserve_low_harmonics": true,
    "first_harmonic_gain": 1.32,
    "second_harmonic_gain": 1.32,
    "filter_follows_frequency": false
  },
  "timbre_filter": null,
  "techniques": [],
  "clear_consonant_gain": 1.0,
  "following_transitions": {},
  "core_continuations": {}
}
```

### Notes

- `notes`: required array. Each object needs `start_seconds` and
  `end_seconds`; `lyric` may be empty for rest/gap entries. `id` defaults to
  `n<index>`, `midi` defaults to `60`. Optional fields: `early_end_seconds`,
  `attack_seconds`, `release_seconds`, `put_clear_in_previous_note`,
  `coda_stage`.
- `pitch_notes`: optional array overriding the pitch track; if omitted, pitch
  notes are derived from `notes`.
- `voice`: optional engine voice parameters. Missing fields keep the defaults
  shown above.
- `timbre_filter`: `null`, an array of filter values, or
  `{"harmonic": bool, "points": [{"start_x", "peak_x", "end_x", "left_sharp",
  "right_sharp", "peak", "increase"}]}`.
- `techniques`: optional array of `trill` or `frequency` modulation events with
  `start`, `end`, `peak`, `rate`, `phase`, `sharp`, `peak_at`, `increase`, and
  optional `sine_ratio` in `[0, 1]`.
- `following_transitions` and `core_continuations`: optional per-note engine
  controls keyed by note id.
- Only sample rate `16000` is currently supported; other rates return a clear
  unsupported-value error.
