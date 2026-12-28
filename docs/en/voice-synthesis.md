# How SuperCharm synthesizes a singing voice

[Documentation](../README.md) · [简体中文](../zh-CN/voice-synthesis.md)

Consider a singer holding a vowel and moving up an octave. The pitch doubles,
but the listener can still identify the vowel. SuperCharm controls these two
features separately. Pitch determines how quickly the renderer moves through
a source waveform. The phoneme determines which frequency regions it emphasizes.

## Building a voice from six curves

The [vocal generator](../../src/engine/vocal_timbre_generator.cpp) evaluates
six curves by harmonic number. Three describe the amount, speed and random
distribution of amplitude variation. Three do the same for frequency.
For each of 50 harmonics, the generator draws control points, interpolates
across the loop boundary and centers the frequency deviations.

The [waveform operator](../../src/ops/timbre_ops.cpp) accumulates phase before
evaluating a sine. For harmonic h, the calculation can be written as

```text
phase[0] = 0
phase[n+1] = phase[n] + 2π × 80 × h / 64000 × (1 + deviation[n])
wave[n] = amplitude[n] × sin(phase[n])
```

The 80 Hz reference belongs to the source model. The score supplies the sung
pitch. In particular, the tenth harmonic starts with a nominal frequency of
800 Hz. Modulation spreads energy around that frequency.

## Turning the source into vowels

The generator applies a windowed Fourier transform and reconstructs narrow
bands. Each column of the response matrix contains a signed waveform for
one band. Its logical size is 64,000 rows by 1,000 bands at 8 Hz spacing.
Only the first 504 columns are populated for this generator. See the
[architecture guide](architecture.md) for memory use and caching.

The [spectral controls](../../src/engine/spectral_parameters.cpp) interpolate
between phoneme stages, scale frequency intervals and shape their edges.
The [timbre model](../../src/engine/timbre_model.cpp) samples the matrix at
the current phase and sums the weighted contributions. A region near 800 Hz
can emphasize harmonic 8 at 100 Hz and harmonic 4 at 200 Hz. This illustrates
how a vowel can survive a pitch change. Actual weights also depend on vocal
tract scaling and low-harmonic controls.

## What requires a recording?

The six curves suffice to generate the voiced response. The
[fixture test](../../tests/vocal_timbre_generator_test.cpp) checks selected
samples against the original implementation. It cannot establish how the
author chose the curve values.

The original Dashichang editor labels the Zhao Lei preset as a recording of
the developer's own voice. Its preset class describes a sustained “ah” with
a manually added spectral envelope. These descriptions appear in the
original distribution under `www/_742/_781.htm` and `www/_742/_749.js`.
The editor also offers a separate extraction tool in `www/_742/_762.htm`.
This evidence does not identify a specific inverse filtering algorithm.
SuperCharm's [recorded timbre code](../../src/engine/recorded_timbre.cpp)
provides a separate path for analyzing PCM.

For an /s/ onset, the [fricative generator](../../src/engine/fricative_timbre_generator.cpp)
reads `unfiltered-clear-fricative.bin`. It interpolates 31 envelope points
with a natural cubic spline and normalizes 5,885 spectral pairs. The file
format alone cannot establish whether the source was recorded or generated.

## Related research

These papers explain related techniques. Direct influence on Dashichang
has not been established.

- [The KTH rule system for singing synthesis](https://www.speech.kth.se/qpsr/1995/1995_36_1_001-022.pdf) covers performance, vowel and consonant rules.
- [The CHANT Project](https://www.ee.columbia.edu/~dpwe/papers/RodetPB84-CHANT.pdf) describes formant-based singing synthesis using local waveforms.
- [Klatt’s formant synthesizer](https://www.cpcwiki.eu/imgs/2/21/Klatt-1980-JAS000971.pdf) uses digital resonators. Compare them with SuperCharm’s band weights.
- [Spectral Modeling Synthesis](https://mtg.upf.edu/node/251) models time-varying sinusoids and a stochastic residual. SuperCharm can generate trajectories directly from curves.
- [Synthesis of consonants in singing](https://pubs.aip.org/asa/jasa/article/75/S1/S10/656909/Synthesis-of-consonants-in-singing) discusses noise sources and filtering for consonants.
