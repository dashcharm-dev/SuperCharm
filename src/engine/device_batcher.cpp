#include "supercharm/engine/device_batcher.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace supercharm::engine {

DeviceBatcher::DeviceBatcher(std::size_t max_rows, int window_ms)
    : max_rows_(std::max<std::size_t>(1, max_rows)),
      window_ms_(std::max(0, window_ms)) {
  worker_ = std::thread([this] { run(); });
}

DeviceBatcher::~DeviceBatcher() {
  stop();
  if (worker_.joinable()) {
    worker_.join();
  }
}

void DeviceBatcher::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  cv_.notify_all();
}

std::vector<double> DeviceBatcher::evaluate(const TimbreModel& model,
                                            std::vector<double> rows,
                                            std::vector<double> weights) {
  const auto width = static_cast<size_t>(model.info().cols);
  if (!width || weights.size() / width != rows.size() ||
      weights.size() % width) {
    throw std::invalid_argument(
        "got " + std::to_string(weights.size()) + " weights, expected " +
        std::to_string(rows.size()) + " rows of " + std::to_string(width));
  }
  ins::RowDotBatch<double> batch(model.stored_bands());
  batch.reserve(rows.size(), rows.size() * batch.width());
  for (size_t i = 0; i < rows.size(); ++i) {
    batch.append(rows[i], 0, weights.data() + i * width, batch.width());
  }
  return evaluate(model, batch);
}

std::vector<double> DeviceBatcher::evaluate(
    const TimbreModel& model, const ins::RowDotBatch<double>& batch) {
  return submit(model, batch).get();
}

DeviceBatcher::Pending DeviceBatcher::submit(
    const TimbreModel& model, const ins::RowDotBatch<double>& batch) {
  // A full CPU batch cannot merge. Keep its freshly packed weights local.
  if (batch.size() >= max_rows_ && model.place().is_cpu()) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (stop_) return Pending(std::vector<double>{});
    }
    return Pending(model.sample_batch(batch));
  }
  auto task = std::make_shared<Task>();
  task->model = &model;
  task->batch = &batch;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) {
      return Pending(std::vector<double>{});
    }
    queue_.push_back(task);
  }
  cv_.notify_one();
  return Pending(std::move(task));
}

void DeviceBatcher::Pending::wait() const {
  std::unique_lock<std::mutex> lock(task_->mutex);
  task_->cv.wait(lock, [&] { return task_->done; });
}

DeviceBatcher::Pending::~Pending() {
  if (task_) wait();
}

std::vector<double> DeviceBatcher::Pending::get() {
  if (!task_) return std::move(ready_);
  wait();
  auto task = std::move(task_);
  if (task->error) std::rethrow_exception(task->error);
  return std::move(task->result);
}

void DeviceBatcher::run() {
  for (;;) {
    std::vector<std::shared_ptr<Task>> tasks;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [&] { return stop_ || !queue_.empty(); });
      if (stop_ && queue_.empty()) {
        return;
      }
      if (window_ms_ > 0 && !stop_) {
        // A full task cannot merge with another submission. Wake immediately
        // even if it arrives while smaller tasks are waiting for peers.
        cv_.wait_for(lock, std::chrono::milliseconds(window_ms_), [&] {
          return stop_ ||
                 std::any_of(
                     queue_.begin(), queue_.end(), [&](const auto& task) {
                       return task->batch->size() >= max_rows_;
                     });
        });
      }
      while (!queue_.empty()) {
        tasks.push_back(queue_.front());
        queue_.pop_front();
      }
    }
    if (tasks.empty()) {
      continue;
    }
    std::map<const TimbreModel*, std::vector<std::shared_ptr<Task>>> groups;
    for (auto& task : tasks) {
      groups[task->model].push_back(std::move(task));
    }
    for (auto& group : groups) {
      const TimbreModel& model = *group.first;
      std::vector<std::shared_ptr<Task>>& group_tasks = group.second;
      std::size_t index = 0;
      while (index < group_tasks.size()) {
        std::vector<std::shared_ptr<Task>> chunk;
        std::vector<std::size_t> row_counts;
        std::size_t total_rows = 0;
        while (index < group_tasks.size()) {
          const std::size_t rows = group_tasks[index]->batch->size();
          if (!chunk.empty() && total_rows + rows > max_rows_) {
            break;
          }
          chunk.push_back(group_tasks[index]);
          row_counts.push_back(rows);
          total_rows += rows;
          ++index;
        }
        std::vector<double> values;
        std::exception_ptr error;
        try {
          if (chunk.size() == 1) {
            values = model.sample_batch(*chunk[0]->batch);
          } else {
            ins::RowDotBatch<double> combined(model.stored_bands());
            std::size_t total_weight_values = 0;
            for (const auto& task : chunk) {
              total_weight_values += task->batch->weight_count();
            }
            combined.reserve(total_rows, total_weight_values);
            for (const auto& task : chunk) {
              combined.extend(*task->batch);
            }
            values = model.sample_batch(combined);
          }
          if (values.size() != total_rows) {
            throw std::runtime_error("timbre response evaluator returned " +
                                     std::to_string(values.size()) +
                                     " values for " +
                                     std::to_string(total_rows) + " rows");
          }
        } catch (...) {
          values.clear();
          error = std::current_exception();
        }
        std::size_t offset = 0;
        for (std::size_t i = 0; i < chunk.size(); ++i) {
          const std::size_t row_count = row_counts[i];
          if (!error && chunk.size() == 1) {
            chunk[i]->result = std::move(values);
          } else if (!error) {
            chunk[i]->result.assign(
                values.begin() + static_cast<std::ptrdiff_t>(offset),
                values.begin() +
                    static_cast<std::ptrdiff_t>(offset + row_count));
          }
          offset += row_count;
          {
            std::lock_guard<std::mutex> lock(chunk[i]->mutex);
            chunk[i]->error = error;
            chunk[i]->done = true;
          }
          chunk[i]->cv.notify_all();
        }
      }
    }
  }
}

}  // namespace supercharm::engine
