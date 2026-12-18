#include "supercharm/engine/compact_timbre_model.h"

#include "insight/insight.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace supercharm::engine {
namespace {

constexpr char kMagic[8] = {'S', 'C', 'T', 'M', '0', '0', '0', '1'};
constexpr uint32_t kVersion = 1;
constexpr uint32_t kDTypeFloat32 = 0;
constexpr uint32_t kDTypeFloat64 = 1;
constexpr double kTwoPi = 6.283185307179586476925286766559;

template <typename T>
T read_le(std::ifstream& stream) {
  unsigned char bytes[sizeof(T)];
  stream.read(reinterpret_cast<char*>(bytes), sizeof(T));
  if (!stream) {
    throw std::runtime_error("compact timbre model file is truncated");
  }
  T value = 0;
  std::memcpy(&value, bytes, sizeof(T));
  return value;
}

uint32_t read_u32(std::ifstream& stream) {
  uint32_t value = read_le<uint32_t>(stream);
  return value;
}

uint64_t read_u64(std::ifstream& stream) {
  uint64_t value = read_le<uint64_t>(stream);
  return value;
}

double read_f64(std::ifstream& stream) {
  double value = read_le<double>(stream);
  return value;
}

float read_f32(std::ifstream& stream) {
  float value = read_le<float>(stream);
  return value;
}

int64_t checked_i64(uint64_t value, const char* name) {
  if (value > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
    throw std::runtime_error(
        std::string("compact timbre model field is too large: ") + name);
  }
  return static_cast<int64_t>(value);
}

}  // namespace

CompactTimbreModel CompactTimbreModel::load(const std::string& path,
                                            const ins::Place& place) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    throw std::runtime_error("unable to open compact timbre model: " + path);
  }

  char magic[8] = {};
  stream.read(magic, sizeof(magic));
  if (!stream || std::memcmp(magic, kMagic, sizeof(magic)) != 0) {
    throw std::runtime_error("invalid compact timbre model magic: " + path);
  }
  const uint32_t version = read_u32(stream);
  if (version != kVersion) {
    throw std::runtime_error("unsupported compact timbre model version");
  }
  const uint32_t dtype_code = read_u32(stream);
  if (dtype_code != kDTypeFloat32 && dtype_code != kDTypeFloat64) {
    throw std::runtime_error("unsupported compact timbre coefficient dtype");
  }

  CompactTimbreModel model;
  model.place_ = place;
  model.info_.rows = checked_i64(read_u64(stream), "rows");
  model.info_.cols = checked_i64(read_u64(stream), "cols");
  model.info_.block_width = checked_i64(read_u64(stream), "block_width");
  model.info_.segments = checked_i64(read_u64(stream), "segments");
  model.info_.segment_length = checked_i64(read_u64(stream), "segment_length");
  model.info_.active_bands = checked_i64(read_u64(stream), "active_bands");
  model.info_.ref_f0 = read_f64(stream);
  model.info_.rms_rel = read_f64(stream);
  model.info_.max_band_rel = read_f64(stream);

  const CompactTimbreModelInfo& info = model.info_;
  if (info.rows <= 0 || info.cols <= 0 || info.segments <= 0 ||
      info.segment_length <= 0) {
    throw std::runtime_error(
        "compact timbre model has non-positive dimensions");
  }
  if (info.rows != info.segments * info.segment_length) {
    throw std::runtime_error(
        "compact timbre model segment layout is inconsistent");
  }
  if (info.block_width <= 0 || info.cols % info.block_width != 0) {
    throw std::runtime_error(
        "compact timbre model block width is inconsistent");
  }
  if (info.active_bands < 0 || info.active_bands > info.cols) {
    throw std::runtime_error(
        "compact timbre model active band count is invalid");
  }
  if (!std::isfinite(info.ref_f0) || info.ref_f0 <= 0.0) {
    throw std::runtime_error("compact timbre model ref_f0 is invalid");
  }

  const size_t active_count = static_cast<size_t>(info.active_bands);
  model.active_bands_.resize(active_count);
  model.active_bands_i64_.resize(active_count);
  model.cycles_.resize(active_count);
  for (size_t i = 0; i < active_count; ++i) {
    const uint32_t band = read_u32(stream);
    if (band >= static_cast<uint64_t>(info.cols)) {
      throw std::runtime_error(
          "compact timbre model active band is out of range");
    }
    model.active_bands_[i] = static_cast<int32_t>(band);
    model.active_bands_i64_[i] = static_cast<int64_t>(band);
  }
  for (size_t i = 0; i < active_count; ++i) {
    model.cycles_[i] = static_cast<int64_t>(read_u32(stream));
  }

  const size_t coeff_count = active_count * static_cast<size_t>(info.segments);
  model.c1_.resize(coeff_count);
  model.c2_.resize(coeff_count);
  for (size_t i = 0; i < coeff_count; ++i) {
    const double value = dtype_code == kDTypeFloat32
                             ? static_cast<double>(read_f32(stream))
                             : read_f64(stream);
    if (!std::isfinite(value)) {
      throw std::runtime_error(
          "compact timbre model contains non-finite c1 coefficient");
    }
    model.c1_[i] = value;
  }
  for (size_t i = 0; i < coeff_count; ++i) {
    const double value = dtype_code == kDTypeFloat32
                             ? static_cast<double>(read_f32(stream))
                             : read_f64(stream);
    if (!std::isfinite(value)) {
      throw std::runtime_error(
          "compact timbre model contains non-finite c2 coefficient");
    }
    model.c2_[i] = value;
  }
  if (stream.peek() != std::ifstream::traits_type::eof()) {
    throw std::runtime_error("compact timbre model has trailing data");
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
    const double omega = static_cast<double>(cycles_[i]) * omega_scale;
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

std::vector<double> CompactTimbreModel::sample_at_phases(
    const std::vector<double>& phases,
    const std::vector<double>& band_weights,
    double row_mult) const {
  const size_t n = phases.size();
  const size_t cols = static_cast<size_t>(info_.cols);
  if (band_weights.size() != n * cols) {
    throw std::invalid_argument(
        "band_weights size must equal phases.size() * cols");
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

  const ins::Array phases_a =
      ins::to_array(phases, ins::Shape({ni}), ins::DType::F64, place_);
  const ins::Array weights_full = ins::to_array(
      band_weights, ins::Shape({ni, info_.cols}), ins::DType::F64, place_);
  const ins::Array active_idx = ins::to_array(
      active_bands_i64_, ins::Shape({active}), ins::DType::I64, place_);
  const ins::Array weights = ins::take(weights_full, active_idx, 1);

  const double rm = row_mult != 0.0 ? row_mult : 1.0;
  const double row_scale = static_cast<double>(info_.rows) / info_.ref_f0;
  const ins::Array row_count_v = f64_scalar(static_cast<double>(info_.rows));
  ins::Array row_f =
      (phases_a / f64_scalar(kTwoPi)) * f64_scalar(row_scale * rm);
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

}  // namespace supercharm::engine
