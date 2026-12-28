#pragma once
// Smooth random fields for the world generator; the same seed always gives the same field.
#include <cmath>
#include <cstdint>

#include "core/rng.h"

struct Noise {
  uint32_t seed = 1;
  float value(float x, float y) const {
    int xi = (int)std::floor(x), yi = (int)std::floor(y);
    float fx = x - xi, fy = y - yi;
    float u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
    float a = hashFloat(xi, yi, seed), b = hashFloat(xi + 1, yi, seed);
    float c = hashFloat(xi, yi + 1, seed), d = hashFloat(xi + 1, yi + 1, seed);
    return (a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + d * u) * v;
  }
  float fbm(float x, float y, int oct) const {
    float sum = 0, amp = 1, norm = 0;
    for (int i = 0; i < oct; ++i) {
      sum += amp * value(x, y);
      norm += amp;
      x = x * 2.03f + 17.3f;
      y = y * 2.03f + 9.1f;
      amp *= 0.5f;
    }
    return sum / norm;
  }
  float ridged(float x, float y, int oct) const {
    float sum = 0, amp = 1, norm = 0;
    for (int i = 0; i < oct; ++i) {
      float n = value(x, y);
      n = 1.f - std::fabs(2.f * n - 1.f);
      sum += amp * n * n;
      norm += amp;
      x = x * 2.07f + 31.7f;
      y = y * 2.07f + 11.3f;
      amp *= 0.5f;
    }
    return sum / norm;
  }
};

inline float smoothBetween(float e0, float e1, float x) {
  float t = (x - e0) / (e1 - e0);
  t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
  return t * t * (3.f - 2.f * t);
}
