#include "world/caves.h"

#include <algorithm>
#include <cmath>
#include <queue>

#include "core/rng.h"
#include "world/world.h"

namespace {

struct Near { float d, t; };  // distance to a link's middle line, and how far along it
Near nearLine(const Cave::Node& a, const Cave::Node& b, float x, float y) {
  const float ex = b.x - a.x, ey = b.y - a.y, l2 = ex * ex + ey * ey;
  const float t = l2 > 1e-6f ? std::clamp(((x - a.x) * ex + (y - a.y) * ey) / l2, 0.f, 1.f) : 0.f;
  const float dx = x - a.x - ex * t, dy = y - a.y - ey * t;
  return {std::sqrt(dx * dx + dy * dy), t};
}
float mixf(float a, float b, float t) { return a + (b - a) * t; }
// A passage widens into a chamber only close to it.
float widening(float t, float ra, float rb) { return ra < rb ? t * t * t : 1.f - (1.f - t) * (1.f - t) * (1.f - t); }

}  // namespace

Cave::Spot Cave::at(float x, float y) const {
  Spot s;
  float sum = 0, floor = 0, way = 0, best = 1e9f, bestFloor = 0;
  for (const Link& l : links) {
    const Node &a = nodes[(size_t)l.a], &b = nodes[(size_t)l.b];
    const Near n = nearLine(a, b, x, y);
    const float r = mixf(a.r, b.r, widening(n.t, a.r, b.r)), f = mixf(a.floor, b.floor, n.t), w = mixf(a.way, b.way, n.t), gap = r - n.d;
    if (gap > s.gap) s.gap = gap;
    if (n.d / r < best) best = n.d / r, bestFloor = f, s.way = w;
    if (gap <= 0.f) continue;
    const float q = n.d / r, top = f + mixf(a.high, b.high, widening(n.t, a.r, b.r)) * std::cbrt(1.f - q * q * q);
    s.roof = s.in ? std::max(s.roof, top) : top;
    s.in = true;
    const float k = gap * gap;  // where passages meet, their floors run into each other
    sum += k, floor += f * k, way += w * k;
  }
  s.floor = sum > 0.f ? floor / sum : bestFloor;
  if (sum > 0.f) s.way = way / sum;
  if (!s.in) s.roof = s.floor;
  return s;
}

float Cave::hollow(float x, float h, float y) const {
  float best = -1e9f;
  for (const Link& l : links) {
    const Node &a = nodes[(size_t)l.a], &b = nodes[(size_t)l.b];
    const Near n = nearLine(a, b, x, y);
    const float k = widening(n.t, a.r, b.r), q = n.d / mixf(a.r, b.r, k), v = std::max(0.f, h - mixf(a.floor, b.floor, n.t)) / mixf(a.high, b.high, k);
    best = std::max(best, 1.f - std::cbrt(q * q * q + v * v * v));
  }
  return best;
}

namespace caves {

namespace {

// GUESS: how many caves, how large, and how steep a slope they open in; to be tuned by playing.
constexpr float kApart = 1100.f;       // metres between two mouths
constexpr float kLeastSlope = 0.58f, kMostSlope = 0.98f;  // of the hillside at a mouth
constexpr float kClimb = 0.9f;        // steeper ground is not counted as a way to a mouth

struct Digger {
  const World& w;
  Rng r;
  Cave c;

  // Is there enough rock over a passage or chamber, and enough rock between it and the others?
  bool fits(const Cave::Node& a, const Cave::Node& b, int from) const {
    const float len = std::hypot(b.x - a.x, b.y - a.y);
    for (float s = 0.f; s <= len + b.r; s += 3.f) {
      const float t = std::min(1.f, s / len), r0 = std::max(a.r * (1.f - t), t > 0.6f ? b.r : 2.5f), high = std::max(3.2f, t > 0.6f ? b.high : 0.f);
      const float ux = (b.x - a.x) / len, uy = (b.y - a.y) / len;
      for (int side = -1; side <= 1; ++side) {
        const float x = a.x + ux * s - uy * r0 * (float)side, y = a.y + uy * s + ux * r0 * (float)side;
        if (w.surfaceAt(x, y) < mixf(a.floor, b.floor, t) + high + 2.5f) return false;
      }
    }
    for (const Cave::Link& l : c.links) {
      if (l.a == from || l.b == from) continue;
      const Cave::Node &p = c.nodes[(size_t)l.a], &q = c.nodes[(size_t)l.b];
      for (float t = 0.f; t <= 1.f; t += 0.1f) {
        const float x = mixf(a.x, b.x, t), y = mixf(a.y, b.y, t);
        if (t < 0.15f) continue;
        if (nearLine(p, q, x, y).d < std::max(p.r, q.r) + b.r + 3.f) return false;
      }
    }
    // not back out past the mouth
    return (b.x - c.mouthX) * c.dirX + (b.y - c.mouthY) * c.dirY > b.r + 5.f;
  }

  bool grow(int from, float heading, bool chamber, int* made, float* turned) {
    const Cave::Node a = c.nodes[(size_t)from];
    for (int t = 0; t < 14; ++t) {
      Cave::Node b;
      const float ang = heading + r.range(-0.9f, 0.9f) * (t < 7 ? 1.f : 1.8f);
      b.r = chamber ? r.range(5.5f, 10.f) : r.range(1.9f, 2.7f);
      b.high = chamber ? r.range(5.f, 8.5f) : r.range(3.1f, 3.9f);
      const float len = a.r + b.r + r.range(8.f, 17.f);
      b.x = a.x + std::cos(ang) * len, b.y = a.y + std::sin(ang) * len;
      b.floor = a.floor + len * r.range(-0.15f, 0.04f);
      if (b.floor < 1.2f) b.floor = 1.2f;  // the sea stays out
      if (std::fabs(b.floor - a.floor) > 0.3f * len) continue;
      b.way = a.way + len;
      if (!fits(a, b, from)) continue;
      *made = (int)c.nodes.size();
      *turned = ang;
      c.nodes.push_back(b);
      c.links.push_back({from, *made});
      return true;
    }
    return false;
  }

  bool dig(float mx, float my, float dx, float dy) {
    c = Cave{};
    c.mouthX = mx, c.mouthY = my, c.dirX = dx, c.dirY = dy;
    const float floor = w.surfaceAt(mx, my);
    Cave::Node out{mx - dx * 5.f, my - dy * 5.f, floor, 2.9f, 4.2f, -5.f}, in{mx + dx * 14.f, my + dy * 14.f, floor, 2.7f, 3.9f, 14.f};
    c.nodes = {out, in};
    c.links = {{0, 1}};
    // covered by rock before the first bend
    for (float s = 11.f; s <= 14.f; s += 1.f)
      if (w.surfaceAt(mx + dx * s, my + dy * s) < floor + in.high + 0.7f) return false;
    int at = 1, made = 0;
    float heading = std::atan2(dy, dx), turned = heading;
    const int steps = r.irange(4, 7);
    std::vector<std::pair<int, float>> rooms;
    for (int i = 0; i < steps; ++i) {
      const bool chamber = i % 2 == 1;
      if (!grow(at, heading, chamber, &made, &turned)) break;
      at = made, heading = turned;
      if (chamber) rooms.push_back({made, turned});
    }
    for (const auto& [room, way] : rooms) {  // side passages, some of them to a chamber of their own
      if (!r.chance(0.65f)) continue;
      const float aside = way + (r.chance(0.5f) ? 1.5f : -1.5f);
      if (!grow(room, aside, false, &made, &turned)) continue;
      if (r.chance(0.7f)) grow(made, turned, true, &made, &turned);
    }
    if (rooms.empty() || c.nodes.size() < 5) return false;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (const Cave::Node& n : c.nodes) x0 = std::min(x0, n.x - n.r), x1 = std::max(x1, n.x + n.r), y0 = std::min(y0, n.y - n.r), y1 = std::max(y1, n.y + n.r);
    c.midX = (x0 + x1) * 0.5f, c.midY = (y0 + y1) * 0.5f, c.reach = 0.5f * std::hypot(x1 - x0, y1 - y0) + 1.f;
    return true;
  }
};

// The cells somebody can walk to from a road without climbing.
std::vector<uint8_t> reachable(const World& w) {
  const int S = w.S;
  std::vector<uint8_t> ok((size_t)S * S, 0);
  std::vector<int32_t> todo;
  for (size_t i = 0; i < ok.size(); ++i)
    if (w.roadFlag[i]) ok[i] = 1, todo.push_back((int32_t)i);
  while (!todo.empty()) {
    const int32_t i = todo.back();
    todo.pop_back();
    const int x = i % S, y = i / S;
    static const int kD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (auto& d : kD) {
      const int qx = x + d[0], qy = y + d[1];
      if (qx < 1 || qy < 1 || qx >= S - 1 || qy >= S - 1) continue;
      const size_t q = (size_t)qy * S + (size_t)qx;
      if (ok[q] || w.height[q] < 0.3f || std::fabs(w.height[q] - w.height[(size_t)i]) > kClimb * w.cell) continue;
      ok[q] = 1;
      todo.push_back((int32_t)q);
    }
  }
  return ok;
}

std::string nameFor(Rng& r, const std::vector<Cave>& others) {
  static const char* a[] = {"Raven", "Hollow", "Whispering", "Old Man's", "Wolf", "Drip", "Echo", "Smuggler's", "Bone", "Lantern", "Cold", "Widow's", "Badger",
                            "Hermit's", "Black", "Giant's", "Bat", "Silver", "Fallen", "Blind"};
  static const char* b[] = {"Cave", "Cave", "Hole", "Grotto", "Cavern", "Deep"};
  std::string n;
  for (int t = 0; t < 60; ++t) {
    n = std::string(a[r.irange(0, 19)]) + " " + b[r.irange(0, 5)];
    if (std::none_of(others.begin(), others.end(), [&](const Cave& c) { return c.name == n; })) break;
  }
  return n;
}

}  // namespace

void dig(World& w) {
  w.caves.clear();
  const int S = w.S;
  const std::vector<uint8_t> walk = reachable(w);
  Digger d{w, Rng::fromSeed(w.params.seed, 6161), {}};
  // hillsides that will do, those near a town first
  struct Site { float rank, x, y, dx, dy; };
  std::vector<Site> sites;
  for (int y = 3; y < S - 3; ++y)
    for (int x = 3; x < S - 3; ++x) {
      const size_t i = (size_t)y * S + (size_t)x;
      if (!walk[i] || w.riverFlag[i] || w.roadFlag[i] || w.height[i] < 6.f) continue;
      // the middle of one of the two triangles of the ground here, where the slope is the same all around
      const bool far = hash2(x, y, w.params.seed) & 1;
      const float px = ((float)x + (far ? 0.67f : 0.33f)) * w.cell, py = ((float)y + (far ? 0.67f : 0.33f)) * w.cell, h = w.surfaceAt(px, py);
      const float gx = (w.surfaceAt(px + 1.f, py) - h), gy = (w.surfaceAt(px, py + 1.f) - h), slope = std::hypot(gx, gy);
      if (slope < kLeastSlope || slope > kMostSlope) continue;
      const float dx = gx / slope, dy = gy / slope;
      if (w.surfaceAt(px + dx * 60.f, py + dy * 60.f) < h + 18.f) continue;
      const float below = h - w.surfaceAt(px - dx * 12.f, py - dy * 12.f);
      if (below < 0.f || below > 12.f) continue;
      float town = 1e9f;
      for (const Settlement& s : w.settlements) town = std::min(town, dist({px, py}, s.center) - s.radius);
      if (town < 350.f) continue;
      sites.push_back({town * (0.35f + 0.65f * hashFloat(x, y, w.params.seed + 61)), px, py, dx, dy});
    }
  std::sort(sites.begin(), sites.end(), [](const Site& a, const Site& b) { return a.rank < b.rank; });
  const size_t most = (size_t)std::max(4, S / 55);
  std::vector<int> close;
  for (const Site& s : sites) {
    if (w.caves.size() >= most) break;
    bool apart = true;
    for (const Cave& c : w.caves) apart = apart && std::hypot(c.mouthX - s.x, c.mouthY - s.y) > kApart;
    if (!apart) continue;
    w.buildingsNear(s.x, s.y, 200.f, close);
    if (!close.empty() || !d.dig(s.x, s.y, s.dx, s.dy)) continue;
    d.c.name = nameFor(d.r, w.caves);
    w.caves.push_back(d.c);
  }
}

}  // namespace caves
