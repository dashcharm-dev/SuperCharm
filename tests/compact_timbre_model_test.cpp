#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "insight/init.h"
#include "supercharm/engine/compact_timbre_model.h"

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

void ensure_insight_initialized() {
  static const bool initialized = [] {
    ins::init();
    return true;
  }();
  (void)initialized;
}

void write_u32(std::ofstream& stream, uint32_t value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_u64(std::ofstream& stream, uint64_t value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_f32(std::ofstream& stream, float value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_f64(std::ofstream& stream, double value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_header(std::ofstream& stream,
                  uint64_t rows,
                  uint64_t cols,
                  uint64_t block_width,
                  uint64_t segments,
                  uint64_t active_bands,
                  const char* dtype_name = "float32") {
  const char magic[8] = {'S', 'C', 'T', 'M', '0', '0', '0', '3'};
  stream.write(magic, sizeof(magic));
  write_u32(stream, 3);
  char dtype[16] = {};
  const size_t dtype_len = std::strlen(dtype_name);
  if (dtype_len >= sizeof(dtype)) {
    throw std::runtime_error("test dtype name is too long");
  }
  std::memcpy(dtype, dtype_name, dtype_len);
  stream.write(dtype, sizeof(dtype));
  write_u64(stream, rows);
  write_u64(stream, cols);
  write_u64(stream, block_width);
  write_u64(stream, segments);
  write_u64(stream, rows / segments);
  write_u64(stream, active_bands);
  write_f64(stream, 80.0);
  write_f64(stream, 0.01);
  write_f64(stream, 0.05);
}

std::filesystem::path synthetic_model_path() {
  return std::filesystem::temp_directory_path() /
         "supercharm_compact_timbre_test.sctm";
}

void write_synthetic_model(const std::filesystem::path& path) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  write_header(stream, 8, 3, 3, 2, 2);
  write_u32(stream, 0);
  write_u32(stream, 2);
  write_f64(stream, 0.0);
  write_f64(stream, 16.0);
  const std::vector<float> c1 = {1.0f, 0.5f, -0.25f, 0.75f};
  const std::vector<float> c2 = {0.0f, 0.25f, 1.0f, -0.5f};
  for (float value : c1) {
    write_f32(stream, value);
  }
  for (float value : c2) {
    write_f32(stream, value);
  }
}

std::optional<std::string> read_env(const char* name) {
#ifdef _WIN32
  char* value = nullptr;
  size_t length = 0;
  if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
    return std::nullopt;
  }
  std::string result(value);
  std::free(value);
  return result;
#else
  const char* value = std::getenv(name);
  if (value == nullptr) {
    return std::nullopt;
  }
  return std::string(value);
#endif
}

double reference_value(const std::vector<double>& phases,
                       const std::vector<double>& weights,
                       double row_mult) {
  constexpr int64_t rows = 8;
  constexpr int64_t cols = 3;
  constexpr int64_t segment_length = 4;
  constexpr double ref_f0 = 80.0;
  const int64_t bands[2] = {0, 2};
  const int64_t cycles[2] = {0, 16};
  const double c1[2][2] = {{1.0, 0.5}, {-0.25, 0.75}};
  const double c2[2][2] = {{0.0, 0.25}, {1.0, -0.5}};
  double acc = 0.0;
  for (size_t s = 0; s < phases.size(); ++s) {
    const double rm = row_mult != 0.0 ? row_mult : 1.0;
    double row_f = std::fmod((phases[s] / kTwoPi) * (rows / ref_f0) * rm,
                             static_cast<double>(rows));
    if (row_f < 0.0) {
      row_f += rows;
    }
    const double lo = std::floor(row_f);
    const double frac = row_f - lo;
    const double hi = lo == rows - 1 ? 0.0 : lo + 1.0;
    const size_t seg_lo = static_cast<size_t>(lo) / segment_length;
    const size_t seg_hi = static_cast<size_t>(hi) / segment_length;
    for (size_t b = 0; b < 2; ++b) {
      const double omega = cycles[b] * kTwoPi / rows;
      const double pred_lo = c1[b][seg_lo] * std::sin(omega * lo) +
                             c2[b][seg_lo] * std::cos(omega * lo);
      const double pred_hi = c1[b][seg_hi] * std::sin(omega * hi) +
                             c2[b][seg_hi] * std::cos(omega * hi);
      acc +=
          (pred_lo + (pred_hi - pred_lo) * frac) * weights[s * cols + bands[b]];
    }
  }
  return acc;
}

class CompactTimbreModelTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ensure_insight_initialized();
    model_path_ = synthetic_model_path();
    write_synthetic_model(model_path_);
    model_.emplace(supercharm::engine::CompactTimbreModel::load(
        model_path_.string(), ins::CPUPlace()));
  }

  void TearDown() override {
    std::error_code error;
    std::filesystem::remove(model_path_, error);
  }

  std::filesystem::path model_path_;
  std::optional<supercharm::engine::CompactTimbreModel> model_;
};

TEST_F(CompactTimbreModelTest, SyntheticModelMatchesReference) {
  const auto& info = model_->info();
  ASSERT_EQ(info.rows, 8);
  ASSERT_EQ(info.cols, 3);
  ASSERT_EQ(info.segments, 2);
  ASSERT_EQ(info.active_bands, 2);

  const std::vector<double> phases = {0.0, 0.5, 2.0, 12.0, 63.0};
  std::vector<double> weights;
  for (size_t i = 0; i < phases.size(); ++i) {
    weights.push_back(0.5 + 0.1 * static_cast<double>(i));
    weights.push_back(100.0);
    weights.push_back(0.25 + 0.05 * static_cast<double>(i));
  }
  for (double row_mult : {1.0, 0.0, 2.0}) {
    const std::vector<double> batch =
        model_->sample_at_phases(phases, weights, row_mult);
    for (size_t i = 0; i < phases.size(); ++i) {
      const double scalar = model_->sample_at_phase(
          phases[i], weights.data() + i * info.cols, row_mult);
      const std::vector<double> single_phase = {phases[i]};
      const std::vector<double> single_weights(
          weights.begin() + static_cast<std::ptrdiff_t>(i * info.cols),
          weights.begin() + static_cast<std::ptrdiff_t>((i + 1) * info.cols));
      const double expected =
          reference_value(single_phase, single_weights, row_mult);
      EXPECT_NEAR(batch[i], expected, 1e-10);
      EXPECT_NEAR(scalar, expected, 1e-10);
    }
  }
}

TEST(CompactTimbreModelErrorTest, RejectsUnsupportedDtypeWithFriendlyMessage) {
  ensure_insight_initialized();
  const std::filesystem::path bad_dtype_path =
      std::filesystem::temp_directory_path() / "supercharm_bad_dtype_test.sctm";
  {
    std::ofstream bad_stream(bad_dtype_path,
                             std::ios::binary | std::ios::trunc);
    write_header(bad_stream, 8, 3, 3, 2, 2, "float16");
  }
  bool rejected = false;
  try {
    (void)supercharm::engine::CompactTimbreModel::load(bad_dtype_path.string(),
                                                       ins::CPUPlace());
  } catch (const std::runtime_error& error) {
    rejected = true;
    const std::string message = error.what();
    EXPECT_NE(message.find("got \"float16\""), std::string::npos) << message;
    EXPECT_NE(message.find("supported dtypes: float32, float64"),
              std::string::npos)
        << message;
  }
  std::error_code error;
  std::filesystem::remove(bad_dtype_path, error);
  EXPECT_TRUE(rejected);
}

TEST(CompactTimbreModelDeviceTest, DeviceMatchesCpuWithModelFromEnv) {
  const auto model_env = read_env("SUPERCHARM_TIMBRE_MODEL");
  const auto device_env = read_env("SUPERCHARM_TIMBRE_DEVICE");
  if (!model_env.has_value() || !device_env.has_value()) {
    GTEST_SKIP()
        << "set SUPERCHARM_TIMBRE_MODEL and SUPERCHARM_TIMBRE_DEVICE=gpu:0 "
           "to compare device evaluation against CPU";
  }
  ensure_insight_initialized();
  const std::string& device = *device_env;
  ins::Place place = ins::CPUPlace(0);
  if (device == "gpu:0") {
    place = ins::Place(ins::DeviceKind::GPU, 0);
  } else if (device != "cpu:0") {
    FAIL() << "unsupported test device \"" << device
           << "\"; supported: cpu:0, gpu:0";
  }

  const auto cpu_model = supercharm::engine::CompactTimbreModel::load(
      *model_env, ins::CPUPlace(0));
  const auto other_model =
      supercharm::engine::CompactTimbreModel::load(*model_env, place);
  const auto& info = cpu_model.info();
  const size_t probe_count = 9;
  std::vector<double> phases(probe_count);
  std::vector<double> weights(probe_count * static_cast<size_t>(info.cols));
  for (size_t i = 0; i < probe_count; ++i) {
    phases[i] = -3.0 + 7.3 * static_cast<double>(i);
    for (int64_t b = 0; b < info.cols; ++b) {
      weights[i * static_cast<size_t>(info.cols) + static_cast<size_t>(b)] =
          static_cast<double>((i * 37 + static_cast<size_t>(b) * 11) % 97) /
          97.0;
    }
  }

  const std::vector<double> cpu_values =
      cpu_model.sample_at_phases(phases, weights, 1.0);
  const std::vector<double> other_values =
      other_model.sample_at_phases(phases, weights, 1.0);
  ASSERT_EQ(cpu_values.size(), other_values.size());
  for (size_t i = 0; i < cpu_values.size(); ++i) {
    EXPECT_NEAR(cpu_values[i], other_values[i], 1e-9)
        << "phase sample index " << i;
  }

  std::vector<double> rows(probe_count);
  for (size_t i = 0; i < probe_count; ++i) {
    rows[i] = static_cast<double>(i) * 1234.5;
  }
  const std::vector<double> cpu_rows = cpu_model.sample_at_rows(rows, weights);
  const std::vector<double> other_rows =
      other_model.sample_at_rows(rows, weights);
  ASSERT_EQ(cpu_rows.size(), other_rows.size());
  for (size_t i = 0; i < cpu_rows.size(); ++i) {
    EXPECT_NEAR(cpu_rows[i], other_rows[i], 1e-9) << "row sample index " << i;
  }
}

}  // namespace
