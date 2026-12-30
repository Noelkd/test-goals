#include "world/signposts.h"

#include <algorithm>
#include <cmath>
#include <queue>

#include "core/util.h"

namespace signposts {
namespace {

constexpr float kFar = 1e30f, kMile = 1609.f;
constexpr float kBeside = 5.5f;       // from the middle of the road
constexpr float kApart = 220.f;       // between two posts
constexpr float kSameWay = 0.8f;      // cosine: two arms that point closer together than this go the same way
constexpr int kAhead = 4;             // cells along the road that an arm looks
constexpr int kPerWay = 2, kArms = 7;

const int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, kDy[8] = {0, 0, 1, -1, 1, -1, 1, -1};

struct Net {
  const World& w;
  std::vector<int> cells, at;            // the road cells, and the place of each cell among them, or -1
  std::vector<std::vector<float>> dist;  // metres by road from each place to every road cell

  explicit Net(const World& world) : w(world), at((size_t)w.S * w.S, -1) {
    for (size_t i = 0; i < at.size(); ++i)
      if (w.roadFlag[i]) at[i] = (int)cells.size(), cells.push_back((int)i);
  }
  int x(int k) const { return cells[(size_t)k] % w.S; }
  int y(int k) const { return cells[(size_t)k] / w.S; }
  Vec2 pos(int k) const { return w.cellCenter(x(k), y(k)); }
  int beside(int k, int d) const {
    const int cx = x(k) + kDx[d], cy = y(k) + kDy[d];
    return cx < 0 || cy < 0 || cx >= w.S || cy >= w.S ? -1 : at[(size_t)cy * w.S + cx];
  }
  std::vector<float> from(const Vec2& centre) const {
    std::vector<float> d(cells.size(), kFar);
    const int cx = std::clamp(w.toCell(centre.x), 0, w.S - 1), cy = std::clamp(w.toCell(centre.y), 0, w.S - 1), start = at[(size_t)cy * w.S + cx];
    if (start < 0) return d;
    using Q = std::pair<float, int>;
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> open;
    open.push({d[(size_t)start] = 0.f, start});
    while (!open.empty()) {
      const auto [far, k] = open.top();
      open.pop();
      if (far > d[(size_t)k]) continue;
      for (int q = 0; q < 8; ++q)
        if (const int n = beside(k, q); n >= 0)
          if (const float to = far + w.cell * (q < 4 ? 1.f : 1.41421f); to < d[(size_t)n]) open.push({d[(size_t)n] = to, n});
    }
    return d;
  }
  // Which way the road to a place goes from here.
  Vec2 towards(int k, const std::vector<float>& d) const {
    int to = k;
    for (int step = 0; step < kAhead; ++step) {
      int best = to;
      for (int q = 0; q < 8; ++q)
        if (const int n = beside(to, q); n >= 0 && d[(size_t)n] < d[(size_t)best]) best = n;
      to = best;
    }
    const Vec2 v = pos(to) - pos(k);
    const float len = std::hypot(v.x, v.y);
    return len > 0.f ? v * (1.f / len) : Vec2{};
  }
  // How many roads meet here: the parts into which the road falls a few cells away.
  int ways(int k) const {
    constexpr int R = kAhead, W = 2 * R + 1;
    int seen[W * W] = {};  // 1: road reached from here, 2: counted
    auto id = [&](int n) { return (y(n) - y(k) + R) * W + x(n) - x(k) + R; };
    auto away = [&](int n) { return std::max(std::abs(x(n) - x(k)), std::abs(y(n) - y(k))); };
    std::vector<int> todo{k}, rim;
    seen[id(k)] = 1;
    for (size_t i = 0; i < todo.size(); ++i)
      for (int q = 0; q < 8; ++q)
        if (const int n = beside(todo[i], q); n >= 0 && away(n) <= R && !seen[id(n)]) {
          seen[id(n)] = 1, todo.push_back(n);
          if (away(n) == R) rim.push_back(n);
        }
    int count = 0;
    for (int first : rim) {
      if (seen[id(first)] == 2) continue;
      ++count;
      std::vector<int> part{first};
      seen[id(first)] = 2;
      for (size_t i = 0; i < part.size(); ++i)
        for (int q = 0; q < 8; ++q)
          if (const int n = beside(part[i], q); n >= 0 && away(n) == R && seen[id(n)] == 1) seen[id(n)] = 2, part.push_back(n);
    }
    return count;
  }
};

float cosine(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }

}  // namespace

void plant(World& w) {
  w.signposts.clear();
  Net net(w);
  const std::vector<const Settlement*> places = w.places();
  for (const Settlement* s : places) net.dist.push_back(net.from(s->center));

  auto far = [&](const Vec2& p) {
    return std::none_of(w.signposts.begin(), w.signposts.end(), [&](const Signpost& o) { return dist2(o.pos, p) < kApart * kApart; });
  };
  auto raise = [&](int k, size_t leastWays) {
    struct Arm { SignArm arm; bool town; };
    std::vector<Arm> all;
    for (size_t i = 0; i < places.size(); ++i) {
      const float d = net.dist[i][(size_t)k];
      if (d >= kFar || d <= 0.f) continue;
      all.push_back({{net.towards(k, net.dist[i]), places[i]->name, d}, places[i]->town < 0});
    }
    std::sort(all.begin(), all.end(), [](const Arm& a, const Arm& b) { return a.arm.metres < b.arm.metres; });
    // for each way the first place one comes to, and the first town after that
    struct Way { Vec2 dir; int arms = 0; };
    std::vector<Way> ways;
    std::vector<SignArm> first, more;
    for (const Arm& a : all) {
      auto it = std::find_if(ways.begin(), ways.end(), [&](const Way& q) { return cosine(q.dir, a.arm.dir) > kSameWay; });
      if (it == ways.end()) ways.push_back({a.arm.dir, 1}), first.push_back(a.arm);
      else if (it->arms < kPerWay && a.town) ++it->arms, more.push_back(a.arm);
    }
    if (ways.size() < leastWays) return false;
    for (const SignArm& a : more)
      if (first.size() < (size_t)kArms) first.push_back(a);
    std::sort(first.begin(), first.end(), [](const SignArm& a, const SignArm& b) { return a.metres < b.metres; });
    // beside the road, in the widest gap between the ways
    const Vec2 mid = net.pos(k);
    float best = kFar;
    Vec2 at;
    for (int q = 0; q < 24; ++q) {
      const float a = (float)q * 6.2831853f / 24.f;
      const Vec2 out{std::cos(a), std::sin(a)}, p = mid + out * kBeside;
      if (w.isWaterCell(w.toCell(p.x), w.toCell(p.y)) || w.heightAt(p.x, p.y) < 0.4f || w.buildingAt(p.x, p.y, 2.5f) >= 0 || w.atCaveMouth(p.x, p.y, 4.f)) continue;
      float near = -1.f;
      for (const Way& v : ways) near = std::max(near, cosine(out, v.dir));
      if (near < best - 1e-4f) best = near, at = p;
    }
    if (best >= kFar) return false;
    w.signposts.push_back({at, std::move(first)});
    return true;
  };

  // where the roads leave a place, just past the last houses
  for (const Settlement* s : places) {
    std::vector<int> out;
    for (int k = 0; k < (int)net.cells.size(); ++k)
      if (const float d = dist(net.pos(k), s->center); d > s->radius + 15.f && d < s->radius + 120.f) out.push_back(k);
    std::sort(out.begin(), out.end(), [&](int a, int b) { return dist2(net.pos(a), s->center) < dist2(net.pos(b), s->center); });
    for (int k : out)
      if (far(net.pos(k))) raise(k, 2);
  }
  // where they fork: of the cells about a fork the one in the middle
  std::vector<int> forks;
  for (int k = 0; k < (int)net.cells.size(); ++k) {
    const Vec2 p = net.pos(k);
    if (std::any_of(places.begin(), places.end(), [&](const Settlement* s) { return dist(p, s->center) < s->radius + 60.f; })) continue;
    if (net.ways(k) >= 3) forks.push_back(k);
  }
  std::vector<uint8_t> done(forks.size(), 0);
  for (size_t i = 0; i < forks.size(); ++i) {
    if (done[i]) continue;
    std::vector<int> about;
    Vec2 mean;
    for (size_t j = i; j < forks.size(); ++j)
      if (!done[j] && dist(net.pos(forks[i]), net.pos(forks[j])) < w.cell * 6.5f) done[j] = 1, about.push_back(forks[j]), mean = mean + net.pos(forks[j]);
    mean = mean * (1.f / (float)about.size());
    std::sort(about.begin(), about.end(), [&](int a, int b) { return dist2(net.pos(a), mean) < dist2(net.pos(b), mean); });
    for (int k : about)
      if (far(net.pos(k)) && raise(k, 3)) break;
  }
}

std::string distanceText(float metres) {
  const float m = metres / kMile;
  if (m < 0.3f) return "";
  if (m < 0.75f) return "half a mile";
  const int n = std::max(1, (int)std::lround(m));
  return n == 1 ? "1 mile" : util::fmt("%d miles", n);
}

Vec2 boardOf(const World& w, const Building& b) {
  const float u = -b.w * 0.5f + 1.2f, v = b.d * 0.5f - 0.15f;
  const std::vector<StreetLantern>& lanterns = w.place(b.settlement, b.village).lanterns;
  auto hidden = [&](float side) {
    return std::any_of(lanterns.begin(), lanterns.end(), [&](const StreetLantern& l) {
      const Vec2 q = b.toLocal(l.pos.x, l.pos.y);
      return std::fabs(q.x - side) < 1.3f && q.y > v - 1.f && q.y < v + 4.f;
    });
  };
  return b.toWorld(hidden(u) && !hidden(-u) ? -u : u, v);
}

}  // namespace signposts
