#include "supercharm/engine/acceleration_matrix.h"

#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "supercharm/engine/assets.h"
#include "supercharm/engine/json.h"

namespace supercharm::engine {

AccelerationMatrix AccelerationMatrix::loadVocal(const std::string& path,
                                                 int64_t rows,
                                                 int64_t cols,
                                                 int64_t block_width,
                                                 double ref_f0) {
  if (rows <= 0 || cols <= 0 || block_width <= 0 || cols % block_width != 0) {
    throw std::invalid_argument(
        "invalid vocal acceleration matrix dimensions: rows=" +
        std::to_string(rows) + ", cols=" + std::to_string(cols) +
        ", block_width=" + std::to_string(block_width) +
        "; block_width must be positive and divide cols");
  }
  if (!(ref_f0 > 0.0)) {
    throw std::invalid_argument(
        "invalid vocal acceleration reference fundamental frequency: " +
        std::to_string(ref_f0) + "; expected a positive value");
  }
  const size_t expected = static_cast<size_t>(rows) * static_cast<size_t>(cols);
  auto data = loadF64File(path, true, expected);
  if (!data.has_value()) {
    throw std::runtime_error("unable to load vocal acceleration matrix \"" +
                             path + "\": expected " + std::to_string(expected) +
                             " float64 values with an 8-byte header");
  }
  AccelerationMatrix matrix;
  matrix.info_.rows = rows;
  matrix.info_.cols = cols;
  matrix.info_.block_width = block_width;
  matrix.info_.ref_f0 = ref_f0;
  matrix.info_.vocal = true;
  matrix.data_ = std::move(*data);
  return matrix;
}

AccelerationMatrix AccelerationMatrix::loadFricative(const std::string& path,
                                                     int64_t rows,
                                                     int64_t cols) {
  if (rows <= 0 || cols <= 0) {
    throw std::invalid_argument(
        "invalid clear-fricative acceleration matrix dimensions: rows=" +
        std::to_string(rows) + ", cols=" + std::to_string(cols));
  }
  const size_t expected = static_cast<size_t>(rows) * static_cast<size_t>(cols);
  auto data = loadF64File(path, false, expected);
  if (!data.has_value()) {
    throw std::runtime_error(
        "unable to load clear-fricative acceleration matrix \"" + path +
        "\": expected " + std::to_string(expected) +
        " float64 values without a header");
  }
  AccelerationMatrix matrix;
  matrix.info_.rows = rows;
  matrix.info_.cols = cols;
  matrix.info_.block_width = cols;
  matrix.info_.vocal = false;
  matrix.data_ = std::move(*data);
  return matrix;
}

std::vector<double> AccelerationMatrix::sample_at_rows(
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
  const double row_count = static_cast<double>(info_.rows);
  const size_t rows = static_cast<size_t>(info_.rows);
  std::vector<double> result(n, 0.0);
  if (info_.vocal) {
    const size_t block_width = static_cast<size_t>(info_.block_width);
    const size_t block_count = cols / block_width;
    for (size_t s = 0; s < n; ++s) {
      double pos = std::fmod(row_positions[s], row_count);
      if (pos < 0.0) {
        pos += row_count;
      }
      const size_t lo = static_cast<size_t>(std::floor(pos));
      const double frac = pos - std::floor(pos);
      const size_t hi = lo == rows - 1 ? 0 : lo + 1;
      const double* weights = band_weights.data() + s * cols;
      double acc = 0.0;
      for (size_t bk = 0; bk < block_count; ++bk) {
        const size_t offset_lo = (bk * rows + lo) * block_width;
        const size_t offset_hi = (bk * rows + hi) * block_width;
        const size_t band_offset = bk * block_width;
        for (size_t k = 0; k < block_width; ++k) {
          const double w = weights[band_offset + k];
          if (w == 0.0) {
            continue;
          }
          const double v0 = data_[offset_lo + k];
          acc += (v0 + (data_[offset_hi + k] - v0) * frac) * w;
        }
      }
      result[s] = acc;
    }
  } else {
    for (size_t s = 0; s < n; ++s) {
      double pos = std::fmod(row_positions[s], row_count);
      if (pos < 0.0) {
        pos += row_count;
      }
      const size_t lo = static_cast<size_t>(std::floor(pos));
      const double frac = pos - std::floor(pos);
      const size_t hi = lo == rows - 1 ? 0 : lo + 1;
      const double* weights = band_weights.data() + s * cols;
      const double* row_lo = data_.data() + lo * cols;
      const double* row_hi = data_.data() + hi * cols;
      double acc = 0.0;
      for (size_t b = 0; b < cols; ++b) {
        const double w = weights[b];
        if (w == 0.0) {
          continue;
        }
        const double v0 = row_lo[b];
        acc += w * (v0 + (row_hi[b] - v0) * frac);
      }
      result[s] = acc;
    }
  }
  return result;
}

namespace {

struct VoicebankMatrixDimensions {
  int64_t vocal_rows = 64000;
  int64_t vocal_cols = 1000;
  int64_t vocal_block_width = 250;
  double vocal_ref_f0 = 80.0;
  int64_t fricative_rows = 11772;
  int64_t fricative_cols = 1000;
};

bool read_dimension(const Jv& root,
                    const char* key,
                    double* value,
                    std::string* error) {
  const Jv* field = root.get(key);
  if (field == nullptr) {
    return true;
  }
  if (field->t != Jv::NUM || !(field->n > 0.0) ||
      std::floor(field->n) != field->n) {
    *error = std::string("voicebank.json field \"") + key +
             "\" must be a positive integer";
    return false;
  }
  *value = field->n;
  return true;
}

bool read_voicebank_dimensions(const std::string& voicebank_dir,
                               VoicebankMatrixDimensions* dims,
                               std::string* error) {
  const std::string path = voicebank_dir + "/voicebank.json";
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return true;
  }
  std::ostringstream buffer;
  buffer << stream.rdbuf();
  bool parsed = false;
  const Jv root = JParser::parse(buffer.str(), parsed);
  if (!parsed || root.t != Jv::OBJ) {
    *error = "unable to parse \"" + path + "\" as a JSON object";
    return false;
  }
  double vocal_rows = 64000.0;
  double vocal_cols = 1000.0;
  double vocal_block_width = 250.0;
  double vocal_ref_f0 = 80.0;
  double fricative_rows = 11772.0;
  double fricative_cols = 1000.0;
  if (!read_dimension(root, "vocalAccelerationRowCount", &vocal_rows, error) ||
      !read_dimension(root, "vocalAccelerationBandCount", &vocal_cols, error) ||
      !read_dimension(
          root, "vocalAccelerationBlockWidth", &vocal_block_width, error) ||
      !read_dimension(root,
                      "vocalAccelerationReferenceFundamentalHz",
                      &vocal_ref_f0,
                      error) ||
      !read_dimension(
          root, "clearFricativeAccelerationRowCount", &fricative_rows, error) ||
      !read_dimension(root,
                      "clearFricativeAccelerationBandCount",
                      &fricative_cols,
                      error)) {
    *error = path + ": " + *error;
    return false;
  }
  dims->vocal_rows = static_cast<int64_t>(vocal_rows);
  dims->vocal_cols = static_cast<int64_t>(vocal_cols);
  dims->vocal_block_width = static_cast<int64_t>(vocal_block_width);
  dims->vocal_ref_f0 = vocal_ref_f0;
  dims->fricative_rows = static_cast<int64_t>(fricative_rows);
  dims->fricative_cols = static_cast<int64_t>(fricative_cols);
  return true;
}

}  // namespace

AccelerationMatrixLoadResult load_voicebank_acceleration_matrices(
    const std::string& voicebank_dir,
    const std::string& vocal_path,
    const std::string& fricative_path) {
  AccelerationMatrixLoadResult result;
  VoicebankMatrixDimensions dims;
  if (!read_voicebank_dimensions(voicebank_dir, &dims, &result.error)) {
    return result;
  }
  try {
    result.vocal = AccelerationMatrix::loadVocal(vocal_path,
                                                 dims.vocal_rows,
                                                 dims.vocal_cols,
                                                 dims.vocal_block_width,
                                                 dims.vocal_ref_f0);
    result.fricative = AccelerationMatrix::loadFricative(
        fricative_path, dims.fricative_rows, dims.fricative_cols);
  } catch (const std::exception& exception) {
    result.vocal.reset();
    result.fricative.reset();
    result.error = exception.what();
  }
  return result;
}

}  // namespace supercharm::engine
