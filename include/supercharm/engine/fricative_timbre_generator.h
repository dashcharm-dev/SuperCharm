#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace supercharm::engine {

constexpr int64_t kFricativeTimbreBands = 1000;
constexpr double kFricativeBandWidthHz = 8.0;

struct FricativeSourceData {
  int sample_rate = 0;
  int64_t rows = 0;
  std::vector<double> phases;
  std::vector<double> amplitudes;
  std::vector<double> envelope_frequencies;
  std::vector<double> envelope_amplitudes;
};

// Parses the voicebank's unfiltered clear-fricative source asset.
FricativeSourceData load_fricative_source(const std::string& path);

// Generates the 11772 x 1000 clear-fricative acceleration matrix on the fly
// from the source's spectral pairs and envelope control points. The returned
// vector is row-major: row * kFricativeTimbreBands + band.
std::vector<double> generate_fricative_timbre_matrix(
    const FricativeSourceData& source);

std::vector<double> generate_fricative_timbre_matrix(
    const std::string& source_path);

// Resolves the clear-fricative source path from <voicebank_dir>/voicebank.json
// ("fricativeSource"), falling back to unfiltered-clear-fricative.bin.
std::string resolve_fricative_source_path(const std::string& voicebank_dir);

}  // namespace supercharm::engine
