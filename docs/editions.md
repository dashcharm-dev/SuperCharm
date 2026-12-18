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
- compact timbre parameters evaluated on demand (route A);
- Insight7 as the required array/GPU layer;
- UTAU/OpenUtau-compatible resampler CLI;
- resident daemon plus lightweight client;
- multi-GPU dynamic batching and scheduling;
- separate `SuperCharm-Frontend` repository for the editor UI.

Behavioral fixes that are simply reconstruction corrections stay in
`original` as well; `main` builds optimizations on top of them.
