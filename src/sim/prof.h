#pragma once
// PROF("name", call): adds up the time a step takes, only when built with -DPAGEANT_PROF.
#ifdef PAGEANT_PROF
#include <chrono>
#include <cstdio>
namespace prof {
struct Slot { const char* name; double ns = 0; long n = 0; Slot* next; static inline Slot* head = nullptr; explicit Slot(const char* k) : name(k), next(head) { head = this; } };
struct Timer { Slot& s; std::chrono::steady_clock::time_point t = std::chrono::steady_clock::now(); ~Timer() { s.ns += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t).count(), ++s.n; } };
}
#define PROF(k, ...) do { static prof::Slot slot_(k); prof::Timer timer_{slot_}; __VA_ARGS__; } while (0)
#define PROF_REPORT() do { for (auto* s = prof::Slot::head; s; s = s->next) std::printf("%10.1f us/min %9.0f ms %8ld  %s\n", s->ns / 1e3 / (days * 1440.0), s->ns / 1e6, s->n, s->name); } while (0)
#else
#define PROF(k, ...) do { __VA_ARGS__; } while (0)
#define PROF_REPORT() do {} while (0)
#endif
