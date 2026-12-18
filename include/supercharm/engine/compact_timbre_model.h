#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "insight/core/array.h"
#include "insight/core/place.h"

namespace supercharm::engine {

struct CompactTimbreModelInfo {
  int64_t rows = 0;
  int64_t cols = 0;
  int64_t block_width = 0;
  int64_t segments = 0;
  int64_t segment_length = 0;
  int64_t active_bands = 0;
  double ref_f0 = 0.0;
  double rms_rel = 0.0;
  double max_band_rel = 0.0;
};

class CompactTimbreModel {
 public:
  static CompactTimbreModel load(const std::string& path,
                                 const ins::Place& place = ins::CPUPlace());

  const CompactTimbreModelInfo& info() const { return info_; }
  const std::vector<int32_t>& active_bands() const { return active_bands_; }
  const std::vector<int64_t>& cycles() const { return cycles_; }
  const ins::Place& place() const { return place_; }

  double sample_at_phase(double phase,
                         const double* band_weights,
                         double row_mult = 1.0) const;

  std::vector<double> sample_at_phases(const std::vector<double>& phases,
                                       const std::vector<double>& band_weights,
                                       double row_mult = 1.0) const;

 private:
  CompactTimbreModelInfo info_;
  std::vector<int32_t> active_bands_;
  std::vector<int64_t> cycles_;
  std::vector<double> c1_;
  std::vector<double> c2_;
  std::vector<int64_t> active_bands_i64_;
  ins::Array cycles_dev_;
  ins::Array c1_dev_;
  ins::Array c2_dev_;
  ins::Place place_;
};

}  // namespace supercharm::engine
