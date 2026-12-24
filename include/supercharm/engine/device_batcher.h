#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "supercharm/engine/timbre_model.h"

namespace supercharm::engine {

// Serializes timbre-response evaluation for one device and merges batches
// submitted by concurrent synthesis requests into larger sample_at_rows calls.
class DeviceBatcher {
  struct Task;

 public:
  // Borrows the model and batch until get() or destruction, including
  // exception unwinding. Moving transfers the obligation to wait.
  class Pending {
   public:
    explicit Pending(std::vector<double> ready) : ready_(std::move(ready)) {}
    Pending(Pending&&) noexcept = default;
    ~Pending();
    std::vector<double> get();

   private:
    friend class DeviceBatcher;
    explicit Pending(std::shared_ptr<Task> task) : task_(std::move(task)) {}
    void wait() const;
    std::shared_ptr<Task> task_;
    std::vector<double> ready_;
  };

  // Keep both arguments alive and unchanged until the handle completes.
  [[nodiscard]] Pending submit(const TimbreModel& model,
                               const ins::RowDotBatch<double>& batch);

  Pending submit(const TimbreModel&&, const ins::RowDotBatch<double>&) = delete;
  Pending submit(const TimbreModel&, const ins::RowDotBatch<double>&&) = delete;

  explicit DeviceBatcher(std::size_t max_rows = 2048, int window_ms = 1);
  ~DeviceBatcher();
  DeviceBatcher(const DeviceBatcher&) = delete;
  DeviceBatcher& operator=(const DeviceBatcher&) = delete;

  std::vector<double> evaluate(const TimbreModel& model,
                               std::vector<double> rows,
                               std::vector<double> weights);

  std::vector<double> evaluate(const TimbreModel& model,
                               const ins::RowDotBatch<double>& batch);
  void stop();

 private:
  struct Task {
    const TimbreModel* model = nullptr;
    // The pending handle keeps the caller from recycling this batch early.
    const ins::RowDotBatch<double>* batch = nullptr;
    std::vector<double> result;
    std::exception_ptr error;
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
  };

  void run();

  std::size_t max_rows_ = 2048;
  int window_ms_ = 1;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<std::shared_ptr<Task>> queue_;
  std::thread worker_;
  bool stop_ = false;
};

}  // namespace supercharm::engine
