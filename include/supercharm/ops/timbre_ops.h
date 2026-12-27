#pragma once

#include <cstdint>
#include <vector>

#include "insight/core/place.h"

namespace supercharm::ops {
std::vector<double> spectral_envelope(const std::vector<double>& x,
                                      const std::vector<double>& y,
                                      const std::vector<double>& frequencies);


// Low-level math kernels for the pure-calculation timbre generators.
//
// The engine layer owns the Dashichang algorithm flow (harmonic tables,
// breakpoint counts, source layout, waveform assembly). This layer owns the
// numerical work: vectorized array math is delegated to Insight7;
// sequential/fused kernels stay isolated in src/ops/cpu (and optional CUDA
// kernels in src/ops/cuda).

struct ShapeSamplerSpec {
  double shape = 0.0;
  double scale = 1.0;
  double max_value = 1.0;
  int sign_flag = 0;
};

class ShapeSampler {
 public:
  explicit ShapeSampler(const ins::Place& place = ins::CPUPlace());

  // Computes the normalized shape integral using Insight7 array operations.
  void setup(const ShapeSamplerSpec& spec);

  // Samples `count` values with the MSVC rand stream state (srand(0) -> 0)
  // using a fused CPU rejection-sampling kernel.
  std::vector<double> sample_sequence(int count, uint32_t* rng_state) const;

  double norm() const { return norm_; }

 private:
  ins::Place place_;
  ShapeSamplerSpec spec_;
  double norm_ = 1.0;
};

// Fused CPU kernel: linear circular interpolation over -1.0 sentinel gaps.
void fill_sentinel_circular(std::vector<double>& values);

// Removes the mean from a sequence using Insight7 reductions.
std::vector<double> center_sequence(const std::vector<double>& values,
                                    const ins::Place& place = ins::CPUPlace());

// Builds the harmonic waveform with Insight7 cumsum + sin + multiply.
std::vector<double> synthesize_harmonic_waveform(
    const std::vector<double>& amplitude,
    const std::vector<double>& frequency,
    double frequency_step,
    const ins::Place& place = ins::CPUPlace());

struct HarmonicSpectrumTables {
  std::vector<double> hann;
  std::vector<double> cos_table;
  std::vector<double> sin_table;
};

// Builds the Hann window and per-bin unit-circle tables using Insight7.
HarmonicSpectrumTables make_harmonic_spectrum_tables(
    int n,
    int half_window,
    int start_bin,
    int end_bin,
    const ins::Place& place = ins::CPUPlace());

struct HarmonicSpectrumSpec {
  int n = 0;
  int half_window = 0;
  int a4 = 0;
  int start_bin = 0;
  int end_bin = 0;
  int rows = 0;
};

// Fused CPU kernel: windowed block DFT + sinusoidal reconstruction into
// band-major storage `band_matrix[band * rows + row]`. If selected_bands is
// non-empty, only those bands are accumulated.
void accumulate_harmonic_bands(const std::vector<double>& wave,
                               const HarmonicSpectrumTables& tables,
                               const HarmonicSpectrumSpec& spec,
                               const std::vector<int>& selected_bands,
                               double* band_matrix);

// Insight7 transpose/pad: band-major [used_bands, rows] -> row-major
// [rows, bands] with trailing zero bands.
std::vector<double> transpose_band_matrix(
    const double* band_matrix,
    int used_bands,
    int rows,
    int bands,
    const ins::Place& place = ins::CPUPlace());

// Evaluates the natural cubic spline envelope at each bin frequency and uses
// Insight7 array division to normalize the raw spectral amplitudes.
std::vector<double> normalize_fricative_amplitudes(
    const std::vector<double>& bin_frequencies,
    const std::vector<double>& raw_amplitudes,
    const std::vector<double>& control_frequencies,
    const std::vector<double>& control_amplitudes,
    const ins::Place& place = ins::CPUPlace());

// Fused CPU kernel: accumulates the clear-fricative band-major response matrix
// from spectral pairs (phase, normalized amplitude) and 8 Hz band indices.
void accumulate_fricative_bands(
    const std::vector<double>& phases,
    const std::vector<double>& normalized_amplitudes,
    const std::vector<int32_t>& bands,
    int rows,
    int cols,
    double* band_matrix);

}  // namespace supercharm::ops
