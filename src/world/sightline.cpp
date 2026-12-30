#include "world/sightline.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr int kBins = 1440;  // directions, a quarter of a degree each
constexpr float kPi = 3.14159265f, kPerBin = 2.f * kPi / (float)kBins;
}  // namespace

void Sightline::setWorld(const World& w) {
  n_ = (w.S + kSquare - 1) / kSquare;
  size_ = w.cell * kSquare;
  atX_ = 1e9f;
  low_.assign((size_t)n_ * n_, 0.f), high_ = low_;
  mark_.assign((size_t)n_ * n_, 0);
  seen_.clear();
  for (int y = 0; y < n_; ++y)
    for (int x = 0; x < n_; ++x) {
      float lo = 1e9f, hi = 0.f;
      for (int cy = y * kSquare - 1; cy <= (y + 1) * kSquare; ++cy)  // the drawn ground goes through the corners between cells
        for (int cx = x * kSquare - 1; cx <= (x + 1) * kSquare; ++cx) lo = std::min(lo, w.hClamp(cx, cy)), hi = std::max(hi, w.hClamp(cx, cy));
      low_[(size_t)y * n_ + x] = std::max(lo, 0.f), high_[(size_t)y * n_ + x] = hi;  // never lower than the sea
    }
}

bool Sightline::look(float x, float height, float y, float reach) {
  if (!n_) return false;
  if (std::fabs(x - atX_) < kStep && std::fabs(y - atY_) < kStep && std::fabs(height - atH_) < kStep && reach == reach_) return false;
  atX_ = x, atY_ = y, atH_ = height, reach_ = reach;
  const float eye = height + kStep;  // from higher up one sees all that one sees from here, and more
  std::fill(mark_.begin(), mark_.end(), (uint8_t)0);
  seen_.clear();
  std::vector<float> horizon((size_t)kBins, -1e9f);
  struct Span { int from, to; float up; };
  std::vector<Span> ring;
  const int ex = (int)std::floor(x / size_), ey = (int)std::floor(y / size_);
  const int far = (int)std::ceil(reach / size_) + 1;
  // Ring by ring: a line of sight never comes back to a ring it has left, so whatever stands in one can only hide the next.
  for (int r = 0; r <= far; ++r) {
    ring.clear();
    for (int sy = std::max(0, ey - r); sy <= std::min(n_ - 1, ey + r); ++sy) {
      const bool edge = std::abs(sy - ey) == r;
      for (int sx = ex - r; sx <= ex + r; sx += edge || !r ? 1 : 2 * r) {
        if (sx < 0 || sx >= n_) continue;
        const float x0 = (float)sx * size_ - x, x1 = x0 + size_, y0 = (float)sy * size_ - y, y1 = y0 + size_;
        const float nx = std::max({x0, -x1, 0.f}), ny = std::max({y0, -y1, 0.f}), near = std::sqrt(nx * nx + ny * ny);
        if (near > reach) continue;
        const size_t i = (size_t)sy * n_ + sx;
        bool visible = r < 2;
        if (!visible) {
          const float mx = std::max(-x0, x1), my = std::max(-y0, y1), away = std::sqrt(mx * mx + my * my);
          const float mid = std::atan2((y0 + y1) * 0.5f, (x0 + x1) * 0.5f);
          float a0 = 0, a1 = 0;  // the corners, from the middle
          for (int k = 0; k < 4; ++k) {
            const float a = std::remainder(std::atan2(k & 2 ? y1 : y0, k & 1 ? x1 : x0) - mid, 2.f * kPi);
            a0 = std::min(a0, a), a1 = std::max(a1, a);
          }
          const float from = (mid + a0 + 4.f * kPi) / kPerBin, to = (mid + a1 + 4.f * kPi) / kPerBin;
          const float top = high_[i] + kTall - eye, up = top / (top > 0.f ? near : away);
          for (int b = (int)from - 1; b <= (int)to + 1 && !visible; ++b) visible = horizon[(size_t)(b % kBins)] < up;
          // every line through this square meets ground at least this high
          const float least = low_[i] - eye;
          ring.push_back({(int)std::ceil(from) + 1, (int)std::floor(to) - 2, least / (least > 0.f ? away : near)});
        }
        if (!visible) continue;
        mark_[i] = 1;
        seen_.push_back({sx, sy, near, high_[i]});
      }
    }
    for (const Span& s : ring)
      for (int b = s.from; b <= s.to; ++b) horizon[(size_t)(b % kBins)] = std::max(horizon[(size_t)(b % kBins)], s.up);
  }
  std::sort(seen_.begin(), seen_.end(), [](const Square& a, const Square& b) { return a.dist < b.dist; });
  return true;
}

bool Sightline::seesAny(float x, float y, float radius) const {
  const int x0 = (int)std::floor((x - radius) / size_), x1 = (int)std::floor((x + radius) / size_), y0 = (int)std::floor((y - radius) / size_), y1 = (int)std::floor((y + radius) / size_);
  for (int sy = y0; sy <= y1; ++sy)
    for (int sx = x0; sx <= x1; ++sx)
      if (sees(sx, sy)) return true;
  return false;
}
