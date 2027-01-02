#include "world/town.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>

#include "sim/jobs.h"

namespace town {
namespace {

constexpr float kTau = 6.2831853f;
constexpr float kSquareHalf = 1.2f;  // paved edge between the square and the houses around it

struct Poly {
  std::vector<Vec2> p;
  std::vector<float> half;  // half the street width along edge i (p[i] -> p[i+1])
};

float area(const std::vector<Vec2>& p) {
  float a = 0;
  for (size_t i = 0; i < p.size(); ++i) {
    const Vec2 &u = p[i], &v = p[(i + 1) % p.size()];
    a += u.x * v.y - v.x * u.y;
  }
  return a * 0.5f;
}
Vec2 centroid(const std::vector<Vec2>& p) {
  Vec2 c;
  for (auto& q : p) c = c + q;
  return c * (1.f / (float)std::max<size_t>(1, p.size()));
}
bool inside(const std::vector<Vec2>& p, const Vec2& q) {
  bool in = false;
  for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
    if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < (p[j].x - p[i].x) * (q.y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
  return in;
}
float segDist(const Vec2& a, const Vec2& b, const Vec2& q, float* tOut = nullptr) {
  const Vec2 d = b - a;
  const float l2 = d.x * d.x + d.y * d.y;
  const float t = l2 > 1e-6f ? std::clamp(((q.x - a.x) * d.x + (q.y - a.y) * d.y) / l2, 0.f, 1.f) : 0.f;
  if (tOut) *tOut = t;
  return dist(a + d * t, q);
}

// Cuts a block in two along a slightly bent lane. False when no sensible cut was found.
bool cut(const Poly& in, float half, Rng& rng, Poly& a, Poly& b) {
  const size_t n = in.p.size();
  size_t li = 0;
  for (size_t i = 1; i < n; ++i)
    if (dist(in.p[i], in.p[(i + 1) % n]) > dist(in.p[li], in.p[(li + 1) % n])) li = i;
  // measure the block along its longest side, and cut across the longer way
  const Vec2 e = in.p[(li + 1) % n] - in.p[li];
  const float el = std::max(1e-3f, std::sqrt(e.x * e.x + e.y * e.y));
  Vec2 ax{e.x / el, e.y / el}, ay{-ax.y, ax.x};
  auto extent = [&](const Vec2& dir, float& lo, float& hi) {
    lo = 1e30f, hi = -1e30f;
    for (auto& q : in.p) {
      const float v = q.x * dir.x + q.y * dir.y;
      lo = std::min(lo, v), hi = std::max(hi, v);
    }
  };
  float lx, hx, ly, hy;
  extent(ax, lx, hx);
  extent(ay, ly, hy);
  if (hy - ly > hx - lx) std::swap(ax, ay), std::swap(lx, ly), std::swap(hx, hy);
  const Vec2 mid = ay * ((ly + hy) * 0.5f);
  for (int attempt = 0; attempt < 12; ++attempt) {
    const float at = lx + (hx - lx) * rng.range(0.38f, 0.62f), tilt = rng.range(-0.16f, 0.16f);
    const Vec2 o = ax * at + mid;
    const Vec2 dir{ay.x * std::cos(tilt) - ay.y * std::sin(tilt), ay.x * std::sin(tilt) + ay.y * std::cos(tilt)};
    struct Hit { size_t edge; Vec2 p; float s; };
    std::vector<Hit> hits;
    for (size_t i = 0; i < n; ++i) {
      const Vec2 u = in.p[i] - o, v = in.p[(i + 1) % n] - o;
      const float du = u.x * dir.y - u.y * dir.x, dv = v.x * dir.y - v.y * dir.x;
      if ((du > 0) == (dv > 0)) continue;
      const float t = du / (du - dv);
      const Vec2 p = in.p[i] + (in.p[(i + 1) % n] - in.p[i]) * t;
      const float len = dist(in.p[i], in.p[(i + 1) % n]);
      if (t * len < 5.f || (1 - t) * len < 5.f) { hits.clear(); break; }  // too near a corner
      hits.push_back({i, p, (p.x - o.x) * dir.x + (p.y - o.y) * dir.y});
    }
    if (hits.size() != 2) continue;
    Hit h0 = hits[0], h1 = hits[1];
    const float len = dist(h0.p, h1.p);
    if (len < 14.f) continue;
    Vec2 bend = (h0.p + h1.p) * 0.5f;
    const float off = len > 38.f ? len * rng.range(-0.055f, 0.055f) : 0.f;
    bend = bend + Vec2{-dir.y, dir.x} * off;
    const bool bent = std::fabs(off) > 0.6f && inside(in.p, bend);
    a = Poly{}, b = Poly{};
    // a: h0 -> ... -> h1 -> back; b: h1 -> ... -> h0 -> back
    auto walk = [&](const Hit& from, const Hit& to, Poly& out) {
      out.p.push_back(from.p), out.half.push_back(in.half[from.edge]);
      for (size_t i = (from.edge + 1) % n;; i = (i + 1) % n) {
        out.p.push_back(in.p[i]), out.half.push_back(in.half[i]);
        if (i == to.edge) break;
      }
      out.p.push_back(to.p), out.half.push_back(half);
      if (bent) out.p.push_back(bend), out.half.push_back(half);
    };
    walk(h0, h1, a);
    walk(h1, h0, b);
    const float aa = std::fabs(area(a.p)), ab = std::fabs(area(b.p));
    if (std::min(aa, ab) < 0.28f * (aa + ab)) continue;
    return true;
  }
  return false;
}

void corners(const Plot& p, float width, float depth, Vec2 out[4]) {
  const float fx = std::cos(p.rot), fy = std::sin(p.rot);
  int k = 0;
  for (int su = -1; su <= 1; su += 2)
    for (int sv = -1; sv <= 1; sv += 2)
      out[k++] = {p.pos.x - fy * su * width * 0.5f + fx * sv * depth * 0.5f, p.pos.y + fx * su * width * 0.5f + fy * sv * depth * 0.5f};
}

bool dryGround(const World& w, const Vec2& q) { return w.biomeAt(q.x, q.y) == B_Town && w.heightAt(q.x, q.y) > 0.5f; }

}  // namespace

void planStreets(World& w, Settlement& s, const std::vector<float>& gatesIn, Rng& rng) {
  s.streets.clear(), s.lanes.clear(), s.blocks.clear(), s.frontages.clear(), s.square.clear(), s.trees.clear();
  // --- main streets: towards the country roads, with more where the gaps are wide
  std::vector<float> gates;
  auto norm = [](float a) { a = std::fmod(a, kTau); return a < 0 ? a + kTau : a; };
  for (float g : gatesIn) {
    g = norm(g);
    bool near = false;
    for (float h : gates) near |= std::fabs(std::remainder(g - h, kTau)) < 0.62f;
    if (!near) gates.push_back(g);
  }
  if (gates.empty()) gates.push_back(rng.range(0.f, kTau));
  const size_t want = s.isCity ? 6 : 4;
  std::sort(gates.begin(), gates.end());
  while (gates.size() < want) {
    size_t wide = 0;
    float gap = 0;
    for (size_t i = 0; i < gates.size(); ++i) {
      const float g = i + 1 < gates.size() ? gates[i + 1] - gates[i] : gates[0] + kTau - gates[i];
      if (g > gap) gap = g, wide = i;
    }
    gates.push_back(norm(gates[wide] + gap * rng.range(0.42f, 0.58f)));
    std::sort(gates.begin(), gates.end());
  }
  const size_t K = gates.size();
  const float R = s.radius, Rp = R * (s.isCity ? 0.17f : 0.20f);
  // --- outline: houses straggle out along the roads and fall back between them
  const float ph1 = rng.range(0.f, kTau), ph2 = rng.range(0.f, kTau);
  auto rim = [&](float a) {
    float r = 0.87f + 0.045f * std::sin(3.f * a + ph1) + 0.035f * std::sin(5.f * a + ph2);
    for (float g : gates) {
      const float d = std::remainder(a - g, kTau);
      r += 0.13f * std::exp(-d * d * 34.f);
    }
    return std::min(r, 1.f) * R;
  };
  auto polar = [&](float a, float r) { return Vec2{s.plaza.x + std::cos(a) * r, s.plaza.y + std::sin(a) * r}; };
  // the market square is a crooked oblong, a widening of the main street
  const float sqA = gates[0] + rng.range(-0.3f, 0.3f), sqL = rng.range(1.2f, 1.38f), sqW = rng.range(0.8f, 0.9f);
  auto squareEdge = [&](float a) {
    const float c = std::fabs(std::cos(a - sqA)) / sqL, q = std::fabs(std::sin(a - sqA)) / sqW;
    return Rp * std::min(1.f / std::max(c, q), 1.42f);
  };
  // main streets wander a little on their way out
  std::vector<std::vector<Vec2>> ray(K);
  for (size_t k = 0; k < K; ++k) {
    const float r0 = squareEdge(gates[k]) * rng.range(0.96f, 1.04f), r1 = rim(gates[k]);
    ray[k].push_back(polar(gates[k], r0));
    const int bends = s.isCity ? 3 : 2;
    for (int i = 1; i <= bends; ++i) ray[k].push_back(polar(gates[k] + rng.range(-0.075f, 0.075f), r0 + (r1 - r0) * (float)i / (float)(bends + 1)));
    ray[k].push_back(polar(gates[k], r1));
  }
  std::vector<Poly> todo;
  const float mainHalf = s.isCity ? 4.2f : 3.6f;
  for (size_t k = 0; k < K; ++k) {
    const size_t k2 = (k + 1) % K;
    float g0 = gates[k], g1 = gates[k2];
    if (g1 <= g0) g1 += kTau;
    const Vec2 corner = polar((g0 + g1) * 0.5f, squareEdge((g0 + g1) * 0.5f) * rng.range(1.f, 1.08f));
    s.square.push_back(ray[k][0]);
    s.square.push_back(corner);
    Poly q;
    auto add = [&](const Vec2& p, float half) { q.p.push_back(p), q.half.push_back(half); };
    for (size_t i = 0; i + 1 < ray[k].size(); ++i) add(ray[k][i], mainHalf);
    add(ray[k].back(), 1.f);
    const int steps = std::max(2, (int)((g1 - g0) / 0.24f));
    for (int i = 1; i < steps; ++i) {
      const float a = g0 + (g1 - g0) * (float)i / (float)steps;
      add(polar(a, rim(a)), 1.f);
    }
    for (size_t i = ray[k2].size() - 1; i > 0; --i) add(ray[k2][i], mainHalf);
    add(ray[k2][0], kSquareHalf);
    add(corner, kSquareHalf);
    todo.push_back(std::move(q));
  }
  // --- blocks: keep cutting until each is one or two plots deep
  for (size_t guard = 0; !todo.empty() && guard < 4000; ++guard) {
    Poly q = std::move(todo.back());
    todo.pop_back();
    const float A = std::fabs(area(q.p)), dc = dist(centroid(q.p), s.plaza) / R;
    const float goal = (dc < 0.62f ? 2200.f : 2700.f) * rng.range(0.85f, 1.25f);
    Poly a, b;
    if (A > goal * 1.45f && cut(q, A > goal * 5.f ? 2.7f : 1.9f, rng, a, b)) {
      todo.push_back(std::move(a));
      todo.push_back(std::move(b));
      continue;
    }
    TownBlock bl;
    bl.p = q.p, bl.half = q.half;
    if (area(bl.p) < 0) {  // interior always lies to the left of an edge
      std::reverse(bl.p.begin(), bl.p.end());
      std::vector<float> h(bl.half.size());
      const size_t n = h.size();
      for (size_t i = 0; i < n; ++i) h[i] = q.half[(2 * n - 2 - i) % n];
      bl.half = h;
    }
    s.blocks.push_back(std::move(bl));
  }
  // --- street graph: node 0 is the middle of the square
  std::vector<Vec2> pts;
  auto vert = [&](const Vec2& p) {
    for (size_t i = 0; i < pts.size(); ++i)
      if (dist2(pts[i], p) < 0.36f) return (int)i;
    pts.push_back(p);
    return (int)pts.size() - 1;
  };
  for (auto& b : s.blocks)
    for (auto& p : b.p) vert(p);
  struct E { int a, b; float half; };
  std::vector<E> edges;
  for (auto& b : s.blocks)
    for (size_t i = 0; i < b.p.size(); ++i) {
      const Vec2 &u = b.p[i], &v = b.p[(i + 1) % b.p.size()];
      std::vector<std::pair<float, int>> on;  // corners of the neighbouring blocks lie along this side
      for (size_t k = 0; k < pts.size(); ++k) {
        float t;
        if (segDist(u, v, pts[k], &t) < 0.6f) on.push_back({t, (int)k});
      }
      std::sort(on.begin(), on.end());
      for (size_t k = 0; k + 1 < on.size(); ++k) {
        const int x = std::min(on[k].second, on[k + 1].second), y = std::max(on[k].second, on[k + 1].second);
        if (x == y) continue;
        bool known = false;
        for (auto& e : edges)
          if (e.a == x && e.b == y) known = true, e.half = std::max(e.half, b.half[i]);
        if (!known) edges.push_back({x, y, b.half[i]});
      }
    }
  auto wet = [&](const Vec2& a, const Vec2& b) {
    const int n = std::max(2, (int)(dist(a, b) / 6.f));
    for (int i = 0; i <= n; ++i) {
      const Vec2 q = a + (b - a) * ((float)i / (float)n);
      if (w.biomeAt(q.x, q.y) == B_Sea || w.heightAt(q.x, q.y) < 0.35f) return true;
    }
    return false;
  };
  std::vector<StreetNode> raw{{s.plaza, {}}};
  for (auto& p : pts) raw.push_back({p, {}});
  auto link = [&](int a, int b) {
    if (std::find(raw[(size_t)a].adj.begin(), raw[(size_t)a].adj.end(), b) != raw[(size_t)a].adj.end()) return;
    raw[(size_t)a].adj.push_back(b), raw[(size_t)b].adj.push_back(a);
  };
  for (auto& q : s.square) link(0, 1 + vert(q));
  std::vector<StreetLane> lanes;
  for (auto& e : edges) {
    const Vec2 a = pts[(size_t)e.a], b = pts[(size_t)e.b];
    if (wet(a, b)) continue;
    // nodes every few paces, so that each door has one close by
    const int n = std::max(1, (int)std::ceil(dist(a, b) / 14.f));
    int prev = 1 + e.a;
    for (int i = 1; i <= n; ++i) {
      int cur = 1 + e.b;
      if (i < n) {
        cur = (int)raw.size();
        raw.push_back({a + (b - a) * ((float)i / (float)n), {}});
      }
      link(prev, cur);
      prev = cur;
    }
    lanes.push_back({a, b, e.half});
  }
  // keep only what can be reached from the square
  std::vector<int> id(raw.size(), -1), queue{0};
  id[0] = 0;
  for (size_t i = 0; i < queue.size(); ++i)
    for (int v : raw[(size_t)queue[i]].adj)
      if (id[(size_t)v] < 0) id[(size_t)v] = (int)queue.size(), queue.push_back(v);
  for (int o : queue) {
    StreetNode sn{raw[(size_t)o].p, {}};
    for (int v : raw[(size_t)o].adj) sn.adj.push_back(id[(size_t)v]);
    s.streets.push_back(std::move(sn));
  }
  auto reachable = [&](const Vec2& p) {
    for (size_t i = 0; i < pts.size(); ++i)
      if (dist2(pts[i], p) < 0.4f) return id[i + 1] >= 0;
    return false;
  };
  for (auto& l : lanes)
    if (reachable(l.a)) s.lanes.push_back(l);
  // --- frontages: every side of a block that a street runs along
  for (size_t bi = 0; bi < s.blocks.size(); ++bi) {
    const TownBlock& b = s.blocks[bi];
    for (size_t i = 0; i < b.p.size(); ++i) {
      const Vec2 u = b.p[i], v = b.p[(i + 1) % b.p.size()];
      if (dist(u, v) < 7.f || wet(u, v) || !reachable(u) || !reachable(v)) continue;
      Frontage f;
      f.a = u, f.b = v, f.half = b.half[i], f.block = (int)bi;
      f.dist = dist((u + v) * 0.5f, s.plaza);
      f.square = b.half[i] == kSquareHalf;
      s.frontages.push_back(f);
    }
  }
  buildRoutes(s);
}

void buildRoutes(Settlement& s) {
  const size_t n = s.streets.size();
  s.hop.assign(n * n, 0xFFFF);
  std::vector<float> d(n);
  using Q = std::pair<float, int>;
  for (size_t to = 0; to < n; ++to) {  // hop[from * n + to] = the next node on the way
    std::fill(d.begin(), d.end(), 1e30f);
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
    d[to] = 0;
    s.hop[to * n + to] = (uint16_t)to;
    q.push({0.f, (int)to});
    while (!q.empty()) {
      const auto [du, u] = q.top();
      q.pop();
      if (du > d[(size_t)u]) continue;
      for (int v : s.streets[(size_t)u].adj) {
        const float nd = du + dist(s.streets[(size_t)u].p, s.streets[(size_t)v].p);
        if (nd < d[(size_t)v]) {
          d[(size_t)v] = nd;
          s.hop[(size_t)v * n + to] = (uint16_t)u;
          q.push({nd, v});
        }
      }
    }
  }
}

bool plotOnFrontage(const World& w, const Settlement& s, const Frontage& f, float t, float width, float depth, Plot& out) {
  const float len = dist(f.a, f.b);
  if (t < 0.f || t + width > len) return false;
  const Vec2 e = (f.b - f.a) * (1.f / len), n{-e.y, e.x};  // n points into the block
  out.pos = f.a + e * (t + width * 0.5f) + n * (f.half + 0.5f + depth * 0.5f);
  out.rot = std::atan2(-n.y, -n.x);
  const TownBlock& b = s.blocks[(size_t)f.block];
  Vec2 c[4];
  corners(out, width, depth, c);
  if (!dryGround(w, out.pos)) return false;
  for (auto& q : c) {
    if (!inside(b.p, q) || !dryGround(w, q)) return false;
    for (size_t i = 0; i < b.p.size(); ++i)
      if (segDist(b.p[i], b.p[(i + 1) % b.p.size()], q) < b.half[i] + 0.4f) return false;
  }
  // a corner of the block may still poke into the plot from the side
  const float fx = std::cos(out.rot), fy = std::sin(out.rot);
  for (auto& q : b.p) {
    const float dx = q.x - out.pos.x, dy = q.y - out.pos.y;
    if (std::fabs(dx * fx + dy * fy) < depth * 0.5f + 1.f && std::fabs(-dx * fy + dy * fx) < width * 0.5f + 1.f) return false;
  }
  return true;
}

bool clearOfStreets(const World& w, const Settlement& s, const Plot& p, float width, float depth) {
  Vec2 c[5];
  corners(p, width, depth, c);
  c[4] = p.pos;
  for (auto& q : c)
    if (!dryGround(w, q)) return false;
  if (inside(s.square, p.pos)) return false;
  const float fx = std::cos(p.rot), fy = std::sin(p.rot);
  for (auto& l : s.lanes) {
    if (dist((l.a + l.b) * 0.5f, p.pos) > dist(l.a, l.b) * 0.5f + width + depth) continue;
    const int n = std::max(1, (int)(dist(l.a, l.b) / 1.5f));
    for (int i = 0; i <= n; ++i) {
      const Vec2 q = l.a + (l.b - l.a) * ((float)i / (float)n) - p.pos;
      if (std::fabs(q.x * fx + q.y * fy) < depth * 0.5f + l.half && std::fabs(-q.x * fy + q.y * fx) < width * 0.5f + l.half) return false;
    }
  }
  return true;
}

bool rectsOverlap(const Building& a, const Building& b, float pad) {
  const Vec2 d{b.x - a.x, b.y - a.y};
  const float ra = 0.5f * std::sqrt(a.w * a.w + a.d * a.d), rb = 0.5f * std::sqrt(b.w * b.w + b.d * b.d);
  if (d.x * d.x + d.y * d.y > (ra + rb + pad) * (ra + rb + pad)) return false;
  const Vec2 af{std::cos(a.rot), std::sin(a.rot)}, bf{std::cos(b.rot), std::sin(b.rot)};
  const Vec2 axes[4] = {af, {-af.y, af.x}, bf, {-bf.y, bf.x}};
  auto reach = [](const Building& r, const Vec2& f, const Vec2& x) {
    return 0.5f * (r.d * std::fabs(f.x * x.x + f.y * x.y) + r.w * std::fabs(-f.y * x.x + f.x * x.y));
  };
  for (auto& x : axes)
    if (std::fabs(d.x * x.x + d.y * x.y) >= reach(a, af, x) + reach(b, bf, x) + pad) return false;
  return true;
}

std::vector<Spot> countrySpots(const World& w, const Settlement& s, float width, float depth, uint8_t ground, float way) {
  const float R = s.radius, near = ground == GR_edge || ground == GR_water ? R + 6.f : R + (ground == GR_hills ? 250.f : 120.f);
  const float far = R + (ground == GR_edge ? 320.f : (ground == GR_water ? 900.f : (ground == GR_woods ? 1300.f : 3200.f)));
  const float reach = 0.5f * std::sqrt(width * width + depth * depth);
  std::vector<Spot> spots;
  for (int y = w.toCell(s.center.y - far); y <= w.toCell(s.center.y + far); ++y)
    for (int x = w.toCell(s.center.x - far); x <= w.toCell(s.center.x + far); ++x) {
      if (w.isWaterCell(x, y) || w.hAt(x, y) < 0.8f || x < 2 || y < 2 || x >= w.S - 2 || y >= w.S - 2) continue;
      const uint8_t b = w.biomeAtCell(x, y);
      if (w.roadFlag[(size_t)y * w.S + x] || b == B_Road || (ground == GR_woods && b != B_Forest)) continue;
      Vec2 p = w.cellCenter(x, y);
      const float d = dist(p, s.center);
      if (d < near + reach || d > far) continue;
      if (b == B_Town && w.villageAt(p.x, p.y) != (s.town >= 0 ? s.id : -1)) continue;  // somebody else's village
      const float slope = w.slopeAt(x, y);
      if (slope > (ground == GR_hills ? 0.45f : 0.16f)) continue;
      float cost = d + 900.f * slope + (b == B_Farm ? 400.f : 0.f), rot = std::atan2(s.center.y - p.y, s.center.x - p.x);
      if (ground == GR_edge) cost += 60.f * (1.f - std::cos(std::atan2(p.y - s.center.y, p.x - s.center.x) - way)) * R / 100.f;
      if (ground == GR_hills) {  // dug into rising ground, open to the valley
        if (slope < 0.10f) continue;
        cost = d + 3000.f * std::fabs(slope - 0.2f);
        rot = std::atan2(w.hAt(x, y - 1) - w.hAt(x, y + 1), w.hAt(x - 1, y) - w.hAt(x + 1, y));
      }
      if (ground == GR_water) {
        bool wet = false;
        static const int kD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto& v : kD) {
          const uint8_t q = w.biomeAtCell(x + v[0], y + v[1]);
          if (q != B_Sea && q != B_River) continue;
          wet = true;
          const float in = std::max(0.f, w.cell * 0.5f - reach - 1.f);  // close to the bank, and on dry land
          p = w.cellCenter(x, y) + Vec2{(float)v[0], (float)v[1]} * std::min(in, 6.f);
          rot = std::atan2((float)-v[1], (float)-v[0]);
          break;
        }
        if (!wet) continue;
      }
      Spot spot;
      spot.pos = p, spot.rot = rot, spot.cost = cost;
      spots.push_back(spot);
    }
  std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.cost != b.cost ? a.cost < b.cost : (a.pos.x != b.pos.x ? a.pos.x < b.pos.x : a.pos.y < b.pos.y); });
  return spots;
}

bool findLot(const World& w, const Settlement& s, float width, float depth, uint8_t ground, Plot& out, const std::function<bool(Vec2)>& taken) {
  Building b;
  b.w = width, b.d = depth;
  auto fits = [&](const Plot& pl, float pad) {
    b.x = pl.pos.x, b.y = pl.pos.y, b.rot = pl.rot;
    if (taken && taken(pl.pos)) return false;
    std::vector<int> near;
    w.buildingsNear(b.x, b.y, 45.f, near);
    for (int bi : near)
      if (rectsOverlap(w.buildings[(size_t)bi], b, pad)) return false;
    for (auto& l : s.lanterns)  // neither the post nor whoever lights it may be built over
      for (const Vec2& q : {l.pos, l.stand}) {
        const Vec2 at = b.toLocal(q.x, q.y);
        if (std::fabs(at.x) < width * 0.5f + 0.4f && std::fabs(at.y) < depth * 0.5f + 0.4f) return false;
      }
    for (auto& p : w.signposts) {
      const Vec2 at = b.toLocal(p.pos.x, p.pos.y);
      if (std::fabs(at.x) < width * 0.5f + 1.f && std::fabs(at.y) < depth * 0.5f + 1.f) return false;
    }
    return true;
  };
  if (ground == GR_street) {
    // an empty plot first, with the front of the building on the street
    std::vector<std::pair<float, int>> order;
    for (size_t i = 0; i < s.plots.size(); ++i)
      if (s.plots[i].w >= width && s.plots[i].d >= depth) order.push_back({dist(s.plots[i].pos, s.plaza), (int)i});
    std::sort(order.begin(), order.end());
    for (auto& o : order) {
      const EmptyPlot& e = s.plots[(size_t)o.second];
      out.rot = e.rot, out.pos = e.pos + Vec2{std::cos(e.rot), std::sin(e.rot)} * ((e.d - depth) * 0.5f);
      if (fits(out, 0.15f)) return true;
    }
    order.clear();
    for (size_t i = 0; i < s.frontages.size(); ++i) order.push_back({s.frontages[i].dist, (int)i});
    std::sort(order.begin(), order.end());
    for (auto& o : order) {
      const Frontage& f = s.frontages[(size_t)o.second];
      const float len = dist(f.a, f.b);
      for (float t = 0.f; t + width <= len; t += 1.f)
        if (plotOnFrontage(w, s, f, t, width, depth, out) && fits(out, 0.15f)) return true;
    }
    // in a yard, or on the fields at the edge of town, facing the nearest street
    for (float rr = s.radius * 0.3f; rr < s.radius * 1.05f; rr += 4.f) {
      const int n = std::max(8, (int)(kTau * rr / 6.f));
      for (int k = 0; k < n; ++k) {
        const float ang = (float)k * kTau / (float)n + rr * 0.13f;
        out.pos = {s.center.x + std::cos(ang) * rr, s.center.y + std::sin(ang) * rr};
        float best = 1e30f;
        for (auto& node : s.streets)
          if (const float d = dist2(node.p, out.pos); d < best) best = d, out.rot = std::atan2(node.p.y - out.pos.y, node.p.x - out.pos.x);
        if (clearOfStreets(w, s, out, width, depth) && fits(out, 1.f)) return true;
      }
    }
    ground = GR_edge;
  }
  const std::vector<Spot> spots = countrySpots(w, s, width, depth, ground, (float)(s.id * 7 % 6));
  for (const bool fields : {false, true})  // rather not on land that is ploughed
    for (size_t i = 0; i < spots.size() && i < 4000; ++i) {
      const Vec2 p = spots[i].pos;
      if ((w.biomeAt(p.x, p.y) == B_Farm) != fields || w.atCaveMouth(p.x, p.y, 120.f)) continue;  // others live before the caves
      if (fits(spots[i], 4.f)) return out = spots[i], true;
    }
  return false;
}

// ================================================================ rooms

namespace {

constexpr float kWall = 0.22f;  // inside face of the outer wall

struct Furnisher {
  Building& b;
  Rng rng;

  bool place(int room, uint8_t type, float u, float v, float w, float d) {
    const Room& r = b.rooms[(size_t)room];
    if (u - w * 0.5f < r.u0 + 0.02f || u + w * 0.5f > r.u1 - 0.02f || v - d * 0.5f < r.v0 + 0.02f || v + d * 0.5f > r.v1 - 0.02f) return false;
    auto hits = [&](float cu, float cv, float hu, float hv) { return std::fabs(u - cu) < w * 0.5f + hu && std::fabs(v - cv) < d * 0.5f + hv; };
    if (r.floor == 0 && hits(0.f, b.d * 0.5f, doorHalf(b) + 0.15f, 1.3f)) return false;
    if (b.twoFloors() && (room == 0 || r.type == RM_landing)) {  // the flight, and the way to its foot and from its top
      const Stairs& s = b.stairs;
      const float edge = s.inner() - (float)s.side * 0.9f, lo = r.floor ? s.v0 - 0.9f : s.v0, hi = b.d * 0.5f;
      const float s0 = std::min(edge, s.side > 0 ? s.u1 : s.u0), s1 = std::max(edge, s.side > 0 ? s.u1 : s.u0);
      if (hits(s.mid(), (lo + hi) * 0.5f, (s.u1 - s.u0) * 0.5f + 0.08f, (hi - lo) * 0.5f)) return false;
      const float a = r.floor ? s.v0 - 0.9f : s.v1 - 0.2f, z = r.floor ? s.v0 : hi;
      if (hits((s0 + s1) * 0.5f, (a + z) * 0.5f, (s1 - s0) * 0.5f, (z - a) * 0.5f)) return false;
    }
    for (auto& p : b.partitions) {
      if (p.floor != r.floor) continue;
      if (p.gap1 <= p.gap0) continue;
      const float m = (p.gap0 + p.gap1) * 0.5f;
      const bool alongU = p.v0 == p.v1;
      if (hits(alongU ? m : p.u0, alongU ? p.v0 : m, alongU ? 0.6f : 0.95f, alongU ? 0.95f : 0.6f)) return false;
    }
    for (auto& f : b.furniture)
      if (f.room == room && hits(f.u, f.v, f.w * 0.5f + 0.12f, f.d * 0.5f + 0.12f)) return false;
    b.furniture.push_back({type, (uint8_t)room, u, v, w, d});
    return true;
  }
  // against a wall; `len` runs along the wall, `dep` stands out from it
  bool wall(int room, uint8_t type, float len, float dep) {
    const Room r = b.rooms[(size_t)room];
    const int first = (int)(rng.next() % 4u);
    for (int k = 0; k < 4; ++k) {
      const int side = (first + k) % 4;
      const bool alongU = side < 2;
      const float lo = (alongU ? r.u0 : r.v0) + len * 0.5f + 0.04f, hi = (alongU ? r.u1 : r.v1) - len * 0.5f - 0.04f;
      if (hi < lo) continue;
      for (int t = 0; t < 7; ++t) {
        const float at = t == 0 ? lo : (t == 1 ? hi : lo + (hi - lo) * (float)(t - 1) / 6.f);
        const float off = dep * 0.5f + 0.04f;
        const bool ok = alongU ? place(room, type, at, side == 0 ? r.v0 + off : r.v1 - off, len, dep)
                               : place(room, type, side == 2 ? r.u0 + off : r.u1 - off, at, dep, len);
        if (ok) return true;
      }
    }
    return false;
  }
  void table(int room, float w, float d) {
    const Room& r = b.rooms[(size_t)room];
    const float cu = (r.u0 + r.u1) * 0.5f, cv = (r.v0 + r.v1) * 0.5f;
    if (!place(room, FU_table, cu, cv, w, d) && !place(room, FU_table, cu, cv - 0.6f, w, d)) wall(room, FU_table, std::min(w, 1.5f), 0.8f);
  }
  void grid(int room, uint8_t type, float w, float d, float stepU, float stepV, float v0, float v1) {
    const Room& r = b.rooms[(size_t)room];
    for (float v = v0; v <= v1; v += stepV)
      for (float u = r.u0 + stepU * 0.5f; u <= r.u1 - w * 0.4f; u += stepU) place(room, type, u, v, w, d);
  }

  // What fills the working room of a trade that needs more than a bench.
  bool tradeRoom(int i) {
    const std::string &s = b.spriteName, &id = b.structureId;
    if (s == "brewhouse") {
      if (id == "wine_cellar") {
        for (int k = 0; k < 7; ++k) wall(i, FU_barrel, 0.7f, 0.7f);
        wall(i, FU_vat, 1.3f, 1.3f);
      } else {
        wall(i, id == "malthouse" ? FU_oven : FU_still, 1.6f, 1.2f);
        for (int k = 0; k < 3; ++k) wall(i, FU_vat, 1.3f, 1.3f);
        for (int k = 0; k < 4; ++k) wall(i, id == "malthouse" ? FU_sack : FU_barrel, 0.6f, 0.6f);
      }
      return true;
    }
    if (s == "bakehouse") {
      wall(i, FU_oven, 1.8f, 1.3f), wall(i, FU_oven, 1.8f, 1.3f);
      wall(i, FU_table, 1.8f, 0.8f), wall(i, FU_shelf, 1.6f, 0.4f);
      for (int k = 0; k < 3; ++k) wall(i, FU_sack, 0.6f, 0.6f);
      return true;
    }
    if (s == "vathouse") {
      for (int k = 0; k < 5; ++k) wall(i, FU_vat, 1.4f, 1.4f);
      wall(i, FU_workbench, 1.8f, 0.75f), wall(i, FU_shelf, 1.4f, 0.4f);
      return true;
    }
    if (s == "stables") {
      for (int k = 0; k < 4; ++k) wall(i, FU_manger, 1.8f, 0.7f);
      for (int k = 0; k < 4; ++k) wall(i, FU_sack, 0.7f, 0.7f);
      wall(i, FU_barrel, 0.6f, 0.6f);
      return true;
    }
    if (id == "weavers_workshop" || id == "weavers_workshop_great") {
      wall(i, FU_loom, 1.7f, 1.1f), wall(i, FU_loom, 1.7f, 1.1f), wall(i, FU_workbench, 1.8f, 0.75f), wall(i, FU_shelf, 1.4f, 0.4f);
      return true;
    }
    if (id == "scriveners_workshop" || id == "scriveners_workshop_great") {
      wall(i, FU_press, 1.2f, 0.9f);
      return false;  // and the benches of the others
    }
    if (id == "cooperage" || id == "warehouse") {
      if (id == "cooperage") wall(i, FU_workbench, 2.f, 0.75f), wall(i, FU_workbench, 1.6f, 0.75f);
      else wall(i, FU_desk, 1.4f, 0.7f), wall(i, FU_chest, 0.9f, 0.5f), wall(i, FU_shelf, 1.6f, 0.4f);
      for (int k = 0; k < 6; ++k) wall(i, id == "warehouse" && k & 1 ? FU_sack : FU_barrel, 0.65f, 0.65f);
      return true;
    }
    return false;
  }

  void furnish(int i) {
    const Room r = b.rooms[(size_t)i];
    const float W = r.u1 - r.u0, D = r.v1 - r.v0;
    switch (r.type) {
      case RM_hall:
        wall(i, FU_hearth, 1.5f, 0.6f);
        if (W > 9.f) grid(i, FU_table, 2.4f, 0.9f, 3.8f, 2.6f, r.v0 + 1.6f, r.v1 - 2.2f);
        else table(i, std::min(1.8f, W * 0.4f), 0.85f);
        wall(i, FU_bench, 1.4f, 0.4f);
        wall(i, FU_chest, 0.9f, 0.5f);
        break;
      case RM_kitchen:
        wall(i, FU_hearth, 1.4f, 0.6f);
        wall(i, FU_table, 1.3f, 0.7f);
        wall(i, FU_barrel, 0.6f, 0.6f);
        wall(i, FU_shelf, 1.1f, 0.35f);
        wall(i, FU_barrel, 0.6f, 0.6f);
        break;
      case RM_chamber:
      case RM_dormitory:
      case RM_ward: {
        const int beds = r.type == RM_chamber ? (W * D > 11.f ? 3 : 2) : 8;
        for (int k = 0; k < beds; ++k) {
          // heads to the wall
          bool ok = false;
          for (int t = 0; t < 12 && !ok; ++t) {
            const float u = r.u0 + 0.62f + (W - 1.24f) * (float)t / 11.f;
            ok = place(i, FU_bed, u, r.v0 + 1.02f, 1.1f, 1.94f) || (D > 5.f && place(i, FU_bed, u, r.v1 - 1.02f, 1.1f, 1.94f));
          }
          if (!ok) break;
        }
        wall(i, FU_chest, 0.8f, 0.45f);
      } break;
      case RM_shop:
        if (!place(i, FU_counter, (r.u0 + r.u1) * 0.5f + W * 0.22f, r.v1 - 1.5f, std::min(2.2f, W * 0.4f), 0.6f)) wall(i, FU_counter, 1.6f, 0.6f);
        wall(i, FU_shelf, 1.6f, 0.4f);
        wall(i, FU_shelf, 1.4f, 0.4f);
        wall(i, FU_barrel, 0.6f, 0.6f);
        break;
      case RM_workroom:
        if (r.floor == 0 && tradeRoom(i)) break;
        if (r.floor == 0 && (b.spriteName == "forge" || b.spriteName == "grand_forge")) wall(i, FU_hearth, 2.f, 0.8f);
        wall(i, FU_workbench, 2.f, 0.75f);
        wall(i, FU_workbench, 1.6f, 0.75f);
        wall(i, FU_shelf, 1.4f, 0.4f);
        wall(i, FU_barrel, 0.6f, 0.6f);
        break;
      case RM_store:
        if (b.structureId == "town_hall" && r.floor == 0) wall(i, FU_vault, 1.9f, 0.8f);
        for (int k = 0; k < 5; ++k) wall(i, k & 1 ? FU_sack : FU_barrel, 0.65f, 0.65f);
        wall(i, FU_shelf, 1.3f, 0.4f);
        break;
      case RM_office:
      case RM_council:
        if (r.type == RM_council) table(i, std::min(3.f, W * 0.5f), 1.1f);
        else wall(i, FU_desk, 1.4f, 0.7f);
        wall(i, FU_shelf, 1.3f, 0.35f);
        wall(i, FU_chest, 0.9f, 0.5f);
        break;
      case RM_taproom:
        wall(i, FU_counter, std::min(3.f, W * 0.4f), 0.7f);
        wall(i, FU_hearth, 1.5f, 0.6f);
        grid(i, FU_table, 1.3f, 0.9f, 2.8f, 2.4f, r.v0 + 1.8f, r.v1 - 1.9f);
        wall(i, FU_barrel, 0.6f, 0.6f);
        wall(i, FU_barrel, 0.6f, 0.6f);
        break;
      case RM_nave:
        place(i, FU_altar, 0.f, r.v0 + 1.f, 2.2f, 0.9f);
        for (float v = r.v0 + 3.4f; v < r.v1 - 1.8f; v += 1.5f)
          for (int side = -1; side <= 1; side += 2) place(i, FU_bench, (float)side * (W * 0.25f + 0.3f), v, W * 0.36f, 0.42f);
        break;
      case RM_cell: wall(i, FU_bench, 1.5f, 0.55f); break;
      case RM_landing:
        wall(i, FU_chest, 0.8f, 0.4f);
        break;
      default: break;
    }
  }
};

// Rooms somebody coming in at the front door can walk to between the furniture, up the stairs as well.
std::vector<char> reachableRooms(const Building& b) {
  const float st = 0.15f;
  const int hu = (int)(b.w * 0.5f / st), hv = (int)(b.d * 0.5f / st), W = 2 * hu + 1, H = 2 * hv + 1;
  std::vector<char> seen((size_t)(2 * W * H), 0), reached(b.rooms.size(), 0);
  std::vector<int> todo{(H - 1) * W + hu};
  seen[(size_t)todo[0]] = 1;
  while (!todo.empty()) {
    const int c = todo.back(), was = c / (W * H), cu = c % W, cv = c % (W * H) / W;
    todo.pop_back();
    const Vec2 l{(float)(cu - hu) * st, (float)(cv - hv) * st};
    const int floor = floorAfter(b, l, was);
    if (blockedInside(b, l, 0.3f, true, floor)) continue;
    for (size_t i = 0; i < b.rooms.size(); ++i)
      if (b.rooms[i].floor == floor && l.x > b.rooms[i].u0 && l.x < b.rooms[i].u1 && l.y > b.rooms[i].v0 && l.y < b.rooms[i].v1) reached[i] = 1;
    for (int k = 0; k < 4; ++k) {
      const int nu = cu + (k == 0) - (k == 1), nv = cv + (k == 2) - (k == 3), n = (floor * H + nv) * W + nu;
      if (nu < 0 || nv < 0 || nu >= W || nv >= H || seen[(size_t)n]) continue;
      seen[(size_t)n] = 1;
      todo.push_back(n);
    }
  }
  return reached;
}

// Take out whatever stands in the way until every room can be walked into.
void clearTheWay(Building& b) {
  for (;;) {
    const std::vector<char> ok = reachableRooms(b);
    if (std::find(ok.begin(), ok.end(), 0) == ok.end()) return;
    // the culprit is in a room one can get to; the last thing put there is the least needed, beds go last
    int out = -1;
    for (int pass = 0; pass < 3 && out < 0; ++pass)
      for (int i = (int)b.furniture.size() - 1; i >= 0 && out < 0; --i) {
        const Furniture& f = b.furniture[(size_t)i];
        if (pass == 2 || (ok[f.room] && (pass == 1 || f.type != FU_bed))) out = i;
      }
    if (out < 0) return;
    b.furniture.erase(b.furniture.begin() + out);
  }
}

struct Wanted {
  std::vector<uint8_t> ground, upper;  // the most important first; ground[0] is behind the front door
};

Wanted wantedRooms(const Building& b) {
  const std::string& s = b.spriteName;
  if (b.kind == BK_home) {
    if (b.structureId == "tenement") return {{RM_hall, RM_kitchen, RM_chamber, RM_chamber}, {RM_chamber, RM_chamber, RM_chamber, RM_chamber, RM_kitchen}};
    if (b.structureId == "house_large") return {{RM_shop, RM_hall, RM_kitchen, RM_store}, {RM_chamber, RM_chamber, RM_chamber, RM_office}};
    if (b.structureId == "house_medium") return {{RM_workroom, RM_hall, RM_kitchen}, {RM_chamber, RM_chamber, RM_store}};
    return {{RM_hall, RM_kitchen}, {RM_chamber, RM_chamber}};
  }
  if (b.kind == BK_farmhouse) return {{RM_hall, RM_kitchen, RM_store}, {RM_chamber, RM_chamber, RM_store}};
  if (b.structureId == "temple" || s == "temple") return {{RM_nave, RM_office}, {RM_office, RM_council, RM_chamber}};
  if (s == "tavern") return {{RM_taproom, RM_kitchen, RM_store}, {RM_chamber, RM_chamber, RM_office, RM_chamber, RM_chamber}};
  if (s == "healer") return {{RM_shop, RM_ward, RM_store}, {RM_ward, RM_chamber, RM_office}};
  if (s == "town_hall" || s == "courthouse") return {{RM_hall, RM_office, RM_office, RM_store}, {RM_council, RM_office, RM_office, RM_store}};
  if (s == "manor") return {{RM_hall, RM_kitchen, RM_office, RM_store}, {RM_chamber, RM_chamber, RM_council, RM_chamber, RM_chamber}};
  if (s == "barracks" || s == "citadel" || s == "fire_station") return {{RM_hall, RM_kitchen, RM_store}, {RM_dormitory, RM_dormitory, RM_office}};
  if (s == "watch_house" || s == "jail") return {{RM_office, RM_cell, RM_cell, RM_store}, {RM_dormitory, RM_cell, RM_cell}};
  if (s == "brewhouse" || s == "vathouse" || s == "stables") return {{RM_workroom, RM_store}, {RM_store, RM_office, RM_store}};
  if (s == "bakehouse") return {{RM_workroom, RM_shop, RM_store}, {RM_chamber, RM_store, RM_chamber}};
  if (b.structureId == "warehouse") return {{RM_workroom, RM_store, RM_store}, {RM_store, RM_office, RM_store}};
  if (b.structureId == "apothecary_shop") return {{RM_shop, RM_workroom, RM_store}, {RM_chamber, RM_store}};
  if (s == "granary") return {{RM_store, RM_store}, {RM_store, RM_office}};
  if (b.kind == BK_guildhall) return {{RM_hall, RM_office, RM_store}, {RM_council, RM_office, RM_chamber}};
  if (b.structureId == "lighthouse") return {};
  if (s == "forge" || s == "grand_forge") return {{RM_workroom, RM_store}, {RM_office, RM_store, RM_chamber}};
  return {{RM_workroom, RM_store}, {RM_workroom, RM_office, RM_store}};
}

// What stands in an open-air place of work. The front half is left free for the people.
void layYard(Building& b) {
  const std::string& s = b.spriteName;
  const float U = b.w * 0.5f, V = b.d * 0.5f;
  auto put = [&](uint8_t type, float u, float v, float w, float d) { b.furniture.push_back({type, 0, u, v, w, d}); };
  if (s == "mine") {
    put(FU_adit, 0.f, -V + 2.2f, 7.f, 4.4f);
    put(FU_spoil, -U + 2.4f, 0.5f, 4.2f, 4.f), put(FU_cart, U - 2.4f, -0.5f, 1.3f, 2.f), put(FU_timber, U - 2.4f, V - 1.6f, 3.4f, 1.2f);
  } else if (s == "quarry") {
    put(FU_rockface, 0.f, -V + 1.5f, b.w - 1.f, 3.f);
    put(FU_blocks, -U + 2.2f, 0.f, 2.8f, 1.8f), put(FU_blocks, U - 3.f, 1.f, 2.4f, 1.6f), put(FU_cart, 0.8f, V - 1.8f, 1.3f, 2.f), put(FU_spoil, U - 2.f, V - 2.f, 3.f, 2.6f);
  } else if (s == "clay_pit") {
    put(FU_claypit, 0.f, -V * 0.35f, b.w * 0.55f, b.d * 0.5f);
    put(FU_spoil, -U + 1.6f, V - 1.8f, 2.8f, 2.4f), put(FU_cart, U - 1.6f, V - 1.8f, 1.3f, 2.f);
  } else if (s == "charcoal_clamp") {
    put(FU_clamp, -U * 0.45f, -V * 0.4f, 4.2f, 4.2f), put(FU_clamp, U * 0.5f, -V * 0.35f, 3.6f, 3.6f), put(FU_timber, U * 0.2f, V - 1.2f, 3.4f, 1.2f);
  } else if (s == "kiln_yard") {
    put(FU_kiln, -U * 0.5f, -V + 2.f, 3.2f, 3.2f), put(FU_kiln, U * 0.45f, -V + 2.f, 3.2f, 3.2f);
    put(FU_blocks, -U + 1.6f, V - 1.6f, 2.f, 1.4f), put(FU_timber, U - 2.2f, V - 1.4f, 3.f, 1.1f), put(FU_spoil, 0.f, V - 2.f, 2.2f, 1.8f);
  } else if (s == "building_site") {
    put(FU_scaffold, 0.f, -V * 0.30f, b.w - 1.2f, b.d * 0.52f);
    put(FU_blocks, -U + 1.4f, V - 1.4f, 1.8f, 1.2f), put(FU_timber, U - 1.9f, V - 1.2f, 2.8f, 1.f);
  } else if (s == "boatyard") {
    put(FU_hull, 0.f, -V * 0.25f, 3.4f, 9.f), put(FU_timber, -U + 1.8f, V * 0.4f, 1.2f, 3.6f), put(FU_vat, U - 1.4f, V * 0.4f, 1.2f, 1.2f), put(FU_workbench, U - 1.6f, -V * 0.4f, 0.8f, 2.f);
  } else if (s == "ropewalk") {
    put(FU_ropewalk, 0.f, -V + 1.2f, b.w - 1.f, 1.f), put(FU_vat, -U + 1.2f, V - 1.2f, 1.2f, 1.2f);
  } else if (s == "tenter_ground") {
    for (int k = 0; k < 3; ++k) put(FU_tenter, 0.f, -V + 1.4f + (b.d - 4.f) * (float)k / 2.f, b.w - 4.f, 0.3f);
  } else if (s == "saltern") {
    for (int k = 0; k < 4; ++k) put(FU_pans, (k & 1 ? 0.5f : -0.5f) * U, (k & 2 ? 0.05f : -0.6f) * V, U * 0.8f, V * 0.5f);
    put(FU_sack, U - 0.8f, V - 0.8f, 0.7f, 0.7f), put(FU_sack, U - 1.7f, V - 0.8f, 0.7f, 0.7f);
  } else if (s == "training_yard") {
    for (float side : {-1.f, 1.f}) put(FU_fence, side * (U - 0.1f), 0.f, 0.2f, b.d), put(FU_fence, side * (U * 0.5f + 0.8f), V - 0.1f, U - 1.6f, 0.2f);
    put(FU_fence, 0.f, -V + 0.1f, b.w, 0.2f);
    for (int k = -1; k <= 1; ++k) put(FU_dummy, (float)k * U * 0.55f, -V * 0.35f, 0.7f, 0.5f);
  }
}

bool enterable(const Building& b) {
  static const char* kOpen[] = {"well", "cistern", "dock", "ship", "lighthouse"};
  if (!b.solid || std::min(b.w, b.d) < 5.f || b.spriteName == "windmill") return false;
  for (auto* o : kOpen)
    if (b.structureId == o || b.spriteName == o) return false;
  return true;
}

// How many rooms each of so many rows gets, for n in all.
int inRow(int n, int rows, int row) { return n / rows + (row < n % rows ? 1 : 0); }

// A flight of stairs along one side wall of the front room, as steep as the depth of the building asks for.
void placeStairs(Building& b, float U, float V) {
  constexpr float kWide = 1.05f, kFoot = 1.15f, kBehind = 2.4f;  // kFoot: to the front wall; kBehind: a row of rooms
  const float rise = floorLevel(b, 1) - b.floorY;
  Stairs& s = b.stairs;
  s.side = hash64((uint64_t)b.id * 31u + 5u) & 1 ? 1 : -1;
  s.u0 = s.side > 0 ? U - kWide : -U;
  s.u1 = s.u0 + kWide;
  s.v1 = V - kFoot;
  s.v0 = s.v1 - std::min(rise * 1.2f, s.v1 + V - kBehind);
}

// Upstairs a landing runs along the stairs from the back wall to the front, and the rooms open off it.
void layUpperFloor(Building& b, const std::vector<uint8_t>& want, float U, float V, Rng& rng) {
  const Stairs& st = b.stairs;
  const float side = (float)st.side, pass = b.w < 8.f ? 1.1f : 1.4f;
  const float edge = st.inner() - side * pass;  // between the landing and the rooms
  b.rooms.push_back({RM_landing, std::min(edge, side * U), -V, std::max(edge, side * U), V, 1});
  const float wide = std::fabs(edge + side * U), deep = 2.f * V;
  const int perRow = std::max(1, (int)((wide + 0.1f) / 2.6f)), most = std::max(1, (int)(deep / 2.4f));
  const int count = std::min((int)want.size(), perRow * most);
  // as many rooms as can be have a door of their own to the landing
  const int rows = std::clamp((int)std::lround(deep / 3.3f), (count + perRow - 1) / perRow, std::min(count, most));
  int next = 0;
  for (int r = 0; r < rows; ++r) {
    const float v0 = -V + deep * (float)r / (float)rows, v1 = -V + deep * (float)(r + 1) / (float)rows;
    if (r > 0) b.partitions.push_back({std::min(edge, -side * U), v0, std::max(edge, -side * U), v0, 0.f, 0.f, 1});
    const int n = inRow(count, rows, r);
    float at = edge;
    for (int k = 0; k < n; ++k) {
      const float to = k == n - 1 ? -side * U : edge - side * wide * (float)(k + 1) / (float)n;
      b.rooms.push_back({want[(size_t)next++], std::min(at, to), v0, std::max(at, to), v1, 1});
      const float door = v0 + (v1 - v0) * (rng.chance(0.5f) ? 0.38f : 0.62f);
      b.partitions.push_back({at, v0, at, v1, door - 0.5f, door + 0.5f, 1});
      at = to;
    }
  }
}

}  // namespace

bool isYard(const std::string& sprite) {
  static const char* kYards[] = {"mine", "quarry", "clay_pit", "charcoal_clamp", "kiln_yard", "building_site", "boatyard", "ropewalk", "tenter_ground", "saltern", "training_yard"};
  return std::any_of(std::begin(kYards), std::end(kYards), [&](const char* y) { return sprite == y; });
}

bool isMasonry(const std::string& sprite) {
  static const char* kStone[] = {"house_large", "tenement", "bakehouse", "temple", "manor", "town_hall", "courthouse", "guild_hall", "guild_hall_smith", "forge", "grand_forge", "granary", "wizard_tower", "library",
                                 "crypt", "ossuary", "dark_spire", "watchtower", "watch_keep", "citadel", "barracks", "armory", "watch_house", "jail", "fire_station", "cistern", "trophy_hall"};
  return std::any_of(std::begin(kStone), std::end(kStone), [&](const char* s) { return sprite == s; });
}

int gearType(const std::string& name) {
  return name == "still" ? FU_still : (name == "oven" ? FU_oven : (name == "loom" ? FU_loom : (name == "vat" ? FU_vat : (name == "press" ? FU_press : -1))));
}

void fitOut(Building& home, const std::string& gear) {
  const int type = gearType(gear);
  if (type < 0 || home.rooms.empty()) return;
  for (auto& f : home.furniture)
    if (f.type == type) return;
  Rng rng = Rng::fromSeed(hash64((uint64_t)home.id * 7919u + (uint64_t)type), 78);
  Furnisher f{home, rng};
  for (uint8_t kind : {RM_workroom, RM_kitchen, RM_store, RM_hall, RM_shop})
    for (int i = 0; i < (int)home.rooms.size(); ++i) {
      if (home.rooms[(size_t)i].type != kind || home.rooms[(size_t)i].floor != 0) continue;
      if (!f.wall(i, (uint8_t)type, type == FU_loom ? 1.4f : 1.f, type == FU_loom ? 0.9f : 0.8f)) continue;
      const std::vector<char> ok = reachableRooms(home);
      if (std::find(ok.begin(), ok.end(), 0) == ok.end()) return;
      home.furniture.pop_back();
    }
}

void finishBuilding(const World& w, Building& b) {
  b.stairs = {};
  b.rooms.clear(), b.partitions.clear(), b.furniture.clear();
  float lo = 1e30f, hi = -1e30f;
  const float fx = std::cos(b.rot), fy = std::sin(b.rot);
  for (int i = -2; i <= 2; ++i)
    for (int j = -2; j <= 2; ++j) {
      const float u = b.w * 0.25f * (float)i, v = b.d * 0.25f * (float)j;
      const float h = w.surfaceAt(b.x - fy * u + fx * v, b.y + fx * u + fy * v);
      lo = std::min(lo, h), hi = std::max(hi, h);
    }
  b.baseY = lo - 0.35f;
  b.floorY = hi + 0.12f;
  b.yard = isYard(b.spriteName);
  if (b.yard) return layYard(b);
  if (!enterable(b)) return;
  const Wanted wanted = wantedRooms(b);
  const std::vector<uint8_t>& want = wanted.ground;
  if (want.empty()) return;
  Rng rng = Rng::fromSeed(hash64((uint64_t)b.id * 7919u + 13u), 77);
  const float U = b.w * 0.5f - kWall, V = b.d * 0.5f - kWall;
  placeStairs(b, U, V);
  // The front room takes the full width, and the stairs; the others lie behind it in rows, each entered from the row
  // before. Houses of the period had no corridors: one walked through one room to reach the next.
  const int perRow = std::max(1, (int)((2.f * U + 0.1f) / 2.5f));
  const int behind = (int)want.size() - 1;
  const float total = 2.f * V;
  const bool grand = b.kind != BK_home && b.kind != BK_farmhouse;
  int rows = (behind + perRow - 1) / perRow;
  const float minFront = std::max(V - b.stairs.v0, want[0] == RM_nave ? total * 0.7f : (grand ? total * 0.42f : 3.f));
  rows = std::min(rows, (int)((total - minFront) / 2.35f));
  if (rows <= 0) {
    b.rooms.push_back({want[0], -U, -V, U, V});
  } else {
    float back = std::min(rows * (grand ? 3.6f : 3.1f), total - minFront);
    if (b.stairs.v0 + V - back < 1.3f) back = b.stairs.v0 + V;  // no nook behind the stairs that nobody could use
    const float rowD = back / (float)rows;
    float v1 = V, v0 = -V + back;
    b.rooms.push_back({want[0], -U, v0, U, v1});
    int next = 1, rowStart = 0, rowCount = 1;
    for (int r = 0; r < rows; ++r) {
      const int left = std::min((int)want.size(), 1 + rows * perRow) - next;
      const int n = std::min(perRow, (left + (rows - r) - 1) / (rows - r));
      if (n <= 0) break;
      const float top = v0;
      v0 = top - rowD;
      const int start = (int)b.rooms.size();
      float u = -U;
      for (int k = 0; k < n; ++k) {
        float u1 = k == n - 1 ? U : -U + 2.f * U * (float)(k + 1) / (float)n + rng.range(-0.12f, 0.12f);
        b.rooms.push_back({want[(size_t)next++], u, v0, u1, top});
        // door in the wall towards the previous row, opposite the room it shares most of that wall with
        int parent = rowStart;
        float best = -1;
        for (int q = rowStart; q < rowStart + rowCount; ++q) {
          const float ov = std::min(u1, b.rooms[(size_t)q].u1) - std::max(u, b.rooms[(size_t)q].u0);
          if (ov > best) best = ov, parent = q;
        }
        float a = std::max(u, b.rooms[(size_t)parent].u0) + 0.75f, z = std::min(u1, b.rooms[(size_t)parent].u1) - 0.75f;
        if (r == 0 && top > b.stairs.v0 - 1.2f) {  // the stairs stand against this wall
          if (b.stairs.side > 0) z = std::min(z, b.stairs.u0 - 0.65f);
          else a = std::max(a, b.stairs.u1 + 0.65f);
        }
        const float m = z > a ? (rng.chance(0.5f) ? a + (z - a) * 0.15f : z - (z - a) * 0.15f) : (a + z) * 0.5f;
        b.partitions.push_back({u, top, u1, top, m - 0.5f, m + 0.5f});
        if (k < n - 1) b.partitions.push_back({u1, v0, u1, top, 0.f, 0.f});
        u = u1;
      }
      rowStart = start, rowCount = n;
    }
  }
  layUpperFloor(b, wanted.upper, U, V, rng);
  Furnisher f{b, rng};
  for (int i = 0; i < (int)b.rooms.size(); ++i) f.furnish(i);
  clearTheWay(b);
}

void placeLanterns(const World& w, Settlement& s) {
  std::vector<StreetLantern> all;
  std::vector<Vec2> doors;
  for (auto& b : w.buildings)
    if (b.settlement == s.id && b.village < 0) doors.push_back({b.doorX, b.doorY});
  auto add = [&](Vec2 pos, Vec2 towards) {  // towards: the middle of the street
    const Vec2 d = towards - pos;
    const float len = std::max(0.01f, dist(towards, pos));
    const Vec2 stand = pos + d * (std::min(0.8f, len) / len);
    if (!dryGround(w, pos) || w.blocked(pos.x, pos.y, 0.15f, false) || w.blocked(stand.x, stand.y, 0.3f)) return;
    for (auto& l : all)
      if (dist2(l.pos, pos) < 15.f * 15.f) return;
    for (auto& q : doors)
      if (dist2(q, pos) < 1.5f * 1.5f) return;
    all.push_back({pos, stand, false});
  };
  const float kStep = 24.f;
  for (size_t i = 0; i < s.square.size(); ++i) {
    const Vec2 a = s.square[i], b = s.square[(i + 1) % s.square.size()];
    const int n = std::max(1, (int)std::lround(dist(a, b) / kStep));
    for (int k = 0; k < n; ++k) {
      const Vec2 p = a + (b - a) * ((float)k / (float)n), in = s.plaza - p;
      const float len = std::max(1.f, dist(p, s.plaza));
      add(p + in * (1.2f / len), s.plaza);
    }
  }
  for (size_t i = 0; i < s.lanes.size(); ++i) {
    const StreetLane& l = s.lanes[i];
    const float len = dist(l.a, l.b);
    const int n = std::max(1, (int)std::lround(len / kStep));
    const Vec2 d = (l.b - l.a) * (1.f / std::max(0.01f, len)), side{-d.y, d.x};
    for (int k = 0; k < n; ++k)
      for (float shift : {0.f, 1.8f, -1.8f, 3.4f}) {  // past a door, if there is one just there
        const Vec2 mid = l.a + d * (len * ((float)k + 0.5f) / (float)n + shift);
        const size_t before = all.size();
        const float out = ((int)i + k) % 2 ? l.half - 0.25f : 0.25f - l.half;
        add(mid + side * out, mid);
        if (all.size() > before) break;
      }
  }
  // a walk past all of them: always on to the nearest one left
  s.lanterns.clear();
  Vec2 at = s.plaza;
  while (!all.empty()) {
    size_t best = 0;
    for (size_t i = 1; i < all.size(); ++i)
      if (dist2(all[i].pos, at) < dist2(all[best].pos, at)) best = i;
    at = all[best].pos;
    s.lanterns.push_back(all[best]);
    all.erase(all.begin() + (std::ptrdiff_t)best);
  }
}

}  // namespace town
