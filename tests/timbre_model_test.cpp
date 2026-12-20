#include <gtest/gtest.h>

#include <cmath>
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
#include "supercharm/engine/fricative_timbre_generator.h"
#include "supercharm/engine/timbre_model.h"

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

void ensure_insight_initialized() {
  static const bool initialized = [] {
    ins::init();
    return true;
  }();
  (void)initialized;
}

void write_u32_be(std::ofstream& stream, uint32_t value) {
  const unsigned char bytes[4] = {
      static_cast<unsigned char>((value >> 24) & 0xffU),
      static_cast<unsigned char>((value >> 16) & 0xffU),
      static_cast<unsigned char>((value >> 8) & 0xffU),
      static_cast<unsigned char>(value & 0xffU)};
  stream.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
}

void write_f64_le(std::ofstream& stream, double value) {
  uint64_t bits = 0;
  static_assert(sizeof(bits) == sizeof(value), "unexpected double size");
  std::memcpy(&bits, &value, sizeof(bits));
  unsigned char bytes[8];
  for (int i = 0; i < 8; ++i) {
    bytes[i] = static_cast<unsigned char>((bits >> (8 * i)) & 0xffU);
  }
  stream.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
}

std::filesystem::path temp_source_path(const char* name) {
  return std::filesystem::temp_directory_path() / name;
}

void write_synthetic_source(const std::filesystem::path& path,
                            int sample_rate,
                            int rows,
                            const std::vector<double>& phases,
                            const std::vector<double>& amplitudes,
                            const std::vector<double>& control_frequencies,
                            const std::vector<double>& control_amplitudes) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  write_u32_be(stream, 1);
  write_u32_be(stream, 0x54);
  write_u32_be(stream, static_cast<uint32_t>(sample_rate));
  write_u32_be(stream, static_cast<uint32_t>(rows));
  for (int i = 0; i < rows; ++i) {
    write_f64_le(stream, 0.0);
  }
  write_u32_be(stream, static_cast<uint32_t>(phases.size()));
  for (size_t i = 0; i < phases.size(); ++i) {
    write_f64_le(stream, phases[i]);
    write_f64_le(stream, amplitudes[i]);
  }
  write_u32_be(stream, static_cast<uint32_t>(control_frequencies.size()));
  for (size_t i = 0; i < control_frequencies.size(); ++i) {
    write_f64_le(stream, control_frequencies[i]);
    write_f64_le(stream, control_amplitudes[i]);
  }
}

std::filesystem::path synthetic_source_path() {
  return temp_source_path("supercharm_timbre_model_test.bin");
}

void write_default_synthetic_source(const std::filesystem::path& path) {
  write_synthetic_source(path,
                         64,
                         8,
                         {0.0, 1.5707963267948966, 3.1415926535897932},
                         {0.5, 1.0, 2.0},
                         {8.0, 16.0, 24.0},
                         {1.0, 2.0, 1.0});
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

std::vector<double> reference_synthetic_matrix() {
  constexpr int rows = 8;
  constexpr int cols = 1000;
  const double phases[3] = {0.0, 1.5707963267948966, 3.1415926535897932};
  const double amplitudes[3] = {0.5 / 1.0, 1.0 / 2.0, 2.0 / 1.0};
  std::vector<double> matrix(static_cast<size_t>(rows) * cols, 0.0);
  for (int k = 1; k <= 3; ++k) {
    const int band = k;
    for (int r = 0; r < rows; ++r) {
      matrix[static_cast<size_t>(r) * cols + static_cast<size_t>(band)] =
          amplitudes[k - 1] *
          std::cos(kTwoPi * static_cast<double>(k * r) / rows - phases[k - 1]);
    }
  }
  return matrix;
}

double reference_sample(const std::vector<double>& matrix,
                        double row_position,
                        const std::vector<double>& weights) {
  constexpr int rows = 8;
  double row_f = std::fmod(row_position, static_cast<double>(rows));
  if (row_f < 0.0) {
    row_f += rows;
  }
  const int lo = static_cast<int>(std::floor(row_f));
  const int hi = (lo == rows - 1) ? 0 : lo + 1;
  const double frac = row_f - static_cast<double>(lo);
  double total = 0.0;
  for (int band = 0; band < 1000; ++band) {
    const double v_lo =
        matrix[static_cast<size_t>(lo) * 1000 + static_cast<size_t>(band)];
    const double v_hi =
        matrix[static_cast<size_t>(hi) * 1000 + static_cast<size_t>(band)];
    total += (v_lo + (v_hi - v_lo) * frac) * weights[static_cast<size_t>(band)];
  }
  return total;
}

class TimbreModelTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ensure_insight_initialized();
    source_path_ = synthetic_source_path();
    write_default_synthetic_source(source_path_);
    model_.emplace(supercharm::engine::TimbreModel::from_fricative_source(
        source_path_.string(), ins::CPUPlace()));
  }

  void TearDown() override {
    std::error_code error;
    std::filesystem::remove(source_path_, error);
  }

  std::filesystem::path source_path_;
  std::optional<supercharm::engine::TimbreModel> model_;
};

TEST_F(TimbreModelTest, SourceModelMatchesReference) {
  const auto& info = model_->info();
  ASSERT_EQ(info.rows, 8);
  ASSERT_EQ(info.cols, 1000);
  const std::vector<double> matrix = reference_synthetic_matrix();

  const std::vector<double> row_positions = {0.0, 0.5, 1.25, 7.5, -1.0, 8.0};
  std::vector<double> weights(row_positions.size() * 1000, 0.0);
  for (size_t i = 0; i < row_positions.size(); ++i) {
    weights[i * 1000 + 1] = 0.5 + 0.1 * static_cast<double>(i);
    weights[i * 1000 + 2] = -0.25 + 0.05 * static_cast<double>(i);
    weights[i * 1000 + 3] = 1.0 - 0.1 * static_cast<double>(i);
  }
  const std::vector<double> batch =
      model_->sample_at_rows(row_positions, weights);
  for (size_t i = 0; i < row_positions.size(); ++i) {
    std::vector<double> single_weights(
        weights.begin() + static_cast<std::ptrdiff_t>(i * 1000),
        weights.begin() + static_cast<std::ptrdiff_t>((i + 1) * 1000));
    const double expected =
        reference_sample(matrix, row_positions[i], single_weights);
    const double scalar =
        model_->sample_at_row(row_positions[i], single_weights.data());
    EXPECT_NEAR(batch[i], expected, 1e-12) << "row index " << i;
    EXPECT_NEAR(scalar, expected, 1e-12) << "row index " << i;
  }

  const std::vector<double> phases = {0.0, 0.25, 2.0};
  std::vector<double> phase_weights(phases.size() * 1000, 0.0);
  for (size_t i = 0; i < phases.size(); ++i) {
    phase_weights[i * 1000 + 1] = 0.75;
    phase_weights[i * 1000 + 2] = 0.25;
    phase_weights[i * 1000 + 3] = -0.5;
  }
  for (double row_mult : {1.0, 0.0, 2.0}) {
    const std::vector<double> phase_batch =
        model_->sample_at_phases(phases, phase_weights, row_mult);
    for (size_t i = 0; i < phases.size(); ++i) {
      const double rm = row_mult != 0.0 ? row_mult : 1.0;
      const double row_position = (phases[i] / kTwoPi) * (8.0 / 80.0) * rm;
      std::vector<double> single_weights(
          phase_weights.begin() + static_cast<std::ptrdiff_t>(i * 1000),
          phase_weights.begin() + static_cast<std::ptrdiff_t>((i + 1) * 1000));
      const double expected =
          reference_sample(matrix, row_position, single_weights);
      const double scalar =
          model_->sample_at_phase(phases[i], single_weights.data(), row_mult);
      EXPECT_NEAR(phase_batch[i], expected, 1e-12);
      EXPECT_NEAR(scalar, expected, 1e-12);
    }
  }
}

TEST(TimbreModelErrorTest, RejectsMissingSourceFileWithFriendlyMessage) {
  const auto path = temp_source_path("supercharm_missing_fricative_source.bin");
  std::error_code error;
  std::filesystem::remove(path, error);
  bool rejected = false;
  try {
    (void)supercharm::engine::TimbreModel::from_fricative_source(
        path.string(), ins::CPUPlace());
  } catch (const std::runtime_error& exception) {
    rejected = true;
    const std::string message = exception.what();
    EXPECT_NE(message.find("unable to open clear-fricative source file"),
              std::string::npos)
        << message;
    EXPECT_NE(message.find(path.string()), std::string::npos) << message;
  }
  EXPECT_TRUE(rejected);
}

TEST(TimbreModelErrorTest, RejectsNonIncreasingEnvelopeFrequencies) {
  const auto path = temp_source_path("supercharm_bad_envelope_source.bin");
  write_synthetic_source(path, 64, 8, {0.0}, {1.0}, {16.0, 8.0}, {1.0, 1.0});
  bool rejected = false;
  try {
    const supercharm::engine::FricativeSourceData source =
        supercharm::engine::load_fricative_source(path.string());
    (void)supercharm::engine::generate_fricative_timbre_matrix(source);
  } catch (const std::runtime_error& exception) {
    rejected = true;
    const std::string message = exception.what();
    EXPECT_NE(message.find("strictly increasing"), std::string::npos)
        << message;
    EXPECT_NE(message.find("16.000000"), std::string::npos) << message;
  }
  std::error_code error;
  std::filesystem::remove(path, error);
  EXPECT_TRUE(rejected);
}

TEST(TimbreModelResolveTest, ReadsCustomSourceNameAndFallsBackToDefault) {
  const auto dir = std::filesystem::temp_directory_path() /
                   "supercharm_voicebank_resolve_test";
  std::error_code error;
  std::filesystem::remove_all(dir, error);
  std::filesystem::create_directories(dir, error);
  ASSERT_FALSE(error);

  EXPECT_EQ(supercharm::engine::resolve_fricative_source_path(dir.string()),
            (dir / "unfiltered-clear-fricative.bin").string());

  {
    std::ofstream manifest(dir / "voicebank.json",
                           std::ios::binary | std::ios::trunc);
    manifest << "{\"fricativeSource\": \"custom-fricative.bin\"}";
  }
  EXPECT_EQ(supercharm::engine::resolve_fricative_source_path(dir.string()),
            (dir / "custom-fricative.bin").string());
  std::filesystem::remove_all(dir, error);
}

TEST(TimbreModelDeviceTest, DeviceMatchesCpuWithSourceFromEnv) {
  const auto source_env = read_env("SUPERCHARM_FRICATIVE_SOURCE");
  const auto device_env = read_env("SUPERCHARM_TIMBRE_DEVICE");
  if (!source_env.has_value() || !device_env.has_value()) {
    GTEST_SKIP()
        << "set SUPERCHARM_FRICATIVE_SOURCE and "
           "SUPERCHARM_TIMBRE_DEVICE=gpu:0 to compare device evaluation "
           "against CPU";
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
  const auto cpu_model = supercharm::engine::TimbreModel::from_fricative_source(
      *source_env, ins::CPUPlace(0));
  const auto other_model =
      supercharm::engine::TimbreModel::from_fricative_source(*source_env,
                                                             place);
  const auto& info = cpu_model.info();
  const size_t probe_count = 9;
  std::vector<double> rows(probe_count);
  std::vector<double> weights(probe_count * static_cast<size_t>(info.cols));
  for (size_t i = 0; i < probe_count; ++i) {
    rows[i] = static_cast<double>(i) * 1234.5;
    for (int64_t b = 0; b < info.cols; ++b) {
      weights[i * static_cast<size_t>(info.cols) + static_cast<size_t>(b)] =
          static_cast<double>((i * 37 + static_cast<size_t>(b) * 11) % 97) /
          97.0;
    }
  }
  const std::vector<double> cpu_rows = cpu_model.sample_at_rows(rows, weights);
  const std::vector<double> other_rows =
      other_model.sample_at_rows(rows, weights);
  ASSERT_EQ(cpu_rows.size(), other_rows.size());
  for (size_t i = 0; i < cpu_rows.size(); ++i) {
    EXPECT_NEAR(cpu_rows[i], other_rows[i], 1e-9) << "row sample index " << i;
  }
}

TEST(FricativeGeneratorReferenceTest, MatchesOriginalMatrixFromEnv) {
  const auto source_env = read_env("SUPERCHARM_FRICATIVE_SOURCE");
  const auto matrix_env = read_env("SUPERCHARM_FRICATIVE_MATRIX");
  if (!source_env.has_value() || !matrix_env.has_value()) {
    GTEST_SKIP() << "set SUPERCHARM_FRICATIVE_SOURCE and "
                    "SUPERCHARM_FRICATIVE_MATRIX to compare the generated "
                    "clear-fricative matrix against a reference matrix";
  }
  ensure_insight_initialized();
  const auto source = supercharm::engine::load_fricative_source(*source_env);
  const std::vector<double> generated =
      supercharm::engine::generate_fricative_timbre_matrix(source);
  std::ifstream stream(*matrix_env, std::ios::binary | std::ios::ate);
  ASSERT_TRUE(stream) << "unable to open reference matrix " << *matrix_env;
  const std::streamoff size = stream.tellg();
  ASSERT_EQ(static_cast<size_t>(size), generated.size() * sizeof(double));
  stream.seekg(0, std::ios::beg);
  std::vector<double> reference(generated.size());
  stream.read(reinterpret_cast<char*>(reference.data()), size);
  ASSERT_TRUE(stream);

  double sum_sq_err = 0.0;
  double sum_sq_ref = 0.0;
  double max_abs = 0.0;
  for (size_t i = 0; i < generated.size(); ++i) {
    const double diff = generated[i] - reference[i];
    sum_sq_err += diff * diff;
    sum_sq_ref += reference[i] * reference[i];
    if (std::abs(diff) > max_abs) {
      max_abs = std::abs(diff);
    }
  }
  const double rms_rel = std::sqrt(sum_sq_err / sum_sq_ref);
  EXPECT_LT(rms_rel, 2.5e-5) << "rms relative error " << rms_rel;
  EXPECT_LT(max_abs, 2e-4) << "max absolute error " << max_abs;
}

}  // namespace
