#pragma once

#include <cstdint>
#include <vector>

#include "insight/core/array.h"
#include "insight/core/place.h"
#include "supercharm/engine/compute_dtype.h"
#include "supercharm/engine/timbre_curves.h"

namespace supercharm::engine {

constexpr int64_t kVocalTimbreRows = 64000;
constexpr int64_t kVocalTimbreBands = 1000;
constexpr double kVocalTimbreReferenceF0 = 80.0;
constexpr double kVocalTimbreSampleRate = 16000.0;

// Generates the original 64000 x 1000 vocal acceleration matrix from the six
// timbre curves (FUN_0041eb30 -> FUN_0041f030 -> FUN_0041f790). The returned
// vector is row-major: row * kVocalTimbreBands + band. No disk cache is used.
std::vector<double> generate_vocal_timbre_matrix(const TimbreCurves& curves);

// Returns only the populated prefix of each row. Higher bands are zero.
ins::Array generate_vocal_timbre_array(const TimbreCurves& curves,
                                       const ins::Place& place,
                                       ComputeDtype dtype = ComputeDtype::F64);

struct VocalTimbreBandColumn {
  int band = 0;
  std::vector<double> values;
};

// Generates only the requested band columns, preserving the original random
// stream and all harmonic contributions.
std::vector<VocalTimbreBandColumn> generate_vocal_timbre_band_columns(
    const TimbreCurves& curves,
    const std::vector<int>& bands,
    const ins::Place& place = ins::CPUPlace());

}  // namespace supercharm::engine
