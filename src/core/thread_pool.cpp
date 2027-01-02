#include "core/thread_pool.h"

#include <algorithm>
#include <chrono>

#include "core/tune.h"
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

namespace {
thread_local int tlsWorkerId = 0;
thread_local int tlsNest = 0;  // >0 while this thread is already inside a parallel job

inline void breathe() {
#if defined(__x86_64__) || defined(_M_X64)
  _mm_pause();
#else
  std::this_thread::yield();
#endif
}
// Waits awake until done() or the time is up. True if done.
template <class F>
bool spinUntil(F&& done) {
  static const auto kLong = std::chrono::microseconds(tune::number("PAGEANT_SPIN_US", 200));
  const auto t = std::chrono::steady_clock::now();
  for (;;) {
    for (int i = 0; i < 32; ++i) {
      if (done()) return true;
      breathe();
    }
    if (std::chrono::steady_clock::now() - t > kLong) return done();
  }
}
}

ThreadPool::ThreadPool(int threads) {
  if (threads <= 0) threads = (int)std::thread::hardware_concurrency();
  if (threads < 1) threads = 1;
  own_ = std::make_unique<Cursor[]>((size_t)threads);
  for (int i = 1; i < threads; ++i) workers_.emplace_back([this, i] { workerLoop(i); });
}

ThreadPool::~ThreadPool() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  for (auto& t : workers_) t.join();
}

int ThreadPool::workerId() { return tlsWorkerId; }

void ThreadPool::drain(int id) {
  const Fn& fn = *fn_;
  auto from = [&](Cursor& c) {
    while (c.at.load(std::memory_order_relaxed) < c.end) {
      const size_t b = c.at.fetch_add(grain_);
      if (b >= c.end) break;
      fn(b, std::min(c.end, b + grain_), id);
    }
  };
  if (!tune::sticky) return from(next_);
  const int n = size();
  for (int k = 0; k < n; ++k) from(own_[(size_t)((id + k) % n)]);
}

void ThreadPool::workerLoop(int id) {
  tlsWorkerId = id;
  uint64_t seen = 0;
  for (;;) {
    auto called = [&] { return state_.load() / kJob != seen || stop_.load(); };
    if (!tune::spin || !spinUntil(called)) {
      std::unique_lock<std::mutex> lk(mu_);
      ++asleep_;
      cv_.wait(lk, called);
      --asleep_;
    }
    if (stop_) return;
    uint64_t now = state_.load();
    seen = now / kJob;
    bool in = false;
    while (!in && (now & kOpen) && now / kJob == seen) in = state_.compare_exchange_weak(now, now + 1);
    if (!in) continue;  // done without this one
    drain(id);
    if (((state_.fetch_sub(1) - 1) & (kOpen | kHelpers)) == 0 && !tune::spin) {
      std::lock_guard<std::mutex> dlk(doneMu_);
      doneCv_.notify_one();
    }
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
  bool wake = true;
  {
    // Everybody has checked out of the last job (nobody was at it any more, and it was closed), so nobody reads these now.
    fn_ = &fn;
    total_ = count;
    grain_ = grain;
    if (tune::sticky) {
      const size_t n = (size_t)size(), chunks = (count + grain - 1) / grain;
      for (size_t i = 0; i < n; ++i) own_[i].end = std::min(count, chunks * (i + 1) / n * grain), own_[i].at.store(chunks * i / n * grain);
    } else {
      next_.end = count, next_.at.store(0);
    }
    const uint64_t job = (state_.load() / kJob + 1) * kJob + kOpen;
    if (tune::spin) {
      state_.store(job);
      // Whoever goes to sleep counts themselves before looking at state_ once more, under mu_: either they see it, or they are seen here.
      wake = asleep_.load() > 0;
      if (wake) std::lock_guard<std::mutex> lk(mu_);
    } else {
      std::lock_guard<std::mutex> lk(mu_);
      state_.store(job);
    }
  }
  if (wake) cv_.notify_all();
  ++tlsNest;
  drain(0);
  state_.fetch_and(~kOpen);
  auto left = [&] { return (state_.load() & kHelpers) == 0; };
  if (tune::spin) {
    while (!spinUntil(left)) std::this_thread::yield();
  } else {
    std::unique_lock<std::mutex> dlk(doneMu_);
    doneCv_.wait(dlk, left);
  }
  --tlsNest;
  fn_ = nullptr;
  tasksRun_.fetch_add(1);
}
