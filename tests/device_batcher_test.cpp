#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <thread>
#include <vector>

#include "supercharm/engine/acceleration_matrix.h"
#include "supercharm/engine/device_batcher.h"

namespace {

void write_f64(std::ofstream& stream, double value) {
  stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

std::filesystem::path write_synthetic_vocal_matrix() {
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
                                     "supercharm_device_batcher_test.bin";
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream.seekp(8);
  constexpr int64_t rows = 8;
  constexpr int64_t block_width = 2;
  constexpr int64_t block_count = 2;
  for (int64_t bk = 0; bk < block_count; ++bk) {
    for (int64_t row = 0; row < rows; ++row) {
      for (int64_t k = 0; k < block_width; ++k) {
        write_f64(stream, 0.001 * static_cast<double>(bk * 100 + row * 7 + k));
      }
    }
  }
  return path;
}

class DeviceBatcherTest : public ::testing::Test {
 protected:
  void SetUp() override {
    model_path_ = write_synthetic_vocal_matrix();
    model_.emplace(supercharm::engine::AccelerationMatrix::loadVocal(
        model_path_.string(), 8, 4, 2, 80.0));
  }

  void TearDown() override {
    std::error_code error;
    std::filesystem::remove(model_path_, error);
  }

  std::filesystem::path model_path_;
  std::optional<supercharm::engine::AccelerationMatrix> model_;
};

TEST_F(DeviceBatcherTest, MatchesDirectSamplingAcrossChunks) {
  supercharm::engine::DeviceBatcher batcher(4, 1);
  for (int task = 0; task < 10; ++task) {
    const int row_count = task % 5 + 1;
    std::vector<double> rows(static_cast<size_t>(row_count));
    std::vector<double> weights(static_cast<size_t>(row_count) * 4);
    for (int i = 0; i < row_count; ++i) {
      rows[static_cast<size_t>(i)] = 3.5 * task + 1.25 * i;
      for (int b = 0; b < 4; ++b) {
        weights[static_cast<size_t>(i) * 4 + static_cast<size_t>(b)] =
            0.1 * (task + i + b);
      }
    }
    const std::vector<double> expected = model_->sample_at_rows(rows, weights);
    const std::vector<double> actual =
        batcher.evaluate(*model_, std::move(rows), std::move(weights));
    ASSERT_EQ(actual.size(), expected.size());
    for (size_t i = 0; i < expected.size(); ++i) {
      EXPECT_NEAR(actual[i], expected[i], 1e-12);
    }
  }
}

TEST_F(DeviceBatcherTest, ConcurrentEvaluationsReturnMatchingResults) {
  supercharm::engine::DeviceBatcher batcher(16, 1);
  constexpr int kThreads = 8;
  constexpr int kTasksPerThread = 20;
  struct TaskInput {
    std::vector<double> rows;
    std::vector<double> weights;
    std::vector<double> expected;
  };
  std::vector<std::vector<TaskInput>> tasks(static_cast<size_t>(kThreads));
  for (int t = 0; t < kThreads; ++t) {
    for (int k = 0; k < kTasksPerThread; ++k) {
      const int row_count = (t + k) % 7 + 1;
      TaskInput input;
      input.rows.resize(static_cast<size_t>(row_count));
      input.weights.resize(static_cast<size_t>(row_count) * 4);
      for (int i = 0; i < row_count; ++i) {
        input.rows[static_cast<size_t>(i)] = 0.75 * (t * 31 + k * 7 + i);
        for (int b = 0; b < 4; ++b) {
          input.weights[static_cast<size_t>(i) * 4 + static_cast<size_t>(b)] =
              0.01 * (t + i * 3 + b);
        }
      }
      input.expected = model_->sample_at_rows(input.rows, input.weights);
      tasks[static_cast<size_t>(t)].push_back(std::move(input));
    }
  }
  std::vector<std::thread> threads;
  std::vector<int> mismatches(static_cast<size_t>(kThreads), 0);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&, t]() {
      for (const TaskInput& input : tasks[static_cast<size_t>(t)]) {
        const std::vector<double> actual =
            batcher.evaluate(*model_, input.rows, input.weights);
        if (actual.size() != input.expected.size()) {
          ++mismatches[static_cast<size_t>(t)];
          continue;
        }
        for (size_t i = 0; i < input.expected.size(); ++i) {
          const double diff = actual[i] - input.expected[i];
          if (diff > 1e-12 || diff < -1e-12) {
            ++mismatches[static_cast<size_t>(t)];
            break;
          }
        }
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  for (int mismatch : mismatches) {
    EXPECT_EQ(mismatch, 0);
  }
}

TEST_F(DeviceBatcherTest, InterleavedDirectAndBatchedSampling) {
  supercharm::engine::DeviceBatcher batcher(16, 1);
  constexpr int kThreads = 8;
  constexpr int kTasksPerThread = 20;
  std::vector<std::thread> threads;
  std::vector<int> mismatches(static_cast<size_t>(kThreads), 0);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&, t]() {
      for (int k = 0; k < kTasksPerThread; ++k) {
        const int row_count = (t + k) % 7 + 1;
        std::vector<double> rows(static_cast<size_t>(row_count));
        std::vector<double> weights(static_cast<size_t>(row_count) * 4);
        for (int i = 0; i < row_count; ++i) {
          rows[static_cast<size_t>(i)] = 0.75 * (t * 31 + k * 7 + i);
          for (int b = 0; b < 4; ++b) {
            weights[static_cast<size_t>(i) * 4 + static_cast<size_t>(b)] =
                0.01 * (t + i * 3 + b);
          }
        }
        const std::vector<double> expected =
            model_->sample_at_rows(rows, weights);
        const std::vector<double> actual =
            batcher.evaluate(*model_, rows, weights);
        if (actual.size() != expected.size()) {
          ++mismatches[static_cast<size_t>(t)];
          continue;
        }
        for (size_t i = 0; i < expected.size(); ++i) {
          const double diff = actual[i] - expected[i];
          if (diff > 1e-9 || diff < -1e-9) {
            ++mismatches[static_cast<size_t>(t)];
            break;
          }
        }
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  for (int mismatch : mismatches) {
    EXPECT_EQ(mismatch, 0);
  }
}

TEST_F(DeviceBatcherTest, StopIsIdempotent) {
  supercharm::engine::DeviceBatcher batcher(4, 0);
  batcher.stop();
  batcher.stop();
}

}  // namespace
