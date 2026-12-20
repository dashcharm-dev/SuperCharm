#include "supercharm/engine/device_batcher.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <iterator>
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
  auto task = std::make_shared<Task>();
  task->model = &model;
  task->rows = std::move(rows);
  task->weights = std::move(weights);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) {
      return {};
    }
    queue_.push_back(task);
  }
  cv_.notify_one();
  std::unique_lock<std::mutex> lock(task->mutex);
  task->cv.wait(lock, [&] { return task->done; });
  if (task->error) {
    std::rethrow_exception(task->error);
  }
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
        cv_.wait_for(
            lock, std::chrono::milliseconds(window_ms_), [&] { return stop_; });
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
          const std::size_t rows = group_tasks[index]->rows.size();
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
            values = model.sample_at_rows(chunk[0]->rows, chunk[0]->weights);
          } else {
            std::vector<double> combined_rows;
            std::vector<double> combined_weights;
            combined_rows.reserve(total_rows);
            std::size_t total_weight_values = 0;
            for (const auto& task : chunk) {
              total_weight_values += task->weights.size();
            }
            combined_weights.reserve(total_weight_values);
            for (const auto& task : chunk) {
              combined_rows.insert(combined_rows.end(),
                                   std::make_move_iterator(task->rows.begin()),
                                   std::make_move_iterator(task->rows.end()));
              combined_weights.insert(
                  combined_weights.end(),
                  std::make_move_iterator(task->weights.begin()),
                  std::make_move_iterator(task->weights.end()));
            }
            values = model.sample_at_rows(combined_rows, combined_weights);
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
          if (!error) {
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
