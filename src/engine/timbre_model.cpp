#include "supercharm/engine/timbre_model.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <utility>

#include "insight/insight.h"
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
  const std::vector<double> weights(
      band_weights, band_weights + static_cast<size_t>(info_.cols));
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
  const int64_t ni = static_cast<int64_t>(n);
  const int64_t cols64 = static_cast<int64_t>(cols);
  const auto f64_scalar = [&](double value) {
    return ins::full(ins::Shape({1}), value, ins::DType::F64, place_);
  };
  ins::Array row_f =
      ins::to_array(row_positions, ins::Shape({ni}), ins::DType::F64, place_);
  const ins::Array weights = ins::to_array(
      band_weights, ins::Shape({ni, cols64}), ins::DType::F64, place_);
  const ins::Array row_count_v = f64_scalar(static_cast<double>(info_.rows));
  row_f = row_f - ins::floor(row_f / row_count_v) * row_count_v;
  const ins::Array lo = ins::floor(row_f);
  const ins::Array frac = row_f - lo;
  ins::Array hi = lo + f64_scalar(1.0);
  hi = hi - ins::floor(hi / row_count_v) * row_count_v;
  const ins::Array zero_idx_col =
      ins::zeros(ins::Shape({1, cols64}), ins::DType::I64, place_);
  const ins::Array idx_lo =
      ins::reshape(ins::cast(lo, ins::DType::I64), ins::Shape({ni, 1})) +
      zero_idx_col;
  const ins::Array idx_hi =
      ins::reshape(ins::cast(hi, ins::DType::I64), ins::Shape({ni, 1})) +
      zero_idx_col;
  const ins::Array v_lo = ins::gather(dense_matrix_, 0, idx_lo);
  const ins::Array v_hi = ins::gather(dense_matrix_, 0, idx_hi);
  const ins::Array pred =
      v_lo + (v_hi - v_lo) * ins::reshape(frac, ins::Shape({ni, 1}));
  const ins::Array result = ins::sum(pred * weights, 1).to(ins::CPUPlace());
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
