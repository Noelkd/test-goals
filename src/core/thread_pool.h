#pragma once
// Work-stealing-ish fork/join pool: caller thread + N-1 workers, dynamic chunks.
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class ThreadPool {
 public:
  using Fn = std::function<void(size_t, size_t, int)>;  // (begin, end, workerId)

  explicit ThreadPool(int threads = 0);  // 0 -> hardware_concurrency
  ~ThreadPool();
  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;

  int size() const { return (int)workers_.size() + 1; }
  static int workerId();  // 0 = calling thread, 1..N-1 = pool workers

  // Runs fn on [0,count) split into chunks of at least `grain` items.
  void run(size_t count, size_t grain, const Fn& fn);

  template <class F>
  void parallelFor(size_t count, size_t grain, F&& f) {
    run(count, grain, [&f](size_t b, size_t e, int w) {
      for (size_t i = b; i < e; ++i) f(i, w);
    });
  }
  template <class F>
  void parallelFor(size_t count, F&& f) {
    parallelFor(count, 1, std::forward<F>(f));
  }

  uint64_t tasksRun() const { return tasksRun_.load(); }

 private:
  void workerLoop(int id);
  void drain(int id);
  void runSerial(size_t count, size_t grain, const Fn& fn);

  std::vector<std::thread> workers_;
  std::mutex runMu_;  // serialises callers of run() (one parallel job per pool at a time)
  std::mutex mu_;  // guards the task hand-off to workers
  std::mutex doneMu_;
  std::condition_variable cv_, doneCv_;
  const Fn* fn_ = nullptr;
  size_t total_ = 0, grain_ = 1;
  struct alignas(64) Cursor {
    std::atomic<size_t> at{0};
    size_t end = 0;
  };
  Cursor next_;                       // chunks for whoever comes first
  std::unique_ptr<Cursor[]> own_;     // or, sticky, a share of them for each thread, who help each other afterwards
  // The job's number, whether it still takes helpers, and how many are at it. The caller works through the job itself and
  // waits only for those who did join in, so a busy computer that lets a worker wait costs the others nothing.
  static constexpr uint64_t kOpen = 1u << 16, kHelpers = kOpen - 1, kJob = kOpen << 1;
  alignas(64) std::atomic<uint64_t> state_{0};
  std::atomic<int> asleep_{0};        // workers that wait on cv_
  std::atomic<bool> stop_{false};
  std::atomic<uint64_t> tasksRun_{0};
};
