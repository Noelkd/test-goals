#pragma once
// What can be seen through a front door. The windows of the houses are painted on, so the door is the only
// opening between the rooms of a building and everything outside it.
#include <algorithm>
#include <cmath>

#include "world/world.h"

struct Doorway {
  struct P3 { float x, y, z; };

  Doorway(const Building& b, const P3& eye) : eye_(eye) {
    const float w = doorHalf(b) + 0.1f, v = b.d * 0.5f, low = b.floorY - 0.1f, top = b.floorY + 2.25f;  // a hand wider than it is
    const Vec2 p = b.toWorld(-w, v), q = b.toWorld(w, v);
    const P3 c[4] = {{p.x, low, p.y}, {q.x, low, q.y}, {q.x, top, q.y}, {p.x, top, p.y}};
    mid_ = {(p.x + q.x) * 0.5f, (low + top) * 0.5f, (p.y + q.y) * 0.5f};
    reach_ = std::hypot(w, (top - low) * 0.5f);
    ahead_ = b.toLocal(eye.x, eye.z).y - v;
    if (std::fabs(ahead_) < 0.3f) return;  // on the threshold: everything may be in sight
    // the four planes through the eye and the sides of the door
    for (int i = 0; i < 4; ++i) {
      const P3 a = from(c[i]), d = from(c[(i + 1) & 3]), m = from(mid_);
      P3 n{a.y * d.z - a.z * d.y, a.z * d.x - a.x * d.z, a.x * d.y - a.y * d.x};
      const float len = std::sqrt(dot(n, n));
      if (len < 1e-4f) continue;
      const float s = (dot(n, m) < 0.f ? -1.f : 1.f) / len;
      side_[i] = {n.x * s, n.y * s, n.z * s};
    }
  }

  // Whether the eye is on the street side, where it can look in.
  bool looksIn() const { return ahead_ > -0.3f; }
  // Whether a ball, or its way along `move`, may be in sight through the door or in the doorway itself. Never wrongly false.
  bool shows(const P3& at, float r, const P3& move = {0, 0, 0}) const {
    const P3 a = from(at), b{a.x + move.x, a.y + move.y, a.z + move.z};
    for (const P3& n : side_)
      if (std::max(dot(n, a), dot(n, b)) < -r) return false;
    return true;
  }
  bool touches(const P3& at, float r) const {
    const float dx = at.x - mid_.x, dy = at.y - mid_.y, dz = at.z - mid_.z, d = r + reach_;
    return dx * dx + dy * dy + dz * dz < d * d;
  }

 private:
  static float dot(const P3& a, const P3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
  P3 from(const P3& p) const { return {p.x - eye_.x, p.y - eye_.y, p.z - eye_.z}; }
  P3 eye_, mid_{};
  P3 side_[4] = {};  // pointing inwards; zero: lets everything pass
  float reach_ = 0, ahead_ = 0;
};
