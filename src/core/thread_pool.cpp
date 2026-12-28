#include "core/thread_pool.h"

#include <algorithm>

namespace {
thread_local int tlsWorkerId = 0;
thread_local int tlsNest = 0;  // >0 while this thread is already inside a parallel job
}

ThreadPool::ThreadPool(int threads) {
  if (threads <= 0) threads = (int)std::thread::hardware_concurrency();
  if (threads < 1) threads = 1;
  for (int i = 1; i < threads; ++i) workers_.emplace_back([this, i] { workerLoop(i); });
}

ThreadPool::~ThreadPool() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    stop_ = true;
    ++gen_;
  }
  cv_.notify_all();
  for (auto& t : workers_) t.join();
}

int ThreadPool::workerId() { return tlsWorkerId; }

void ThreadPool::drain(int id) {
  const Fn& fn = *fn_;
  for (;;) {
    size_t b = next_.fetch_add(grain_);
    if (b >= total_) break;
    size_t e = std::min(total_, b + grain_);
    fn(b, e, id);
  }
}

void ThreadPool::workerLoop(int id) {
  tlsWorkerId = id;
  uint64_t seen = 0;
  std::unique_lock<std::mutex> lk(mu_);
  for (;;) {
    cv_.wait(lk, [&] { return gen_ != seen || stop_; });
    if (stop_) return;
    seen = gen_;
    lk.unlock();
    drain(id);
    if (remaining_.fetch_sub(1) == 1) {
      std::lock_guard<std::mutex> dlk(doneMu_);
      doneCv_.notify_one();
    }
    lk.lock();
  }
}

void ThreadPool::runSerial(size_t count, size_t grain, const Fn& fn) {
  for (size_t b = 0; b < count; b += grain) fn(b, std::min(count, b + grain), 0);
  tasksRun_.fetch_add(1);
}

void ThreadPool::run(size_t count, size_t grain, const Fn& fn) {
  if (count == 0) return;
  grain = std::max<size_t>(1, grain);
  if (workers_.empty() || count <= grain || tlsWorkerId != 0 || tlsNest > 0) {
    // Serial fallback: nested parallel calls or tiny jobs.
    runSerial(count, grain, fn);
    return;
  }
  std::lock_guard<std::mutex> runLk(runMu_);
  {
    std::lock_guard<std::mutex> lk(mu_);
    fn_ = &fn;
    total_ = count;
    grain_ = grain;
    next_.store(0);
    remaining_.store((int)workers_.size());
    ++gen_;
  }
  cv_.notify_all();
  ++tlsNest;
  drain(0);
  {
    std::unique_lock<std::mutex> dlk(doneMu_);
    doneCv_.wait(dlk, [&] { return remaining_.load() == 0; });
  }
  --tlsNest;
  fn_ = nullptr;
  tasksRun_.fetch_add(1);
}
