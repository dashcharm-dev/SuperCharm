#include "supercharm/engine/compact_timbre_model.h"

#include "insight/insight.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace supercharm::engine {
namespace {

constexpr char kMagic[8] = {'S', 'C', 'T', 'M', '0', '0', '0', '3'};
constexpr uint32_t kVersion = 3;
constexpr size_t kDTypeFieldSize = 16;
constexpr double kTwoPi = 6.283185307179586476925286766559;

std::string readable_text(const char* data, size_t size) {
  std::string out;
  out.reserve(size);
  for (size_t i = 0; i < size && data[i] != '\0'; ++i) {
    const unsigned char c = static_cast<unsigned char>(data[i]);
    out.push_back((c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?');
  }
  return out;
}

template <typename T>
T read_le(std::ifstream& stream, const std::string& path, const char* field) {
  unsigned char bytes[sizeof(T)];
  stream.read(reinterpret_cast<char*>(bytes), sizeof(T));
  if (!stream) {
    throw std::runtime_error(
        "compact timbre model is truncated while reading " +
        std::string(field) + ": " + path);
  }
  T value = 0;
  std::memcpy(&value, bytes, sizeof(T));
  return value;
}

uint32_t read_u32(std::ifstream& stream,
                  const std::string& path,
                  const char* field) {
  return read_le<uint32_t>(stream, path, field);
}

uint64_t read_u64(std::ifstream& stream,
                  const std::string& path,
                  const char* field) {
  return read_le<uint64_t>(stream, path, field);
}

double read_f64(std::ifstream& stream,
                const std::string& path,
                const char* field) {
  return read_le<double>(stream, path, field);
}

float read_f32(std::ifstream& stream,
               const std::string& path,
               const char* field) {
  return read_le<float>(stream, path, field);
}

int64_t checked_i64(uint64_t value, const char* name, const std::string& path) {
  if (value > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
    throw std::runtime_error(
        std::string("invalid compact timbre model field ") + name + ": got " +
        std::to_string(value) + ", maximum supported: " +
        std::to_string(std::numeric_limits<int64_t>::max()) + ": " + path);
  }
  return static_cast<int64_t>(value);
}

}  // namespace

CompactTimbreModel CompactTimbreModel::load(const std::string& path,
                                            const ins::Place& place) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    throw std::runtime_error("unable to open compact timbre model file: " +
                             path);
  }

  char magic[8] = {};
  stream.read(magic, sizeof(magic));
  if (!stream) {
    throw std::runtime_error(
        "compact timbre model is truncated while reading magic: " + path);
  }
  if (std::memcmp(magic, kMagic, sizeof(magic)) != 0) {
    const std::string expected(kMagic, kMagic + sizeof(kMagic));
    throw std::runtime_error(
        "invalid compact timbre model magic: expected \"" + expected +
        "\", got \"" + readable_text(magic, sizeof(magic)) + "\": " + path);
  }
  const uint32_t version = read_u32(stream, path, "version");
  if (version != kVersion) {
    throw std::runtime_error("unsupported compact timbre model version: got " +
                             std::to_string(version) + ", supported version: " +
                             std::to_string(kVersion) + ": " + path);
  }
  char dtype_field[kDTypeFieldSize] = {};
  stream.read(dtype_field, sizeof(dtype_field));
  if (!stream) {
    throw std::runtime_error(
        "compact timbre model is truncated while reading dtype: " + path);
  }
  const std::string dtype_name =
      readable_text(dtype_field, sizeof(dtype_field));
  const bool is_float32 = dtype_name == "float32";
  const bool is_float64 = dtype_name == "float64";
  if (!is_float32 && !is_float64) {
    throw std::runtime_error("unsupported compact timbre coefficient dtype: " +
                             std::string("got \"") + dtype_name +
                             "\"; supported dtypes: float32, float64: " + path);
  }

  CompactTimbreModel model;
  model.place_ = place;
  model.info_.rows = checked_i64(read_u64(stream, path, "rows"), "rows", path);
  model.info_.cols = checked_i64(read_u64(stream, path, "cols"), "cols", path);
  model.info_.block_width =
      checked_i64(read_u64(stream, path, "block_width"), "block_width", path);
  model.info_.segments =
      checked_i64(read_u64(stream, path, "segments"), "segments", path);
  model.info_.segment_length = checked_i64(
      read_u64(stream, path, "segment_length"), "segment_length", path);
  model.info_.active_bands =
      checked_i64(read_u64(stream, path, "active_bands"), "active_bands", path);
  model.info_.ref_f0 = read_f64(stream, path, "ref_f0");
  model.info_.rms_rel = read_f64(stream, path, "rms_rel");
  model.info_.max_band_rel = read_f64(stream, path, "max_band_rel");

  const CompactTimbreModelInfo& info = model.info_;
  if (info.rows <= 0 || info.cols <= 0 || info.segments <= 0 ||
      info.segment_length <= 0) {
    throw std::runtime_error(
        "invalid compact timbre model dimensions: rows=" +
        std::to_string(info.rows) + ", cols=" + std::to_string(info.cols) +
        ", segments=" + std::to_string(info.segments) +
        ", segment_length=" + std::to_string(info.segment_length) +
        "; expected all dimensions to be positive: " + path);
  }
  if (info.rows > info.segments * info.segment_length ||
      info.rows <= (info.segments - 1) * info.segment_length) {
    throw std::runtime_error(
        "invalid compact timbre model segment layout: rows=" +
        std::to_string(info.rows) +
        ", segments=" + std::to_string(info.segments) +
        ", segment_length=" + std::to_string(info.segment_length) +
        "; expected (segments - 1) * segment_length < rows <= segments * "
        "segment_length: " +
        path);
  }
  if (info.block_width <= 0 || info.cols % info.block_width != 0) {
    throw std::runtime_error(
        "invalid compact timbre model block width: cols=" +
        std::to_string(info.cols) +
        ", block_width=" + std::to_string(info.block_width) +
        "; expected block_width > 0 and cols divisible by block_width: " +
        path);
  }
  if (info.active_bands < 0 || info.active_bands > info.cols) {
    throw std::runtime_error(
        "invalid compact timbre model active band count: active_bands=" +
        std::to_string(info.active_bands) +
        ", cols=" + std::to_string(info.cols) +
        "; expected 0 <= active_bands <= cols: " + path);
  }
  if (!std::isfinite(info.ref_f0) || info.ref_f0 <= 0.0) {
    throw std::runtime_error("invalid compact timbre model ref_f0: got " +
                             std::to_string(info.ref_f0) +
                             "; expected a positive finite number: " + path);
  }

  const size_t active_count = static_cast<size_t>(info.active_bands);
  model.active_bands_.resize(active_count);
  model.active_bands_i64_.resize(active_count);
  model.cycles_.resize(active_count);
  for (size_t i = 0; i < active_count; ++i) {
    const uint32_t band = read_u32(stream, path, "active_bands");
    if (band >= static_cast<uint64_t>(info.cols)) {
      throw std::runtime_error(
          "invalid compact timbre model active_bands[" + std::to_string(i) +
          "]: got " + std::to_string(band) + ", expected value in [0, cols=" +
          std::to_string(info.cols) + "): " + path);
    }
    model.active_bands_[i] = static_cast<int32_t>(band);
    model.active_bands_i64_[i] = static_cast<int64_t>(band);
  }
  for (size_t i = 0; i < active_count; ++i) {
    const double value = read_f64(stream, path, "cycles");
    if (!std::isfinite(value)) {
      throw std::runtime_error("invalid compact timbre model cycles[" +
                               std::to_string(i) + "]: got non-finite value " +
                               std::to_string(value) + ": " + path);
    }
    model.cycles_[i] = value;
  }

  const size_t coeff_count = active_count * static_cast<size_t>(info.segments);
  model.c1_.resize(coeff_count);
  model.c2_.resize(coeff_count);
  for (size_t i = 0; i < coeff_count; ++i) {
    const double value = is_float32
                             ? static_cast<double>(read_f32(stream, path, "c1"))
                             : read_f64(stream, path, "c1");
    if (!std::isfinite(value)) {
      throw std::runtime_error("invalid compact timbre model c1[" +
                               std::to_string(i) + "]: got non-finite value " +
                               std::to_string(value) + ": " + path);
    }
    model.c1_[i] = value;
  }
  for (size_t i = 0; i < coeff_count; ++i) {
    const double value = is_float32
                             ? static_cast<double>(read_f32(stream, path, "c2"))
                             : read_f64(stream, path, "c2");
    if (!std::isfinite(value)) {
      throw std::runtime_error("invalid compact timbre model c2[" +
                               std::to_string(i) + "]: got non-finite value " +
                               std::to_string(value) + ": " + path);
    }
    model.c2_[i] = value;
  }
  if (stream.peek() != std::ifstream::traits_type::eof()) {
    throw std::runtime_error(
        "invalid compact timbre model: unexpected trailing data after "
        "coefficients: " +
        path);
  }

  const ins::Shape coeff_shape({info.segments, info.active_bands});
  std::vector<double> c1_by_segment(coeff_count);
  std::vector<double> c2_by_segment(coeff_count);
  for (int64_t a = 0; a < info.active_bands; ++a) {
    for (int64_t s = 0; s < info.segments; ++s) {
      const size_t src =
          static_cast<size_t>(a) * static_cast<size_t>(info.segments) +
          static_cast<size_t>(s);
      const size_t dst =
          static_cast<size_t>(s) * active_count + static_cast<size_t>(a);
      c1_by_segment[dst] = model.c1_[src];
      c2_by_segment[dst] = model.c2_[src];
    }
  }
  model.cycles_dev_ = ins::to_array(
      model.cycles_, ins::Shape({info.active_bands}), ins::DType::F64, place);
  model.c1_dev_ =
      ins::to_array(c1_by_segment, coeff_shape, ins::DType::F64, place);
  model.c2_dev_ =
      ins::to_array(c2_by_segment, coeff_shape, ins::DType::F64, place);
  return model;
}

double CompactTimbreModel::sample_normalized_row(
    double row_f, const double* band_weights) const {
  const double lo = std::floor(row_f);
  const double frac = row_f - lo;
  const double hi =
      (lo == static_cast<double>(info_.rows - 1)) ? 0.0 : lo + 1.0;
  const size_t seg_lo =
      static_cast<size_t>(lo) / static_cast<size_t>(info_.segment_length);
  const size_t seg_hi =
      static_cast<size_t>(hi) / static_cast<size_t>(info_.segment_length);
  const size_t segments = static_cast<size_t>(info_.segments);
  const double omega_scale = kTwoPi / static_cast<double>(info_.rows);

  double acc = 0.0;
  for (size_t i = 0; i < active_bands_.size(); ++i) {
    const double w = band_weights[active_bands_[i]];
    if (w == 0.0) {
      continue;
    }
    const double omega = cycles_[i] * omega_scale;
    const double sin_lo = std::sin(omega * lo);
    const double cos_lo = std::cos(omega * lo);
    const double sin_hi = std::sin(omega * hi);
    const double cos_hi = std::cos(omega * hi);
    const size_t row = i * segments;
    const double pred_lo =
        c1_[row + seg_lo] * sin_lo + c2_[row + seg_lo] * cos_lo;
    const double pred_hi =
        c1_[row + seg_hi] * sin_hi + c2_[row + seg_hi] * cos_hi;
    acc += (pred_lo + (pred_hi - pred_lo) * frac) * w;
  }
  return acc;
}

double CompactTimbreModel::sample_at_phase(double phase,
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

double CompactTimbreModel::sample_at_row(double row_position,
                                         const double* band_weights) const {
  double row_f = std::fmod(row_position, static_cast<double>(info_.rows));
  if (row_f < 0.0) {
    row_f += static_cast<double>(info_.rows);
  }
  return sample_normalized_row(row_f, band_weights);
}

std::vector<double> CompactTimbreModel::sample_normalized_rows(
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
  if (info_.active_bands == 0) {
    return std::vector<double>(n, 0.0);
  }

  const int64_t ni = static_cast<int64_t>(n);
  const int64_t active = info_.active_bands;
  const auto f64_scalar = [&](double value) {
    return ins::full(ins::Shape({1}), value, ins::DType::F64, place_);
  };

  ins::Array row_f =
      ins::to_array(row_positions, ins::Shape({ni}), ins::DType::F64, place_);
  const ins::Array weights_full = ins::to_array(
      band_weights, ins::Shape({ni, info_.cols}), ins::DType::F64, place_);
  const ins::Array active_idx = ins::to_array(
      active_bands_i64_, ins::Shape({active}), ins::DType::I64, place_);
  const ins::Array weights = ins::take(weights_full, active_idx, 1);

  const ins::Array row_count_v = f64_scalar(static_cast<double>(info_.rows));
  row_f = row_f - ins::floor(row_f / row_count_v) * row_count_v;

  const ins::Array lo = ins::floor(row_f);
  const ins::Array frac = row_f - lo;
  ins::Array hi = lo + f64_scalar(1.0);
  hi = hi - ins::floor(hi / row_count_v) * row_count_v;

  const ins::Array segment_length_v =
      f64_scalar(static_cast<double>(info_.segment_length));
  const ins::Array seg_lo =
      ins::cast(ins::floor(lo / segment_length_v), ins::DType::I64);
  const ins::Array seg_hi =
      ins::cast(ins::floor(hi / segment_length_v), ins::DType::I64);
  const ins::Array zero_idx_col =
      ins::zeros(ins::Shape({1, active}), ins::DType::I64, place_);
  const ins::Array idx_lo =
      ins::reshape(seg_lo, ins::Shape({ni, 1})) + zero_idx_col;
  const ins::Array idx_hi =
      ins::reshape(seg_hi, ins::Shape({ni, 1})) + zero_idx_col;

  const ins::Array c1_lo = ins::gather(c1_dev_, 0, idx_lo);
  const ins::Array c2_lo = ins::gather(c2_dev_, 0, idx_lo);
  const ins::Array c1_hi = ins::gather(c1_dev_, 0, idx_hi);
  const ins::Array c2_hi = ins::gather(c2_dev_, 0, idx_hi);

  const ins::Array omega = ins::reshape(cycles_dev_, ins::Shape({1, active})) *
                           f64_scalar(kTwoPi / static_cast<double>(info_.rows));
  const ins::Array angle_lo = ins::reshape(lo, ins::Shape({ni, 1})) * omega;
  const ins::Array angle_hi = ins::reshape(hi, ins::Shape({ni, 1})) * omega;
  const ins::Array pred_lo =
      c1_lo * ins::sin(angle_lo) + c2_lo * ins::cos(angle_lo);
  const ins::Array pred_hi =
      c1_hi * ins::sin(angle_hi) + c2_hi * ins::cos(angle_hi);
  const ins::Array pred =
      pred_lo + (pred_hi - pred_lo) * ins::reshape(frac, ins::Shape({ni, 1}));
  const ins::Array result = ins::sum(pred * weights, 1).to(ins::CPUPlace());
  const double* data = result.data<double>();
  return std::vector<double>(data, data + n);
}

std::vector<double> CompactTimbreModel::sample_at_phases(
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

std::vector<double> CompactTimbreModel::sample_at_rows(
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
