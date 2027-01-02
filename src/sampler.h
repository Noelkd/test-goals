#pragma once
// A sampling profiler for Windows: where the main thread is, once a millisecond. Only with -DPAGEANT_SAMPLE.
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>
struct Sampler {
  std::vector<uint64_t> at; std::atomic<bool> stop{false}; HANDLE h; std::thread t;
  Sampler() {
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h, 0, FALSE, DUPLICATE_SAME_ACCESS);
    at.reserve(4000000);
    t = std::thread([this] {
      const uint64_t base = (uint64_t)GetModuleHandle(nullptr);
      while (!stop) {
        { static const int ok = (timeBeginPeriod(1), 0); (void)ok; Sleep(1); }
        if (SuspendThread(h) == (DWORD)-1) continue;
        CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
        uint64_t ip = GetThreadContext(h, &c) ? c.Rip - base : 0;
        ResumeThread(h);
        at.push_back(ip);
      }
    });
  }
  void dump(const char* f) { stop = true; t.join(); FILE* o = std::fopen(f, "w"); for (uint64_t a : at) std::fprintf(o, "0x%llx\n", (unsigned long long)a + 0x140000000ULL); std::fclose(o); }
};
