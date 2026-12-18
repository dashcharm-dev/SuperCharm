#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "supercharm/engine/acceleration_matrix.h"

namespace {

void write_u64(std::ofstream& stream, uint64_t value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void write_f64(std::ofstream& stream, double value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

std::filesystem::path synthetic_vocal_path() {
  return std::filesystem::temp_directory_path() /
         "supercharm_acceleration_vocal_test.bin";
}

std::filesystem::path synthetic_fricative_path() {
  return std::filesystem::temp_directory_path() /
         "supercharm_acceleration_fricative_test.bin";
}

void write_vocal_matrix(const std::filesystem::path& path) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream.seekp(8);
  constexpr int64_t rows = 4;
  constexpr int64_t block_width = 2;
  constexpr int64_t block_count = 2;
  for (int64_t bk = 0; bk < block_count; ++bk) {
    for (int64_t row = 0; row < rows; ++row) {
      for (int64_t k = 0; k < block_width; ++k) {
        write_f64(stream, static_cast<double>(bk * 100 + row * 10 + k + 1));
      }
    }
  }
}

void write_fricative_matrix(const std::filesystem::path& path) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  for (int64_t row = 0; row < 3; ++row) {
    for (int64_t col = 0; col < 2; ++col) {
      write_f64(stream, static_cast<double>(row * 10 + col + 1));
    }
  }
}

TEST(AccelerationMatrixTest, VocalSampleInterpolatesAndWraps) {
  const auto path = synthetic_vocal_path();
  write_vocal_matrix(path);
  const auto matrix = supercharm::engine::AccelerationMatrix::loadVocal(
      path.string(), 4, 4, 2, 80.0);
  std::filesystem::remove(path);

  const std::vector<double> rows = {1.5, -0.5};
  const std::vector<double> weights = {1.0, 1.0, 1.0, 1.0, 0.5, 0.0, 0.0, 0.0};
  const auto actual = matrix.sample_at_rows(rows, weights);
  ASSERT_EQ(actual.size(), 2u);
  // Row 1.5: interpolate rows 1 and 2; blocks contribute 16+17 and 116+117.
  EXPECT_DOUBLE_EQ(actual[0], 266.0);
  // Row -0.5 wraps to 3.5: interpolate rows 3 and 0 to 16, then weight 0.5.
  EXPECT_DOUBLE_EQ(actual[1], 8.0);
}

TEST(AccelerationMatrixTest, FricativeSampleInterpolatesAndWraps) {
  const auto path = synthetic_fricative_path();
  write_fricative_matrix(path);
  const auto matrix = supercharm::engine::AccelerationMatrix::loadFricative(
      path.string(), 3, 2);
  std::filesystem::remove(path);

  const std::vector<double> rows = {2.5};
  const std::vector<double> weights = {1.0, 1.0};
  const auto actual = matrix.sample_at_rows(rows, weights);
  ASSERT_EQ(actual.size(), 1u);
  EXPECT_DOUBLE_EQ(actual[0], 23.0);
}

TEST(AccelerationMatrixTest, ReportsMissingFileWithExpectedLayout) {
  const auto missing = std::filesystem::temp_directory_path() /
                       "supercharm_missing_acceleration_matrix.bin";
  bool rejected = false;
  try {
    (void)supercharm::engine::AccelerationMatrix::loadVocal(
        missing.string(), 4, 4, 2, 80.0);
  } catch (const std::runtime_error& error) {
    rejected = true;
    const std::string message = error.what();
    EXPECT_NE(message.find(missing.string()), std::string::npos) << message;
    EXPECT_NE(message.find("16 float64 values"), std::string::npos) << message;
  }
  EXPECT_TRUE(rejected);
}

TEST(AccelerationMatrixTest, RejectsInvalidDimensions) {
  bool rejected = false;
  try {
    (void)supercharm::engine::AccelerationMatrix::loadVocal(
        synthetic_vocal_path().string(), 4, 5, 2, 80.0);
  } catch (const std::invalid_argument& error) {
    rejected = true;
    const std::string message = error.what();
    EXPECT_NE(message.find("block_width"), std::string::npos) << message;
  }
  EXPECT_TRUE(rejected);
}

}  // namespace
