#include "supercharm/engine/timbre_model.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <utility>

#include "insight/insight.h"
#include "insight/ops/indexing.h"
#include "supercharm/engine/fricative_timbre_generator.h"
#include "supercharm/engine/timbre_curves.h"
#include "supercharm/engine/vocal_timbre_generator.h"

namespace supercharm::engine {
namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

}  // namespace

TimbreModel TimbreModel::from_dense_matrix(std::vector<double> matrix,
                                           int64_t rows,
                                           int64_t cols,
                                           double ref_f0,
                                           const ins::Place& place) {
  if (rows <= 0 || cols <= 0) {
    throw std::invalid_argument(
        "invalid timbre model dimensions: rows=" + std::to_string(rows) +
        ", cols=" + std::to_string(cols) +
        "; expected both dimensions to be positive");
  }
  const size_t expected = static_cast<size_t>(rows) * static_cast<size_t>(cols);
  if (matrix.size() != expected) {
    throw std::invalid_argument(
        "invalid timbre model data size: got " + std::to_string(matrix.size()) +
        " values for rows=" + std::to_string(rows) +
        ", cols=" + std::to_string(cols) + "; expected " +
        std::to_string(expected) + " values");
  }
  TimbreModel model;
  model.place_ = place;
  model.info_.rows = rows;
  model.info_.cols = cols;
  model.info_.ref_f0 = ref_f0;
  const ins::Shape shape({rows, cols});
  if (place.is_cpu()) {
    model.dense_matrix_ = ins::Array(shape, ins::DType::F64, place);
    std::memcpy(model.dense_matrix_.data<double>(),
                matrix.data(),
                matrix.size() * sizeof(double));
  } else {
    model.dense_matrix_ = ins::to_array(matrix, shape, ins::DType::F64, place);
  }
  return model;
}

TimbreModel TimbreModel::from_timbre_curves(const TimbreCurves& curves,
                                            const ins::Place& place) {
  return from_dense_matrix(generate_vocal_timbre_matrix(curves),
                           kVocalTimbreRows,
                           kVocalTimbreBands,
                           kVocalTimbreReferenceF0,
                           place);
}

TimbreModel TimbreModel::from_fricative_source(const std::string& source_path,
                                               const ins::Place& place) {
  const FricativeSourceData source = load_fricative_source(source_path);
  return from_dense_matrix(generate_fricative_timbre_matrix(source),
                           source.rows,
                           kFricativeTimbreBands,
                           80.0,
                           place);
}

double TimbreModel::sample_normalized_row(double row_f,
                                          const double* band_weights) const {
  const int64_t rows = info_.rows;
  const int64_t cols = info_.cols;
  const double rows_d = static_cast<double>(rows);
  if (place_.is_cpu()) {
    if (std::isnan(row_f) || cols <= 0) return 0.0;
    if (row_f < 0.0 || row_f >= rows_d) {
      row_f = std::fmod(row_f, rows_d);
      if (row_f < 0.0) row_f += rows_d;
    }
    const int64_t lo = static_cast<int64_t>(std::floor(row_f));
    const int64_t hi = lo + 1 == rows ? 0 : lo + 1;
    const double frac = row_f - static_cast<double>(lo);
    const double* row_lo = dense_matrix_.data<double>() +
                           static_cast<size_t>(lo) * static_cast<size_t>(cols);
    const double* row_hi = dense_matrix_.data<double>() +
                           static_cast<size_t>(hi) * static_cast<size_t>(cols);
    double sum = 0.0;
    for (int64_t j = 0; j < cols; ++j) {
      sum += (row_lo[j] + (row_hi[j] - row_lo[j]) * frac) * band_weights[j];
    }
    return sum;
  }
  const std::vector<double> weights(band_weights,
                                    band_weights + static_cast<size_t>(cols));
  const std::vector<double> values = sample_normalized_rows({row_f}, weights);
  return values[0];
}

double TimbreModel::sample_at_phase(double phase,
                                    const double* band_weights,
                                    double row_mult) const {
  const double row_scale = static_cast<double>(info_.rows) / info_.ref_f0;
  const double rm = row_mult != 0.0 ? row_mult : 1.0;
  double row_f = std::fmod((phase / kTwoPi) * row_scale * rm,
                           static_cast<double>(info_.rows));
  if (row_f < 0.0) {
    row_f += static_cast<double>(info_.rows);
  }
  return sample_normalized_row(row_f, band_weights);
}

double TimbreModel::sample_at_row(double row_position,
                                  const double* band_weights) const {
  double row_f = std::fmod(row_position, static_cast<double>(info_.rows));
  if (row_f < 0.0) {
    row_f += static_cast<double>(info_.rows);
  }
  return sample_normalized_row(row_f, band_weights);
}

std::vector<double> TimbreModel::sample_normalized_rows(
    const std::vector<double>& row_positions,
    const std::vector<double>& band_weights) const {
  const size_t n = row_positions.size();
  const size_t cols = static_cast<size_t>(info_.cols);
  if (band_weights.size() != n * cols) {
    throw std::invalid_argument(
        "invalid band_weights: got " + std::to_string(band_weights.size()) +
        " values for " + std::to_string(n) + " sample positions and " +
        std::to_string(cols) + " bands; expected " + std::to_string(n * cols) +
        " values");
  }
  if (n == 0) {
    return {};
  }
  if (place_.is_cpu()) {
    const int64_t rows = info_.rows;
    const double rows_d = static_cast<double>(rows);
    const double* matrix = dense_matrix_.data<double>();
    std::vector<double> result(n, 0.0);
#pragma omp parallel for schedule(static)
    for (int64_t i = 0; i < static_cast<int64_t>(n); ++i) {
      double row_f = row_positions[static_cast<size_t>(i)];
      if (std::isnan(row_f)) {
        result[static_cast<size_t>(i)] = 0.0;
        continue;
      }
      if (row_f < 0.0 || row_f >= rows_d) {
        row_f = std::fmod(row_f, rows_d);
        if (row_f < 0.0) row_f += rows_d;
      }
      const int64_t lo = static_cast<int64_t>(std::floor(row_f));
      const int64_t hi = lo + 1 == rows ? 0 : lo + 1;
      const double frac = row_f - static_cast<double>(lo);
      const double* row_lo = matrix + static_cast<size_t>(lo) * cols;
      const double* row_hi = matrix + static_cast<size_t>(hi) * cols;
      const double* weights_i =
          band_weights.data() + static_cast<size_t>(i) * cols;
      double sum = 0.0;
      for (size_t j = 0; j < cols; ++j) {
        sum += (row_lo[j] + (row_hi[j] - row_lo[j]) * frac) * weights_i[j];
      }
      result[static_cast<size_t>(i)] = sum;
    }
    return result;
  }
  const int64_t ni = static_cast<int64_t>(n);
  const int64_t cols64 = static_cast<int64_t>(cols);
  const int64_t rows = info_.rows;
  const double rows_d = static_cast<double>(rows);
  std::vector<int64_t> lo_index(n, 0);
  std::vector<int64_t> hi_index(n, 0);
  std::vector<double> fractions(n, 0.0);
  for (size_t i = 0; i < n; ++i) {
    double row_f = row_positions[i];
    if (std::isnan(row_f)) row_f = 0.0;
    if (row_f < 0.0 || row_f >= rows_d) {
      row_f = std::fmod(row_f, rows_d);
      if (row_f < 0.0) row_f += rows_d;
    }
    const int64_t lo = static_cast<int64_t>(std::floor(row_f));
    lo_index[i] = lo;
    hi_index[i] = lo + 1 == rows ? 0 : lo + 1;
    fractions[i] = row_f - static_cast<double>(lo);
  }
  const ins::Array lo_arr =
      ins::to_array(lo_index, ins::Shape({ni}), ins::DType::I64, place_);
  const ins::Array hi_arr =
      ins::to_array(hi_index, ins::Shape({ni}), ins::DType::I64, place_);
  const ins::Array frac_arr =
      ins::to_array(fractions, ins::Shape({ni}), ins::DType::F64, place_);
  const ins::Array weights = ins::to_array(
      band_weights, ins::Shape({ni, cols64}), ins::DType::F64, place_);
  const ins::Array result =
      ins::row_lerp_dot(dense_matrix_, lo_arr, hi_arr, frac_arr, weights)
          .to(ins::CPUPlace());
  const double* data = result.data<double>();
  return std::vector<double>(data, data + n);
}

std::vector<double> TimbreModel::sample_at_phases(
    const std::vector<double>& phases,
    const std::vector<double>& band_weights,
    double row_mult) const {
  const double row_scale = static_cast<double>(info_.rows) / info_.ref_f0;
  const double rm = row_mult != 0.0 ? row_mult : 1.0;
  std::vector<double> row_positions(phases.size());
  for (size_t i = 0; i < phases.size(); ++i) {
    double row_f = std::fmod((phases[i] / kTwoPi) * row_scale * rm,
                             static_cast<double>(info_.rows));
    if (row_f < 0.0) {
      row_f += static_cast<double>(info_.rows);
    }
    row_positions[i] = row_f;
  }
  return sample_normalized_rows(row_positions, band_weights);
}

std::vector<double> TimbreModel::sample_at_rows(
    const std::vector<double>& row_positions,
    const std::vector<double>& band_weights) const {
  std::vector<double> normalized(row_positions.size());
  for (size_t i = 0; i < row_positions.size(); ++i) {
    double row_f = std::fmod(row_positions[i], static_cast<double>(info_.rows));
    if (row_f < 0.0) {
      row_f += static_cast<double>(info_.rows);
    }
    normalized[i] = row_f;
  }
  return sample_normalized_rows(normalized, band_weights);
}

}  // namespace supercharm::engine
