# Standard Synthesis Request

[Documentation](../README.md) · [简体中文](../zh-CN/standard-request.md)

The backend accepts its own engine-facing request format and never reads
`.dsc` project files. Project parsing belongs to `SuperCharm-Frontend`, which
converts a project into `supercharm-synthesis-request-v1`. Frontends also own
lyric-to-phoneme conversion (G2P) and syllable stage template expansion: the
request carries the resulting phoneme specs and baked stages, and the backend
does not read G2P, lexicon, or stage-template files.

## Transport

- One-shot: `SuperCharm.exe --synthesize --voicebank <dir> --output
  <out.wav | ->` reads one JSON request from stdin and writes a 16-bit mono
  WAV at 16 kHz. Vocal timbre curves are supplied in the request's `"timbre"`
  field; both vocal and clear-fricative responses are generated in memory.
- Daemon: the resident HTTP daemon accepts the same JSON body on
  `POST /v1/synthesize` and returns `audio/wav` plus
  `X-SuperCharm-Sample-Rate` and `X-SuperCharm-Samples` headers. Errors are
  returned as JSON: `{"error":"<human-readable message>"}`.
- Lightweight client:
  `SuperCharm.exe --client --host 127.0.0.1 --port 8693 --output <out.wav | ->`
  reads the same JSON from stdin, POSTs it to `/v1/synthesize`, and writes the
  returned WAV without initializing Insight7 or loading voicebank/models.
- Health check: `GET /v1/health` returns a small JSON status document.
- Resampler: the daemon also accepts
  `supercharm-resampler-request-v1` JSON bodies on `POST /v1/resample` and
  returns `audio/wav`.
- Authentication: when a token is configured (`--auth-token-file` or
  `SUPERCHARM_AUTH_TOKEN`), requests must send `Authorization: Bearer <token>`.
  Built-in HTTPS is enabled on the daemon with `--tls --tls-cert --tls-key`
  and on clients with `--tls` (and optional `--tls-cert <ca.pem>`); TLS may
  also be terminated by a reverse proxy.

The request format is independent of any project-file dialect and can be
produced by any frontend or tool.

## JSON fields

```json
{
  "format": "supercharm-synthesis-request-v1",
  "voicebank": "zhaolei",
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
  "timbre": {
    "amplitude": {
      "min_value": 0,
      "max_value": 1,
      "points": [{ "harmonic": 1, "value": 0 }]
    },
    "amplitude_speed": {
      "min_value": 0,
      "max_value": 10,
      "points": [{ "harmonic": 1, "value": 0.2 }]
    },
    "amplitude_random": {
      "min_value": -1,
      "max_value": 1,
      "points": [{ "harmonic": 1, "value": 0.5 }]
    },
    "frequency": {
      "min_value": -0.15,
      "max_value": 0.15,
      "points": [{ "harmonic": 1, "min_value": -0.01, "max_value": 0.01 }]
    },
    "frequency_speed": {
      "min_value": 0,
      "max_value": 10,
      "points": [{ "harmonic": 1, "value": 0.2 }]
    },
    "frequency_random": {
      "min_value": -1,
      "max_value": 1,
      "points": [{ "harmonic": 1, "value": 0.5 }]
    }
  },
  "timbre_filter": null,
  "techniques": [],
  "clear_consonant_gain": 1.0,
  "following_transitions": {},
  "core_continuations": {},
  "baked_stages": {
    "n0": {
      "core": [
        {
          "start_key": "a",
          "end_key": "a",
          "type": "voiced_core",
          "duration": 1000
        }
      ]
    }
  },
  "phoneme_specs": {
    "n0": [
      { "sym": "a", "role": "N", "natural": 0.1, "stretch": 1.0 }
    ]
  }
}
```

### Notes

- `voicebank`: optional bank name from `--voicebank-manifest`; omitted selects
  the first bank. Single-bank launches use the name `default`.
- `notes`: required array. Each object needs `start_seconds` and
  `end_seconds`; `lyric` may be empty for rest/gap entries and is otherwise an
  opaque label (used for note identification/tie grouping, never converted to
  phonemes by the backend). `id` defaults to `n<index>`, `midi` defaults to
  `60`. Optional fields: `early_end_seconds`, `attack_seconds`,
  `release_seconds`, `put_clear_in_previous_note`, `coda_stage`. Ids of
  lyric-bearing notes must be non-empty and unique.
- `pitch_notes`: optional array overriding the pitch track; if omitted, pitch
  notes are derived from `notes`. Each entry needs `end_seconds >
  start_seconds`.
- `pitch_curve`: optional array of `{"time_seconds", "midi_pitch",
  "interpolation"}` points (strictly increasing times). When present it
  overrides pitch evaluation with continuous linear interpolation between
  points (or stepwise when `interpolation` is `1`), carrying front-end pitch
  bends and vibrato curves into the engine.
- `voice`: optional engine voice parameters. Missing fields keep the defaults
  shown above.
- Supply exactly one vocal source per request. Use `recorded_timbre` for
  recorded voices. It contains `sample_rate` (8000 to 192000 Hz), `samples`
  (up to 960000 normalized mono PCM values) and `regions` (1 to 50 objects).
  Each region specifies inclusive zero-based `start` and `end` sample indices,
  `start_hz` and `end_hz` at the marked harmonic, integer `multiplier` (1–50)
  and 50 booleans in `enabled`. Cover at least harmonics 1–25 and select at
  least 20 usable cycles per region. Shorter regions take precedence.
  For pre-analyzed sources, supply `sample_rate` (16000) and
  `spectrum` in place of `samples` and `regions`. Set `frame_size` to the original
  analysis length (8–20000), `reference_hz` to the fundamental (10–2000 Hz),
  `bins` to pairs of phase in radians and amplitude starting at DFT bin 1,
  and `peaks` to ordered triples of frequency, magnitude and authored knot
  count. A count below three selects the default harmonic envelope.
  Optional `recorded_timbre.thickness` holds 50 harmonic controls in [-1, 1].
  For nonzero values, include `spectrum.knots` for all peaks with at least three
  knots, concatenated in order. Each row contains frequency, magnitude,
  left handle dx and dy, and right handle dx and dy. PCM sources also accept
  `recorded_timbre.shaping` with 50 noise suppression values in [0, 1].
  Omitting either array leaves that adjustment at zero.
- `timbre` for computed voices is an object containing the six
  timbre curve definitions shown above. Each value curve uses `min_value`,
  `max_value`, and `points` entries with `harmonic` and `value`; `frequency`
  uses `min_value` and `max_value` per control point. The backend resolves these
  curves and generates the exact vocal spectral response for the request
  without reading `.dsc` project files or caching matrices on disk. On-demand
  vocal synthesis fails with a clear error when this field is omitted.
- `timbre_filter`: `null`, an array of filter values, or
  `{"harmonic": bool, "points": [{"start_x", "peak_x", "end_x", "left_sharp",
  "right_sharp", "peak", "increase"}]}`.
- `techniques`: optional array of `trill` or `frequency` modulation events with
  `start`, `end`, `peak`, `rate`, `phase`, `sharp`, `peak_at`, `increase`, and
  optional `sine_ratio` in `[0, 1]`.
- `following_transitions` and `core_continuations`: optional per-note engine
  controls keyed by note id.
- `baked_stages`: required object keyed by note id. Every note with a lyric
  must have a non-empty `"core"` array (frontends expand the syllable stage
  template before sending the request). Each segment requires `"start_key"`,
  `"end_key"`, `"type"`, and `"duration"` (geometry units) and may include
  `"clear_duration"`, `"pre_voiced_duration"`, `"continues"`, `"to_continue"`,
  `"start_control_time"`, `"start_control_freq"`, `"end_control_time"`,
  `"end_control_freq"`, `"start_influencer"`, `"start_influence"`,
  `"end_influencer"`, `"end_influence"`, and `"volume_envelope"` (an array of
  `{"x", "y", "left_dx", "left_dy", "right_dx", "right_dy"}` anchors).
  `"type"` is an English stage type identifier such as `voiced_core`,
  `voiced_transition`, `voiced_consonant`, `clear_fricative`,
  `voiceless_plosive`, `voiced_plosive`, `voiced_consonant_after_voiceless`,
  `voiced_consonant_to_vowel`, `voiced_plosive_to_vowel`,
  `english_bglr_plosive`, `english_bglr_clear_fricative`,
  `english_bglr_transition`, `pre_voiced_voiced_consonant`, `affricate`, or a
  legacy `legacy_<digits>` identifier. For baked notes the engine derives the
  nucleus span count from the number of `voiced_core` segments.
- `phoneme_specs`: required object keyed by note id. Each value is an array of
  `{"sym", "role", "natural"?, "stretch"?}` entries, where `role` is `"O"`
  (onset), `"N"` (nucleus), or `"C"` (coda), and `natural`/`stretch` are
  optional finite phoneme duration weights. Frontends perform G2P/pronunciation
  lookup and provide specs for every lyric-bearing note.
- All `*_seconds` fields (`start_seconds`, `end_seconds`, transition, attack,
  release, early-end, and technique times) are in seconds.
- `total_seconds`: optional non-negative length; `0` derives the length from
  the last note end.
- Only sample rate `16000` is currently supported; other rates return a clear
  unsupported-value error.
