#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "insight/init.h"
#include "supercharm/engine/device_batcher.h"
#include "supercharm/engine/timbre_model.h"
#include "tests/insight_test_runtime.h"

namespace {

using supercharm::test_support::ensure_insight_initialized;

constexpr int kModelCols = 1000;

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
  std::memcpy(&bits, &value, sizeof(bits));
  unsigned char bytes[8];
  for (int i = 0; i < 8; ++i) {
    bytes[i] = static_cast<unsigned char>((bits >> (8 * i)) & 0xffU);
  }
  stream.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
}

std::filesystem::path write_valid_model_source() {
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
                                     "supercharm_device_batcher_test.bin";
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  write_u32_be(stream, 1);
  write_u32_be(stream, 0x54);
  write_u32_be(stream, 64);
  write_u32_be(stream, 8);
  for (int i = 0; i < 8; ++i) {
    write_f64_le(stream, 0.0);
  }
  write_u32_be(stream, 3);
  const double phases[3] = {0.0, 1.5707963267948966, 3.1415926535897932};
  const double amplitudes[3] = {0.5, 1.0, 2.0};
  for (int i = 0; i < 3; ++i) {
    write_f64_le(stream, phases[i]);
    write_f64_le(stream, amplitudes[i]);
  }
  write_u32_be(stream, 3);
  const double control_frequencies[3] = {8.0, 16.0, 24.0};
  const double control_amplitudes[3] = {1.0, 2.0, 1.0};
  for (int i = 0; i < 3; ++i) {
    write_f64_le(stream, control_frequencies[i]);
    write_f64_le(stream, control_amplitudes[i]);
  }
  return path;
}

class DeviceBatcherTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ensure_insight_initialized();
    model_path_ = write_valid_model_source();
    model_.emplace(supercharm::engine::TimbreModel::from_fricative_source(
        model_path_.string(), ins::CPUPlace()));
  }

  void TearDown() override {
    std::error_code error;
    std::filesystem::remove(model_path_, error);
  }

  std::filesystem::path model_path_;
  std::optional<supercharm::engine::TimbreModel> model_;
};

TEST_F(DeviceBatcherTest, FullBatchSkipsLongMergeWindow) {
  supercharm::engine::DeviceBatcher batcher(4, 5000);
  const std::vector<double> rows{0, 1, 2, 3};
  const std::vector<double> weights(rows.size() * kModelCols, 0.25);
  const auto expected = model_->sample_at_rows(rows, weights);
  const auto start = std::chrono::steady_clock::now();
  const auto actual = batcher.evaluate(*model_, rows, weights);
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(2));
  EXPECT_EQ(actual, expected);
}

TEST_F(DeviceBatcherTest, MatchesDirectSamplingAcrossChunks) {
  supercharm::engine::DeviceBatcher batcher(4, 1);
  for (int task = 0; task < 10; ++task) {
    const int row_count = task % 5 + 1;
    std::vector<double> rows(static_cast<size_t>(row_count));
    std::vector<double> weights(static_cast<size_t>(row_count) * kModelCols);
    for (int i = 0; i < row_count; ++i) {
      rows[static_cast<size_t>(i)] = 3.5 * task + 1.25 * i;
      for (int b = 0; b < kModelCols; ++b) {
        weights[static_cast<size_t>(i) * kModelCols + static_cast<size_t>(b)] =
            ((task * 7 + i * 3 + b) % 23) * 0.01;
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
      input.weights.resize(static_cast<size_t>(row_count) * kModelCols);
      for (int i = 0; i < row_count; ++i) {
        input.rows[static_cast<size_t>(i)] = 0.75 * (t * 31 + k * 7 + i);
        for (int b = 0; b < kModelCols; ++b) {
          input.weights[static_cast<size_t>(i) * kModelCols +
                        static_cast<size_t>(b)] = ((t + i * 3 + b) % 19) * 0.01;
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
      input.weights.resize(static_cast<size_t>(row_count) * kModelCols);
      for (int i = 0; i < row_count; ++i) {
        input.rows[static_cast<size_t>(i)] = 0.75 * (t * 31 + k * 7 + i);
        for (int b = 0; b < kModelCols; ++b) {
          input.weights[static_cast<size_t>(i) * kModelCols +
                        static_cast<size_t>(b)] = ((t + i * 3 + b) % 17) * 0.01;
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
        std::vector<double> weights(static_cast<size_t>(row_count) *
                                    kModelCols);
        for (int i = 0; i < row_count; ++i) {
          rows[static_cast<size_t>(i)] = 0.75 * (t * 31 + k * 7 + i);
          for (int b = 0; b < kModelCols; ++b) {
            weights[static_cast<size_t>(i) * kModelCols +
                    static_cast<size_t>(b)] = ((t + i * 3 + b) % 13) * 0.01;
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

TEST_F(DeviceBatcherTest, PendingBatchesSurviveStopAndCanBeReadInReverse) {
  supercharm::engine::DeviceBatcher batcher(8, 5);
  ins::RowDotBatch<double> a(model_->stored_bands());
  ins::RowDotBatch<double> b(model_->stored_bands());
  const double weight = 0.75;
  a.append(1.25, 0, &weight, 1);
  b.append(2.5, 0, &weight, 1);
  b.repeat(3.5);
  auto first = batcher.submit(*model_, a);
  auto second = batcher.submit(*model_, b);
  batcher.stop();
  EXPECT_EQ(second.get(), model_->sample_batch(b));
  EXPECT_EQ(first.get(), model_->sample_batch(a));
  EXPECT_TRUE(batcher.submit(*model_, a).get().empty());
}

TEST_F(DeviceBatcherTest, PendingWaitsBeforeBorrowedBufferIsReused) {
  supercharm::engine::DeviceBatcher batcher(8, 1);
  ins::RowDotBatch<double> batch(model_->stored_bands());
  const double weight = 0.75;
  batch.append(0.5, 0, &weight, 1);
  {
    auto pending = batcher.submit(*model_, batch);
    auto moved = std::move(pending);
  }
  batch.clear();
  batch.append(3.5, 0, &weight, 1);
  EXPECT_EQ(batcher.submit(*model_, batch).get(), model_->sample_batch(batch));
}

TEST_F(DeviceBatcherTest, StopIsIdempotent) {
  supercharm::engine::DeviceBatcher batcher(4, 0);
  batcher.stop();
  batcher.stop();
  const std::vector<double> rows(4, 1.0);
  const std::vector<double> weights(4 * kModelCols, 1.0);
  EXPECT_TRUE(batcher.evaluate(*model_, rows, weights).empty());
}

TEST_F(DeviceBatcherTest, PropagatesSamplingErrorsAndStaysUsable) {
  supercharm::engine::DeviceBatcher batcher(8, 0);
  const std::vector<double> rows = {1.0};
  const std::vector<double> bad_weights(static_cast<size_t>(kModelCols + 1),
                                        0.0);
  EXPECT_THROW(batcher.evaluate(*model_, rows, bad_weights),
               std::invalid_argument);
  const std::vector<double> weights(static_cast<size_t>(kModelCols), 0.0);
  const std::vector<double> actual = batcher.evaluate(*model_, rows, weights);
  ASSERT_EQ(actual.size(), 1u);
  const std::vector<double> expected = model_->sample_at_rows(rows, weights);
  ASSERT_EQ(expected.size(), 1u);
  EXPECT_NEAR(actual[0], expected[0], 1e-12);
}

}  // namespace
