#include "supercharm/ops/timbre_ops.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

#include "insight/insight.h"

#include "cpu/timbre_ops_cpu.h"

namespace supercharm::ops {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr int kShapeNormSteps = 262144;

ins::Array scalar_array(double value, const ins::Place& place) {
  return ins::full(ins::Shape({1}), value, ins::DType::F64, place);
}

// Insight7 expression of FUN_0041d550's shape function. `shape` is scalar and
// selects one branch at the host boundary.
ins::Array shape_function_array(double shape,
                                const ins::Array& x,
                                double norm,
                                double scale,
                                const ins::Place& place) {
  ins::Array r = ins::abs(x) / (norm * scale);
  const ins::Array finite_valid = r < 1.0;
  const ins::Array nan_mask = ins::isnan(r);
  const ins::Array keep = ins::logical_or(finite_valid, nan_mask);
  r = r * kPi;
  ins::Array result;
  if (shape < -0.5) {
    const double exponent = -1.0 - 4.0 * shape;
    result = ins::pow(ins::sin(r), scalar_array(exponent, place));
  } else if (shape < 0.0) {
    const double a = 2.0 * shape + 1.0;
    result = ins::sin(r) * (1.0 - a) + a;
  } else if (shape < 0.5) {
    result = ins::cos(r * 0.5) * (2.0 * shape) + (1.0 - 2.0 * shape);
  } else {
    const double exponent = 4.0 * shape - 1.0;
    result = ins::pow(ins::cos(r * 0.5), scalar_array(exponent, place));
  }
  return ins::where(keep, result, ins::zeros_like(result));
}

std::vector<double> copy_to_host(const ins::Array& array) {
  const ins::Array host = array.to(ins::CPUPlace());
  const double* data = host.data<double>();
  return std::vector<double>(data, data + host.numel());
}

}  // namespace

ShapeSampler::ShapeSampler(const ins::Place& place) : place_(place) {}

void ShapeSampler::setup(const ShapeSamplerSpec& spec) {
  spec_ = spec;
  norm_ = 1.0;
  double sum = 1.0;
  if (spec.shape != 0.0) {
    if (place_.is_cpu()) {
      sum = timbre_ops_cpu::shape_integral_sum(spec.shape, kShapeNormSteps);
    } else {
      const double step = 1.0 / static_cast<double>(kShapeNormSteps);
      const ins::Array index = ins::arange(0.0,
                                           static_cast<double>(kShapeNormSteps),
                                           1.0,
                                           ins::DType::F64,
                                           place_);
      const ins::Array x = (index + 0.5) * step;
      const ins::Array values =
          shape_function_array(spec.shape, x, 1.0, 1.0, place_);
      const ins::Array total = ins::sum(values);
      sum = total.to(ins::CPUPlace()).data<double>()[0] * step;
    }
  }
  norm_ = 1.0 / sum;
  if (norm_ * spec_.scale > spec_.max_value) {
    norm_ = spec_.max_value / spec_.scale;
  }
}

std::vector<double> ShapeSampler::sample_sequence(int count,
                                                  uint32_t* rng_state) const {
  return timbre_ops_cpu::sample_shape_sequence(
      spec_.shape, norm_, spec_.scale, spec_.sign_flag, count, rng_state);
}

void fill_sentinel_circular(std::vector<double>& values) {
  timbre_ops_cpu::fill_sentinel_circular(values.data(), values.size());
}

std::vector<double> center_sequence(const std::vector<double>& values,
                                    const ins::Place& place) {
  const int64_t count = static_cast<int64_t>(values.size());
  if (count == 0) {
    return {};
  }
  const ins::Array array =
      ins::to_array(values, ins::Shape({count}), ins::DType::F64, place);
  const double mean = ins::mean(array).to(ins::CPUPlace()).data<double>()[0];
  return copy_to_host(array - mean);
}

std::vector<double> synthesize_harmonic_waveform(
    const std::vector<double>& amplitude,
    const std::vector<double>& frequency,
    double frequency_step,
    const ins::Place& place) {
  const int64_t count = static_cast<int64_t>(amplitude.size());
  if (static_cast<int64_t>(frequency.size()) != count) {
    throw std::invalid_argument(
        "synthesize_harmonic_waveform: amplitude and frequency sizes differ");
  }
  if (count == 0) {
    return {};
  }
  const ins::Array amp =
      ins::to_array(amplitude, ins::Shape({count}), ins::DType::F64, place);
  const ins::Array freq =
      ins::to_array(frequency, ins::Shape({count}), ins::DType::F64, place);
  const ins::Array increments = (freq + 1.0) * frequency_step;
  const ins::Array inclusive = ins::cumsum(increments, 0);
  ins::Array phase;
  if (count == 1) {
    phase = ins::zeros(ins::Shape({1}), ins::DType::F64, place);
  } else {
    phase = ins::concat({ins::zeros(ins::Shape({1}), ins::DType::F64, place),
                         inclusive.slice(0, 0, count - 1)},
                        0);
  }
  return copy_to_host(ins::sin(phase) * amp);
}

HarmonicSpectrumTables make_harmonic_spectrum_tables(int n,
                                                     int half_window,
                                                     int start_bin,
                                                     int end_bin,
                                                     const ins::Place& place) {
  HarmonicSpectrumTables tables;
  if (n <= 0 || half_window <= 0 || end_bin < start_bin) {
    throw std::invalid_argument(
        "make_harmonic_spectrum_tables: invalid spectrum dimensions");
  }
  const int bin_count = end_bin - start_bin + 1;
  const size_t bin_elems =
      static_cast<size_t>(bin_count) * static_cast<size_t>(n);
  tables.hann.resize(static_cast<size_t>(n));
  tables.cos_table.resize(bin_elems);
  tables.sin_table.resize(bin_elems);
  if (place.is_cpu()) {
    timbre_ops_cpu::make_spectrum_tables(n,
                                         half_window,
                                         start_bin,
                                         end_bin,
                                         tables.hann.data(),
                                         tables.cos_table.data(),
                                         tables.sin_table.data());
    return tables;
  }

  const int64_t n64 = static_cast<int64_t>(n);
  const ins::Array k =
      ins::arange(0.0, static_cast<double>(n), 1.0, ins::DType::F64, place);
  const ins::Array dist = ins::abs(k - static_cast<double>(half_window - 1));
  const ins::Array hann =
      (ins::cos((kPi * dist) / static_cast<double>(half_window)) + 1.0) * 0.5;
  const ins::Array k_row = ins::reshape(k, ins::Shape({1, n64}));
  const ins::Array bins = ins::arange(static_cast<double>(start_bin),
                                      static_cast<double>(end_bin + 1),
                                      1.0,
                                      ins::DType::F64,
                                      place);
  const ins::Array bin_col =
      ins::reshape(bins, ins::Shape({static_cast<int64_t>(bin_count), 1}));
  const ins::Array angles =
      ((k_row / static_cast<double>(n)) * kTwoPi) * bin_col;
  tables.hann = copy_to_host(hann);
  tables.cos_table = copy_to_host(ins::cos(angles));
  tables.sin_table = copy_to_host(ins::sin(angles));
  return tables;
}

void accumulate_harmonic_bands(const std::vector<double>& wave,
                               const HarmonicSpectrumTables& tables,
                               const HarmonicSpectrumSpec& spec,
                               const std::vector<int>& selected_bands,
                               double* band_matrix) {
  timbre_ops_cpu::accumulate_harmonic_bands(
      wave.data(),
      tables.hann.data(),
      tables.cos_table.data(),
      tables.sin_table.data(),
      spec.n,
      spec.half_window,
      spec.a4,
      spec.start_bin,
      spec.end_bin,
      spec.rows,
      selected_bands.empty() ? nullptr : selected_bands.data(),
      static_cast<int>(selected_bands.size()),
      band_matrix);
}

std::vector<double> transpose_band_matrix(const double* band_matrix,
                                          int used_bands,
                                          int rows,
                                          int bands,
                                          const ins::Place& place) {
  if (used_bands <= 0 || rows <= 0 || bands < used_bands) {
    throw std::invalid_argument("transpose_band_matrix: invalid dimensions");
  }
  if (place.is_cpu()) {
    std::vector<double> row_major(
        static_cast<size_t>(rows) * static_cast<size_t>(bands), 0.0);
    timbre_ops_cpu::transpose_band_matrix(
        band_matrix, used_bands, rows, bands, row_major.data());
    return row_major;
  }
  const ins::Shape band_shape(
      {static_cast<int64_t>(used_bands), static_cast<int64_t>(rows)});
  const ins::Array band =
      ins::to_array(band_matrix, band_shape, ins::DType::F64, place);
  ins::Array row_major = ins::transpose(band).contiguous();
  if (used_bands < bands) {
    const ins::Array padding =
        ins::zeros(ins::Shape({static_cast<int64_t>(rows),
                               static_cast<int64_t>(bands - used_bands)}),
                   ins::DType::F64,
                   place);
    row_major = ins::concat({row_major, padding}, 1);
  }
  return copy_to_host(row_major);
}

std::vector<double> spectral_envelope(const std::vector<double>& x,
                                      const std::vector<double>& y,
                                      const std::vector<double>& frequencies) {
  if (x.size() != y.size() || x.size() < 2)
    throw std::invalid_argument(
        "spectral_envelope: expected matching control arrays with at least two "
        "points");
  return timbre_ops_cpu::evaluate_natural_cubic_spline(
      x.data(),
      y.data(),
      static_cast<int>(x.size()),
      frequencies.data(),
      static_cast<int>(frequencies.size()));
}

std::vector<double> normalize_fricative_amplitudes(
    const std::vector<double>& bin_frequencies,
    const std::vector<double>& raw_amplitudes,
    const std::vector<double>& control_frequencies,
    const std::vector<double>& control_amplitudes,
    const ins::Place& place) {
  if (bin_frequencies.size() != raw_amplitudes.size()) {
    throw std::invalid_argument(
        "normalize_fricative_amplitudes: bin_frequencies=" +
        std::to_string(bin_frequencies.size()) + ", raw_amplitudes=" +
        std::to_string(raw_amplitudes.size()) + "; expected equal lengths");
  }
  if (control_frequencies.size() != control_amplitudes.size() ||
      control_frequencies.size() < 2) {
    throw std::invalid_argument(
        "normalize_fricative_amplitudes: envelope control points have " +
        std::to_string(control_frequencies.size()) + " frequencies and " +
        std::to_string(control_amplitudes.size()) +
        " amplitudes; expected equal lengths of at least 2");
  }
  if (bin_frequencies.empty()) {
    return {};
  }
  const std::vector<double> envelope =
      timbre_ops_cpu::evaluate_natural_cubic_spline(
          control_frequencies.data(),
          control_amplitudes.data(),
          static_cast<int>(control_frequencies.size()),
          bin_frequencies.data(),
          static_cast<int>(bin_frequencies.size()));
  for (size_t i = 0; i < envelope.size(); ++i) {
    if (!std::isfinite(envelope[i]) || !(envelope[i] > 0.0)) {
      throw std::invalid_argument(
          "cannot normalize clear-fricative amplitudes: envelope at DFT bin " +
          std::to_string(i + 1) + " (" + std::to_string(bin_frequencies[i]) +
          " Hz) is " + std::to_string(envelope[i]) +
          "; expected a positive finite value");
    }
  }
  const int64_t count = static_cast<int64_t>(bin_frequencies.size());
  const ins::Array raw = ins::to_array(
      raw_amplitudes, ins::Shape({count}), ins::DType::F64, place);
  const ins::Array env =
      ins::to_array(envelope, ins::Shape({count}), ins::DType::F64, place);
  return copy_to_host(raw / env);
}

void accumulate_fricative_bands(
    const std::vector<double>& phases,
    const std::vector<double>& normalized_amplitudes,
    const std::vector<int32_t>& bands,
    int rows,
    int cols,
    double* band_matrix) {
  if (phases.size() != normalized_amplitudes.size() ||
      phases.size() != bands.size()) {
    throw std::invalid_argument(
        "accumulate_fricative_bands: phases=" + std::to_string(phases.size()) +
        ", normalized_amplitudes=" +
        std::to_string(normalized_amplitudes.size()) +
        ", bands=" + std::to_string(bands.size()) + "; expected equal lengths");
  }
  if (rows <= 0 || cols <= 0) {
    throw std::invalid_argument(
        "accumulate_fricative_bands: invalid matrix dimensions rows=" +
        std::to_string(rows) + ", cols=" + std::to_string(cols));
  }
  if (phases.empty()) {
    return;
  }
  timbre_ops_cpu::accumulate_fricative_bands(phases.data(),
                                             normalized_amplitudes.data(),
                                             bands.data(),
                                             static_cast<int>(phases.size()),
                                             rows,
                                             cols,
                                             band_matrix);
}

}  // namespace supercharm::ops
