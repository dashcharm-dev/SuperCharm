#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace supercharm::engine {

struct AccelerationMatrixInfo {
  int64_t rows = 0;
  int64_t cols = 0;
  int64_t block_width = 0;
  double ref_f0 = 0.0;
  bool vocal = false;
};

// Faithful evaluation of the original Dashichang acceleration-matrix files.
// Vocal matrices are stored block-major after the 8-byte header
// ((block * rows + row) * block_width + k); clear-fricative matrices are
// headerless row-major (row * cols + band).
class AccelerationMatrix {
 public:
  static AccelerationMatrix loadVocal(const std::string& path,
                                      int64_t rows,
                                      int64_t cols,
                                      int64_t block_width,
                                      double ref_f0);
  static AccelerationMatrix loadFricative(const std::string& path,
                                          int64_t rows,
                                          int64_t cols);

  const AccelerationMatrixInfo& info() const { return info_; }

  std::vector<double> sample_at_rows(
      const std::vector<double>& row_positions,
      const std::vector<double>& band_weights) const;

 private:
  AccelerationMatrixInfo info_;
  std::vector<double> data_;
};

struct AccelerationMatrixLoadResult {
  std::optional<AccelerationMatrix> vocal;
  std::optional<AccelerationMatrix> fricative;
  std::string error;
};

// Loads the original voicebank acceleration-matrix files using the dimensions
// recorded in <voicebank_dir>/voicebank.json (dsc-voicebank-1). When
// voicebank.json is absent, the standard Dashichang dimensions are assumed.
AccelerationMatrixLoadResult load_voicebank_acceleration_matrices(
    const std::string& voicebank_dir,
    const std::string& vocal_path,
    const std::string& fricative_path);

}  // namespace supercharm::engine
