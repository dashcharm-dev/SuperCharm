#include "supercharm/engine/timbre_model.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

#include "insight/insight.h"
#include "insight/ops/periodic_row_dot.h"
#include "supercharm/engine/fricative_timbre_generator.h"
#include "supercharm/engine/timbre_curves.h"
#include "supercharm/engine/vocal_timbre_generator.h"

namespace supercharm::engine {
namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

template <class T>
double interpolate_row_dot(const T* row_lo,
                           const T* row_hi,
                           int64_t cols,
                           double frac,
                           const double* band_weights) {
  double sum = 0.0;
  for (int64_t j = 0; j < cols; ++j) {
    const double lo = static_cast<double>(row_lo[j]);
    const double hi = static_cast<double>(row_hi[j]);
    sum += (lo + (hi - lo) * frac) * band_weights[j];
  }
  return sum;
}

}  // namespace

TimbreModel TimbreModel::from_dense_matrix(std::vector<double> matrix,
                                           int64_t rows,
                                           int64_t cols,
                                           double ref_f0,
                                           const ins::Place& place,
                                           ComputeDtype dtype) {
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
  model.dtype_ = dtype;
  model.info_.rows = rows;
  model.info_.cols = cols;
  model.info_.ref_f0 = ref_f0;
  const ins::Shape shape({rows, cols});
  if (dtype == ComputeDtype::F32) {
    std::vector<float> values(matrix.size());
    std::transform(
        matrix.begin(), matrix.end(), values.begin(), [](double value) {
          return static_cast<float>(value);
        });
    model.dense_matrix_ = ins::to_array(values, shape, ins::DType::F32, place);
  } else {
    model.dense_matrix_ = ins::to_array(matrix, shape, ins::DType::F64, place);
  }
  return model;
}

TimbreModel TimbreModel::from_timbre_curves(const TimbreCurves& curves,
                                            const ins::Place& place,
                                            ComputeDtype dtype) {
  TimbreModel model;
  model.place_ = place;
  model.dtype_ = dtype;
  model.info_ = {kVocalTimbreRows, kVocalTimbreBands, kVocalTimbreReferenceF0};
  model.dense_matrix_ = generate_vocal_timbre_array(curves, place, dtype);
  return model;
}

TimbreModel TimbreModel::from_fricative_source(const std::string& source_path,
                                               const ins::Place& place,
                                               ComputeDtype dtype) {
  const FricativeSourceData source = load_fricative_source(source_path);
  return from_dense_matrix(generate_fricative_timbre_matrix(source),
                           source.rows,
                           kFricativeTimbreBands,
                           80.0,
                           place,
                           dtype);
}

double TimbreModel::sample_normalized_row(double row_f,
                                          const double* band_weights) const {
  const int64_t rows = info_.rows;
  const int64_t cols = static_cast<int64_t>(stored_bands());
  const double rows_d = static_cast<double>(rows);
  if (place_.is_cpu()) {
    if (!std::isfinite(row_f) || cols <= 0) return 0.0;
    if (row_f < 0.0 || row_f >= rows_d) {
      row_f = std::fmod(row_f, rows_d);
      if (row_f < 0.0) row_f += rows_d;
      if (row_f >= rows_d) row_f = 0;
    }
    const int64_t lo = static_cast<int64_t>(std::floor(row_f));
    const int64_t hi = lo + 1 == rows ? 0 : lo + 1;
    const double frac = row_f - static_cast<double>(lo);
    const size_t offset_lo =
        static_cast<size_t>(lo) * static_cast<size_t>(cols);
    const size_t offset_hi =
        static_cast<size_t>(hi) * static_cast<size_t>(cols);
    if (dtype_ == ComputeDtype::F32) {
      return interpolate_row_dot(dense_matrix_.data<float>() + offset_lo,
                                 dense_matrix_.data<float>() + offset_hi,
                                 cols,
                                 frac,
                                 band_weights);
    }
    return interpolate_row_dot(dense_matrix_.data<double>() + offset_lo,
                               dense_matrix_.data<double>() + offset_hi,
                               cols,
                               frac,
                               band_weights);
  }
  ins::RowDotBatch<double> batch(stored_bands());
  batch.append(row_f, 0, band_weights, stored_bands());
  return sample_batch(batch)[0];
}

double TimbreModel::sample_at_phase(double phase,
                                    const double* band_weights,
                                    double row_mult) const {
  const double row_scale = rows_per_cycle();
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
  const size_t width = stored_bands();
  if (width != cols || dtype_ == ComputeDtype::F32) {
    ins::RowDotBatch<double> batch(width);
    batch.reserve(n, n * width);
    for (size_t i = 0; i < n; ++i) {
      batch.append(row_positions[i], 0, band_weights.data() + i * cols, width);
    }
    return sample_batch(batch);
  }
  thread_local ins::PeriodicRowDot<double> sample;
  return sample(dense_matrix_, row_positions, band_weights);
}

std::vector<double> TimbreModel::sample_batch(
    const ins::RowDotBatch<double>& batch) const {
  if (dtype_ == ComputeDtype::F64) {
    thread_local ins::PeriodicRowDot<double> sample;
    return sample(dense_matrix_, batch);
  }
  thread_local ins::PeriodicRowDot<float> sample_f32;
  // The pinned Insight7 accepts a batch with the same dtype as the model.
  ins::RowDotBatch<float> converted(stored_bands());
  converted.reserve(batch.size(), batch.weight_count());
  const auto& source = batch.weights();
  std::vector<float> weights(source.size());
  std::transform(
      source.begin(), source.end(), weights.begin(), [](double value) {
        return static_cast<float>(value);
      });
  const InsightRowInterval* previous = nullptr;
  for (const auto& row : batch.intervals()) {
    if (previous && previous->offset == row.offset &&
        previous->first == row.first && previous->count == row.count) {
      converted.repeat(row.position);
    } else {
      const float* data = row.count ? weights.data() + row.offset : nullptr;
      converted.append(row.position, row.first, data, row.count);
    }
    previous = &row;
  }
  const auto values = sample_f32(dense_matrix_, converted);
  return std::vector<double>(values.begin(), values.end());
}

std::vector<double> TimbreModel::sample_at_phases(
    const std::vector<double>& phases,
    const std::vector<double>& band_weights,
    double row_mult) const {
  const double row_scale = rows_per_cycle();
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
  return sample_normalized_rows(row_positions, band_weights);
}

}  // namespace supercharm::engine
