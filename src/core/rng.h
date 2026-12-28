#pragma once
// xoshiro256** PRNG + splitmix64 seeding. Deterministic across platforms.
#include <cmath>
#include <cstdint>
#include <vector>

struct Rng {
  uint64_t s[4] = {0x9E3779B97F4A7C15ULL, 0xBF58476D1CE4E5B9ULL, 0x94D049BB133111EBULL, 0xD6E8FEB86659FD93ULL};

  static uint64_t splitmix(uint64_t& x) {
    uint64_t z = (x += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
  }
  static Rng fromSeed(uint64_t seed, uint64_t stream = 0) {
    Rng r;
    uint64_t x = seed ^ (stream * 0x9E3779B97F4A7C15ULL + 0x1234567ULL);
    for (int i = 0; i < 4; ++i) r.s[i] = splitmix(x);
    return r;
  }
  static uint64_t rotl(uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }
  uint64_t next() {
    uint64_t result = rotl(s[1] * 5, 7) * 9;
    uint64_t t = s[1] << 17;
    s[2] ^= s[0];
    s[3] ^= s[1];
    s[1] ^= s[2];
    s[0] ^= s[3];
    s[2] ^= t;
    s[3] = rotl(s[3], 45);
    return result;
  }
  double unit() { return (double)(next() >> 11) * (1.0 / 9007199254740992.0); }  // [0,1)
  float f() { return (float)unit(); }
  float range(float a, float b) { return a + (b - a) * f(); }
  int irange(int a, int b) { return b <= a ? a : a + (int)(next() % (uint64_t)(b - a + 1)); }  // inclusive
  bool chance(float p) { return f() < p; }
  template <class T>
  const T& pick(const std::vector<T>& v) { return v[(size_t)(next() % v.size())]; }
};

// Stateless integer hash (for deterministic spatial jitter etc.)
inline uint64_t hash64(uint64_t x) {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31);
}
inline uint64_t hash2(int x, int y, uint64_t seed) { return hash64((uint64_t)(uint32_t)x * 0x100000001B3ULL ^ ((uint64_t)(uint32_t)y << 32) ^ seed); }
inline float hashFloat(int x, int y, uint64_t seed) { return (float)((hash2(x, y, seed) >> 40) * (1.0 / 16777216.0)); }
