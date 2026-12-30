#include "world/climbs.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>

namespace climbs {

namespace {
// GUESS: metres and rise over run, picked by looking at the mountains the generator makes.
constexpr float kSteepFace = 0.85f;            // everywhere on a face; most of it is much steeper
constexpr float kLowest = 32.f, kHighest = 110.f;
constexpr float kCampRoom = 6.5f;              // round the fire, where the tents stand
constexpr float kApart = 500.f;                // from one face to the next
constexpr size_t kMost = 48;

bool wet(const World& w, Vec2 p) {
  const uint8_t b = w.biomeAt(p.x, p.y);
  return b == B_Sea || b == B_River || w.surfaceAt(p.x, p.y) < 0.4f;
}

float steepness(const World& w, Vec2 a, Vec2 b) {  // the worst of it on the way from a to b
  const float len = std::max(0.1f, dist(a, b));
  const int n = std::max(1, (int)std::ceil(len / 9.f));
  float worst = 0, last = w.surfaceAt(a.x, a.y);
  for (int i = 1; i <= n; ++i) {
    const float k = (float)i / (float)n, h = w.surfaceAt(a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k);
    worst = std::max(worst, std::fabs(h - last) / (len / (float)n));
    last = h;
  }
  return worst;
}

// The steep stretches of the straight line that goes up from `from` along `dir`: where one can walk no further, to where one can again.
struct Face { Vec2 foot, top; float rise; };
void facesAlong(const World& w, Vec2 from, Vec2 dir, float reach, std::vector<Face>& out) {
  constexpr float kStep = 3.f;
  auto h = [&](float d) { return w.surfaceAt(from.x + dir.x * d, from.y + dir.y * d); };
  float start = -1.f, last = h(0);
  bool walked = false;  // a stretch has to begin on ground where one can stand
  for (float d = kStep; d <= reach; d += kStep) {
    const float now = h(d), grade = (now - last) / kStep;
    last = now;
    if (grade > kSteepFace) {
      if (start < 0 && walked) start = d - kStep;
      walked = false;
      continue;
    }
    if (start >= 0 && std::fabs(grade) <= kSteepWalk) {
      const Face f{from + dir * start, from + dir * (d - kStep), h(d - kStep) - h(start)};
      if (f.rise >= kLowest && f.rise <= kHighest) out.push_back(f);
    }
    if (start < 0 || grade <= kSteepWalk) start = -1.f, walked = std::fabs(grade) <= kSteepWalk;
  }
}
}  // namespace

float uneven(const World& w, Vec2 p, float radius) {
  if (wet(w, p)) return 99.f;
  const float h = w.surfaceAt(p.x, p.y);
  float most = 0;
  for (int k = 0; k < 8; ++k) {
    const float a = 0.785398f * (float)k;
    const Vec2 q{p.x + std::cos(a) * radius, p.y + std::sin(a) * radius};
    if (wet(w, q)) return 99.f;
    most = std::max(most, std::fabs(w.surfaceAt(q.x, q.y) - h));
  }
  return w.buildingAt(p.x, p.y, radius + 2.f) >= 0 ? 99.f : most;
}

namespace {
bool trailOver(const World& w, float step, Vec2 from, Vec2 to, float most, std::vector<Vec2>& out, float steepest) {
  const int side = (int)(w.worldSizeMeters() / step);
  auto at = [&](int x, int y) { return Vec2{((float)x + 0.5f) * step, ((float)y + 0.5f) * step}; };
  auto cellOf = [&](Vec2 p) { return std::pair<int, int>{std::clamp((int)(p.x / step), 1, side - 2), std::clamp((int)(p.y / step), 1, side - 2)}; };
  const auto [sx, sy] = cellOf(from);
  const auto [tx, ty] = cellOf(to);
  struct Seen { float cost; int from; bool done; };
  std::unordered_map<int, Seen> seen;
  std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> open;
  const int start = sy * side + sx, goal = ty * side + tx;
  seen[start] = {0.f, -1, false};
  open.push({dist(from, to), start});
  while (!open.empty()) {
    const int i = open.top().second;
    open.pop();
    Seen& here = seen[i];
    if (here.done) continue;
    here.done = true;
    if (i == goal) break;
    const float cost = here.cost;
    const int x = i % side, y = i / side;
    const Vec2 p = i == start ? from : at(x, y);
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        const int nx = x + dx, ny = y + dy, k = ny * side + nx;
        if ((!dx && !dy) || nx < 1 || ny < 1 || nx >= side - 1 || ny >= side - 1) continue;
        const Vec2 q = k == goal ? to : at(nx, ny);
        const auto was = seen.find(k);
        if (was != seen.end() && was->second.done) continue;
        const uint8_t b = w.biomeAt(q.x, q.y);
        if (b == B_Sea) continue;
        const float steep = steepness(w, p, q);
        if (steep > steepest) continue;
        if (w.buildingAt(q.x, q.y, 1.5f) >= 0) continue;
        const bool bridge = w.bridgeFlag[(size_t)w.toCell(q.y) * (size_t)w.S + (size_t)w.toCell(q.x)] != 0;
        const float slow = 1.f + 2.5f * steep + (b == B_River && !bridge ? 9.f : 0.f);  // through a ford only where there is no way round
        const float c = cost + dist(p, q) * slow;
        if (c > most * 2.5f || (was != seen.end() && was->second.cost <= c)) continue;
        seen[k] = {c, i, false};
        open.push({c + dist(q, to), k});
      }
  }
  const auto end = seen.find(goal);
  if (end == seen.end() || !end->second.done) return false;
  std::vector<Vec2> back{to};
  for (int i = end->second.from; i >= 0; i = seen[i].from) back.push_back(i == start ? from : at(i % side, i / side));
  if (goal == start) back.push_back(from);
  std::reverse(back.begin(), back.end());
  // corners that can be cut are
  std::vector<Vec2> way{back[0]};
  for (size_t i = 0; i + 1 < back.size();) {
    size_t far = i + 1;
    for (size_t k = i + 2; k < back.size() && k < i + 9; ++k) {
      bool clear = steepness(w, back[i], back[k]) <= steepest;
      const int n = (int)std::ceil(dist(back[i], back[k]) / 5.f);
      for (int s = 1; s < n && clear; ++s) {
        const Vec2 q = back[i] + (back[k] - back[i]) * ((float)s / (float)n);
        const uint8_t b = w.biomeAt(q.x, q.y);
        clear = b != B_Sea && b != B_River && w.buildingAt(q.x, q.y, 1.5f) < 0;
      }
      if (clear) far = k;
    }
    way.push_back(back[far]);
    i = far;
  }
  float len = 0;
  for (size_t i = 1; i < way.size(); ++i) len += dist(way[i - 1], way[i]);
  if (len > most) return false;
  out = std::move(way);
  return true;
}
}  // namespace

bool trail(const World& w, Vec2 from, Vec2 to, float most, std::vector<Vec2>& out, float steep) {
  // for a long way the coarse grid will do; the fine one also finds ledges
  return (dist(from, to) > 1500.f && trailOver(w, w.cell, from, to, most, out, steep)) || trailOver(w, w.cell * 0.5f, from, to, most, out, steep);
}

void find(World& w) {
  w.climbs.clear();
  auto look = [&](Vec2 mid, bool gorge) {
    std::vector<Face> faces;
    for (int k = 0; k < 48; ++k) {
      const float a = 0.1309f * (float)k;
      const Vec2 out{std::cos(a), std::sin(a)};
      if (gorge) facesAlong(w, mid, out, 260.f, faces);
      else facesAlong(w, mid + out * 1100.f, out * -1.f, 1080.f, faces);
    }
    auto worth = [](const Face& f) { return 60.f * f.rise / dist(f.foot, f.top) + 0.5f * std::min(f.rise, 70.f); };  // steep rather than long
    std::sort(faces.begin(), faces.end(), [&](const Face& a, const Face& b) { return worth(a) > worth(b); });
    int tries = 0;
    for (const Face& f : faces) {
      const float run = dist(f.foot, f.top);
      const Vec2 up = (f.top - f.foot) * (1.f / run), below = f.foot - up * 3.f, above = f.top + up * 3.f;
      const Vec2 near = gorge ? above : below, far = gorge ? below : above;  // the end from which they come, and the other
      if (wet(w, near) || (wet(w, far) && !gorge)) continue;
      if (std::any_of(w.climbs.begin(), w.climbs.end(), [&](const ClimbSite& c) { return dist(c.foot, f.foot) < kApart; })) continue;
      if (++tries > 24) return;
      // the nearest level ground from which one can walk there
      std::vector<std::pair<float, Vec2>> spots;
      for (int i = 0; i < 260; ++i) {
        const float ang = 2.399963f * (float)i, d = 16.f + 1.5f * (float)i;
        const Vec2 p{near.x + std::cos(ang) * d, near.y + std::sin(ang) * d};
        if (std::min(dist(p, f.foot), dist(p, f.top)) < 14.f || w.atCaveMouth(p.x, p.y, 20.f)) continue;
        if (const float rough = uneven(w, p, kCampRoom); rough < 1.9f && w.buildingAt(p.x, p.y, 60.f) < 0) spots.push_back({rough * 60.f + d, p});
      }
      std::sort(spots.begin(), spots.end(), [](const auto& p, const auto& q) { return p.first < q.first; });
      ClimbSite site;
      bool found = false;
      for (size_t i = 0; i < spots.size() && i < 24 && !found; i += 6) found = trail(w, spots[i].second, near, 900.f, site.way), site.camp = spots[i].second;
      if (!found) continue;
      site.gorge = gorge, site.foot = f.foot, site.top = f.top, site.rise = f.rise, site.beyond = far;
      // there they look round, on the most level ground close by
      float flat = 1e9f;
      for (int s = 0; s < 40; ++s) {
        const float ang = 2.399963f * (float)s, d = 2.f + 0.5f * (float)s;
        const Vec2 p{far.x + std::cos(ang) * d, far.y + std::sin(ang) * d};
        const float rough = uneven(w, p, 2.f) - 0.08f * d;
        if (rough < flat && !wet(w, p) && steepness(w, far, p) <= kSteepWalk) flat = rough, site.beyond = p;
      }
      w.climbs.push_back(std::move(site));
      return;
    }
  };
  for (const Vec2& g : w.gorges)
    if (w.climbs.size() < kMost) look(g, true);
  for (const Vec2& p : w.peaks)
    if (w.climbs.size() < kMost) look(p, false);
}

}  // namespace climbs
