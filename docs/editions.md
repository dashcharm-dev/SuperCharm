# Branches and Editions

## `original`

The faithful reconstruction branch. It keeps Dashichang behavior, original
voicebank formats, and original acceleration-matrix assets as a baseline for
comparison. Porting mistakes and missing fields in our reconstruction also
belong here.

## `main`

The optimized and refactored backend. It may change architecture, data
representations, and performance characteristics:

- no precomputed acceleration-matrix files on disk;
- vocal and clear-fricative timbre matrices generated on demand in memory
  (from request timbre curves and the voicebank's clear-fricative source asset,
  respectively) with low-level math in the operator layer;
- Insight7 as the required array/GPU layer;
- UTAU/OpenUtau-compatible resampler CLI;
- resident daemon plus lightweight client;
- multi-GPU dynamic batching and scheduling;
- separate `SuperCharm-Frontend` repository for the editor UI.

Behavioral fixes that are simply reconstruction corrections stay in
`original` as well; `main` builds optimizations on top of them.
