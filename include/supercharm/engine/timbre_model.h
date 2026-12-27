#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "insight/core/array.h"
#include "insight/core/place.h"
#include "insight/ops/periodic_row_dot.h"
#include "supercharm/engine/compute_dtype.h"

namespace supercharm::engine {

struct RecordedTimbre;
struct TimbreCurves;

struct TimbreModelInfo {
  int64_t rows = 0;
  int64_t cols = 0;
  double ref_f0 = 80.0;
};

// Dense in-memory timbre response model. Vocal responses are generated from
// the request's timbre curves; fricative responses are generated from the
// voicebank's clear-fricative source asset. The matrix lives only for the
// lifetime of this object.
class TimbreModel {
 public:
  static TimbreModel from_recording(const RecordedTimbre& source,
                                    const ins::Place& place = ins::CPUPlace());
  double rows_per_cycle() const {
    return phase_rows_ > 0 ? phase_rows_
                           : static_cast<double>(info_.rows) / info_.ref_f0;
  }
  static TimbreModel from_timbre_curves(
      const TimbreCurves& curves,
      const ins::Place& place = ins::CPUPlace(),
      ComputeDtype dtype = ComputeDtype::F64);

  static TimbreModel from_fricative_source(
      const std::string& source_path,
      const ins::Place& place = ins::CPUPlace(),
      ComputeDtype dtype = ComputeDtype::F64);

  const TimbreModelInfo& info() const { return info_; }
  // Columns after this prefix are implicitly zero in the logical matrix.
  size_t stored_bands() const {
    return static_cast<size_t>(dense_matrix_.shape().dim(1));
  }
  const ins::Place& place() const { return place_; }
  ComputeDtype compute_dtype() const { return dtype_; }

  double sample_at_phase(double phase,
                         const double* band_weights,
                         double row_mult = 1.0) const;

  std::vector<double> sample_at_phases(const std::vector<double>& phases,
                                       const std::vector<double>& band_weights,
                                       double row_mult = 1.0) const;

  double sample_at_row(double row_position, const double* band_weights) const;

  std::vector<double> sample_at_rows(
      const std::vector<double>& row_positions,
      const std::vector<double>& band_weights) const;

  std::vector<double> sample_batch(const ins::RowDotBatch<double>& batch) const;

 private:
  static TimbreModel from_dense_matrix(std::vector<double> matrix,
                                       int64_t rows,
                                       int64_t cols,
                                       double ref_f0,
                                       const ins::Place& place,
                                       ComputeDtype dtype);

  double sample_normalized_row(double row_f, const double* band_weights) const;

  std::vector<double> sample_normalized_rows(
      const std::vector<double>& row_positions,
      const std::vector<double>& band_weights) const;

  double phase_rows_ = 0;
  TimbreModelInfo info_;
  ins::Array dense_matrix_;
  ins::Place place_;
  ComputeDtype dtype_ = ComputeDtype::F64;
};

}  // namespace supercharm::engine
