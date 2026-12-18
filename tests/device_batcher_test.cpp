#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "insight/init.h"
#include "supercharm/engine/compact_timbre_model.h"
#include "supercharm/engine/device_batcher.h"

namespace {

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

std::filesystem::path write_synthetic_model() {
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
                                     "supercharm_device_batcher_test.sctm";
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  const char magic[8] = {'S', 'C', 'T', 'M', '0', '0', '0', '3'};
  stream.write(magic, sizeof(magic));
  write_u32(stream, 3);
  char dtype[16] = {};
  std::memcpy(dtype, "float32", 7);
  stream.write(dtype, sizeof(dtype));
  write_u64(stream, 8);
  write_u64(stream, 3);
  write_u64(stream, 3);
  write_u64(stream, 2);
  write_u64(stream, 4);
  write_u64(stream, 2);
  write_f64(stream, 80.0);
  write_f64(stream, 0.01);
  write_f64(stream, 0.05);
  write_u32(stream, 0);
  write_u32(stream, 2);
  write_f64(stream, 0.0);
  write_f64(stream, 16.0);
  for (float value : {1.0f, 0.5f, -0.25f, 0.75f}) {
    write_f32(stream, value);
  }
  for (float value : {0.0f, 0.25f, 1.0f, -0.5f}) {
    write_f32(stream, value);
  }
  return path;
}

class DeviceBatcherTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ensure_insight_initialized();
    model_path_ = write_synthetic_model();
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

TEST_F(DeviceBatcherTest, MatchesDirectSamplingAcrossChunks) {
  supercharm::engine::DeviceBatcher batcher(4, 1);
  std::vector<double> all_rows;
  std::vector<double> all_weights;
  for (int task = 0; task < 10; ++task) {
    const int row_count = task % 5 + 1;
    std::vector<double> rows(static_cast<size_t>(row_count));
    std::vector<double> weights(static_cast<size_t>(row_count) * 3);
    for (int i = 0; i < row_count; ++i) {
      rows[static_cast<size_t>(i)] = 3.5 * task + 1.25 * i;
      for (int b = 0; b < 3; ++b) {
        weights[static_cast<size_t>(i) * 3 + static_cast<size_t>(b)] =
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
      input.weights.resize(static_cast<size_t>(row_count) * 3);
      for (int i = 0; i < row_count; ++i) {
        input.rows[static_cast<size_t>(i)] = 0.75 * (t * 31 + k * 7 + i);
        for (int b = 0; b < 3; ++b) {
          input.weights[static_cast<size_t>(i) * 3 + static_cast<size_t>(b)] =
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

TEST_F(DeviceBatcherTest, DirectConcurrentSamplingMatchesSequential) {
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
      input.weights.resize(static_cast<size_t>(row_count) * 3);
      for (int i = 0; i < row_count; ++i) {
        input.rows[static_cast<size_t>(i)] = 0.75 * (t * 31 + k * 7 + i);
        for (int b = 0; b < 3; ++b) {
          input.weights[static_cast<size_t>(i) * 3 + static_cast<size_t>(b)] =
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
            model_->sample_at_rows(input.rows, input.weights);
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
        std::vector<double> weights(static_cast<size_t>(row_count) * 3);
        for (int i = 0; i < row_count; ++i) {
          rows[static_cast<size_t>(i)] = 0.75 * (t * 31 + k * 7 + i);
          for (int b = 0; b < 3; ++b) {
            weights[static_cast<size_t>(i) * 3 + static_cast<size_t>(b)] =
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
