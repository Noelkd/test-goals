#include "world/landforms.h"

#include <algorithm>
#include <cmath>
#include <queue>

namespace land {

namespace {

// GUESS: heights in metres, picked by looking at the island; to be tuned by playing.
constexpr float kPlainShare = 0.40f;     // of the land; hills begin beyond it
constexpr float kHillHeight = 80.f;      // from the hollows to the tops of the rolling hills
constexpr float kMountainHeight = 900.f; // of the highest ridges, at mountains = 1
constexpr float kGorgeDepth = 95.f;      // how far a river cuts into the mountains
constexpr float kGorgeWall = 1.9f;       // rise over run of a gorge's sides
constexpr float kValleyWall = 0.20f;     // ... and of a valley in soft ground
constexpr float kSteepestRoad = 0.13f;

}  // namespace

void raise(World& w, const Noise& n, ThreadPool& pool, std::vector<float>& open) {
  const WorldParams& p = w.params;
  const int S = w.S;
  const size_t N = (size_t)S * S;
  const float inv = 2.0f / (float)S;
  std::vector<float> mask(N), rough(N), outer(N);
  pool.parallelFor((size_t)S, 16, [&](size_t y, int) {
    for (int x = 0; x < S; ++x) {
      const size_t i = y * (size_t)S + (size_t)x;
      const float nx = ((float)x + 0.5f) * inv - 1.f, ny = ((float)y + 0.5f) * inv - 1.f;
      const float warp = p.coastRoughness * ((n.fbm(nx * 2.1f + 3.7f, ny * 2.1f + 1.3f, 4) - 0.5f) * 0.46f + (n.value(nx * 7.3f + 11.f, ny * 7.3f + 5.f) - 0.5f) * 0.07f);
      const float d = std::sqrt(nx * nx + ny * ny) / std::max(0.3f, p.islandRadius) + warp;
      mask[i] = smoothBetween(1.0f, 0.87f, d);
      outer[i] = std::max(0.f, d - 1.06f);
      rough[i] = n.fbm((float)x * 0.0062f + 40.f, (float)y * 0.0062f + 70.f, 3);
    }
  });
  std::vector<float> rank;
  for (size_t i = 0; i < N; i += 3)
    if (mask[i] > 0.6f) rank.push_back(rough[i]);
  std::sort(rank.begin(), rank.end());
  auto at = [&](float share) { return rank.empty() ? 0.5f : rank[(size_t)(std::clamp(share, 0.f, 1.f) * (float)(rank.size() - 1))]; };
  const float plainEnd = at(kPlainShare - 0.09f), hillsBegin = at(kPlainShare + 0.12f);
  const float foot = at(1.f - 0.50f * p.mountains), high = at(1.f - 0.10f * p.mountains) + 1e-4f;

  open.assign(N, 0.f);
  std::vector<float> h(N);
  pool.parallelFor((size_t)S, 16, [&](size_t yy, int) {
    for (int x = 0; x < S; ++x) {
      const size_t i = yy * (size_t)S + (size_t)x;
      const float fx = (float)x, fy = (float)yy;
      const float hilly = smoothBetween(plainEnd, hillsBegin, rough[i]);
      const float range = p.mountains > 0.f ? smoothBetween(foot, high, rough[i]) * smoothBetween(0.05f, 0.75f, mask[i]) : 0.f;
      open[i] = 1.f - hilly;
      float land = 3.5f + 9.f * n.fbm(fx * 0.017f + 2.5f, fy * 0.017f + 8.5f, 3) + 1.6f * n.value(fx * 0.11f + 7.f, fy * 0.11f + 3.f);
      // round tops and round hollows, a few hundred metres from one to the next
      const float swell = n.fbm(fx * 0.085f + 12.f, fy * 0.085f + 51.f, 2), broad = n.fbm(fx * 0.021f + 81.f, fy * 0.021f + 19.f, 2);
      land += hilly * (kHillHeight * smoothBetween(0.18f, 0.82f, swell) * (0.45f + 0.75f * broad) + 26.f * broad);
      if (range > 0.f) {
        // crests that wander, with spurs running down from them
        const float bx = (n.value(fx * 0.024f + 3.f, fy * 0.024f + 6.f) - 0.5f) * 26.f, by = (n.value(fx * 0.024f + 91.f, fy * 0.024f + 44.f) - 0.5f) * 26.f;
        const float ridge = n.ridged((fx + bx) * 0.021f + 5.f, (fy + by) * 0.021f + 9.f, 5);
        const float crag = n.ridged(fx * 0.17f + 23.f, fy * 0.17f + 37.f, 2);
        land += range * (55.f + kMountainHeight * std::sqrt(p.mountains) * ridge * (0.30f + 0.70f * range) + 34.f * crag * ridge);
      }
      h[i] = mask[i] * land - (1.f - mask[i]) * 26.f - outer[i] * 30.f;
    }
  });
  // light 3x3 smoothing
  pool.parallelFor((size_t)S, 16, [&](size_t y, int) {
    for (int x = 0; x < S; ++x) {
      float s = 0, ws = 0;
      for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
          const int qx = std::clamp(x + dx, 0, S - 1), qy = std::clamp((int)y + dy, 0, S - 1);
          const float k = (dx == 0 ? 2.f : 1.f) * (dy == 0 ? 2.f : 1.f);
          s += h[(size_t)qy * S + (size_t)qx] * k;
          ws += k;
        }
      w.height[y * (size_t)S + (size_t)x] = s / ws;
    }
  });
}

// ---------------------------------------------------------------- rivers

int carveRivers(World& w, const Noise& n) {
  const WorldParams& p = w.params;
  const int S = w.S;
  const size_t N = (size_t)S * S;
  // Flood the island from the sea, always through the lowest gap: `down` then leads from everywhere to the
  // sea by the way that water would take.
  std::vector<int32_t> down(N, -1);
  std::vector<float> level(N, 0.f);
  std::vector<uint8_t> seen(N, 0);
  using Q = std::pair<float, int32_t>;
  std::priority_queue<Q, std::vector<Q>, std::greater<Q>> shore;
  for (int y = 0; y < S; ++y)
    for (int x = 0; x < S; ++x) {
      const size_t i = (size_t)y * S + (size_t)x;
      if (w.height[i] > 0.f && x > 0 && y > 0 && x < S - 1 && y < S - 1) continue;
      seen[i] = 1;
      if (w.hClamp(x + 1, y) > 0.f || w.hClamp(x - 1, y) > 0.f || w.hClamp(x, y + 1) > 0.f || w.hClamp(x, y - 1) > 0.f) shore.push({0.f, (int32_t)i});
    }
  while (!shore.empty()) {
    const auto [lv, i] = shore.top();
    shore.pop();
    const int cx = i % S, cy = i / S;
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        const int x = cx + dx, y = cy + dy;
        if ((!dx && !dy) || x < 0 || y < 0 || x >= S || y >= S) continue;
        const size_t k = (size_t)y * S + (size_t)x;
        if (seen[k]) continue;
        seen[k] = 1;
        down[k] = i;
        level[k] = std::max(lv + 0.002f, w.height[k] + 5.f * n.value((float)x * 0.22f + 5.f, (float)y * 0.22f + 2.f) + 11.f * n.value((float)x * 0.07f + 25.f, (float)y * 0.07f + 12.f));  // so that they wind on flat land
        shore.push({level[k], (int32_t)k});
      }
  }

  const std::vector<float> before = w.height;
  std::vector<float> bedAt(N, -1.f);  // level of the river in the cells on its middle line
  Rng r = Rng::fromSeed(p.seed, 707);
  std::vector<std::pair<int, int>> sources;
  const float inner = p.islandRadius * 0.72f;
  int made = 0;
  for (int k = 0; k < p.riverCount * 6 && made < p.riverCount; ++k) {
    int bx = -1, by = -1;
    float best = 14.f;
    for (int t = 0; t < 160; ++t) {  // a high place, away from the other springs, far inside the mountains
      const int x = (int)((r.range(-inner, inner) * 0.5f + 0.5f) * (float)S), y = (int)((r.range(-inner, inner) * 0.5f + 0.5f) * (float)S);
      if (x < 4 || y < 4 || x >= S - 4 || y >= S - 4) continue;
      const float h = before[(size_t)y * S + (size_t)x];
      if (h <= 14.f) continue;
      float worth = std::min(h, 120.f);
      if (h > 90.f)
        for (int32_t i = (int32_t)(y * S + x), left = 400; i >= 0 && left > 0 && before[(size_t)i] > 60.f && bedAt[(size_t)i] < 0.f; i = down[(size_t)i], --left) worth += 8.f;
      if (worth <= best) continue;
      bool apart = true;
      for (auto& q : sources) apart = apart && std::abs(q.first - x) + std::abs(q.second - y) > S / 9;
      if (apart) best = worth, bx = x, by = y;
    }
    if (bx < 0) continue;
    std::vector<int32_t> path;
    float mouth = 0.35f;
    for (int32_t i = (int32_t)(by * S + bx); i >= 0; i = down[(size_t)i]) {
      if (before[(size_t)i] < 0.1f) break;
      path.push_back(i);
      if (bedAt[(size_t)i] >= 0.f) {  // flows into another river
        mouth = bedAt[(size_t)i];
        break;
      }
    }
    sources.push_back({bx, by});
    const int np = (int)path.size();
    if (np < S / 16) continue;
    // The bed never climbs. It is cut deepest where the river has high land to come through.
    std::vector<float> bed((size_t)np), cut((size_t)np), wide((size_t)np), rock((size_t)np);
    float low = 1e9f;
    for (int i = 0; i < np; ++i) {
      const int x = path[(size_t)i] % S, y = path[(size_t)i] / S;
      float around = 0;  // how high the land stands around the river here
      for (int a = 0; a < 8; ++a) {
        const float ang = (float)a * 0.7853982f;
        around += w.hClamp(x + (int)std::lround(std::cos(ang) * 6.f), y + (int)std::lround(std::sin(ang) * 6.f)) / 8.f;
      }
      const float hard = smoothBetween(45.f, 120.f, around);
      const float t = (float)i / (float)np;
      rock[(size_t)i] = hard;
      cut[(size_t)i] = 2.f + p.riverWidth * 0.8f + kGorgeDepth * hard * smoothBetween(0.f, 14.f, (float)i) * (0.65f + 0.5f * n.value((float)i * 0.03f, (float)made * 7.f));
      wide[(size_t)i] = p.riverWidth * (0.5f + 0.6f * t);
      low = std::min(low, before[(size_t)path[(size_t)i]]);
      bed[(size_t)i] = low - cut[(size_t)i];
    }
    bed[(size_t)np - 1] = mouth;
    for (int i = np - 2; i >= 0; --i) bed[(size_t)i] = std::max({bed[(size_t)i], bed[(size_t)i + 1] + 0.01f, 0.35f});
    int gorge = 0;
    for (int i = 0; i < np; ++i) {
      const int px = path[(size_t)i] % S, py = path[(size_t)i] / S;
      const float b = bed[(size_t)i], deep = before[(size_t)path[(size_t)i]] - b, g = smoothBetween(14.f, 42.f, deep);
      const float ww = wide[(size_t)i] * (1.f - 0.62f * g), wall = kValleyWall + (kGorgeWall - kValleyWall) * std::max(g, rock[(size_t)i]);
      const int rad = std::clamp((int)std::ceil(ww + (deep + 40.f) / (wall * w.cell)), 2, 14);
      for (int y = std::max(1, py - rad); y <= std::min(S - 2, py + rad); ++y)
        for (int x = std::max(1, px - rad); x <= std::min(S - 2, px + rad); ++x) {
          const size_t q = (size_t)y * S + (size_t)x;
          if (before[q] < 0.2f) continue;
          const float d = std::sqrt((float)((x - px) * (x - px) + (y - py) * (y - py)));
          const float rim = std::max(0.f, d - ((float)rad - 4.f));  // runs out into the land around it
          const float bank = b + std::max(0.f, d - ww) * w.cell * wall * (1.f + 0.5f * g * (n.value((float)x * 0.4f, (float)y * 0.4f) - 0.5f)) + rim * rim * 12.f;
          w.height[q] = std::min(w.height[q], std::max(bank, 0.35f));
          if (d <= ww * 0.62f + 0.5f) w.riverFlag[q] = 1;
        }
      bedAt[(size_t)path[(size_t)i]] = b;
      if (g > 0.95f && deep > 45.f) {
        if (++gorge % 24 == 12) w.gorges.push_back(w.cellCenter(px, py));  // one mark every 800 m or so
      }
    }
    ++made;
  }
  // only where high ground really stands on both sides, now that everything is carved
  std::erase_if(w.gorges, [&](const Vec2& g) {
    int walls = 0;
    for (int k = 0; k < 16; ++k) {
      const float a = (float)k * 0.3926991f;
      float top = 0;
      for (float d = 60.f; d <= 180.f; d += 20.f) top = std::max(top, w.heightAt(g.x + std::cos(a) * d, g.y + std::sin(a) * d));
      walls += top > w.heightAt(g.x, g.y) + 40.f;
    }
    return walls < 8;
  });
  return made;
}

// ---------------------------------------------------------------- roads

void gradeRoads(World& w) {
  const int S = w.S;
  std::vector<float> want((size_t)S * S, 0.f), weight((size_t)S * S, 0.f);
  std::vector<const std::vector<Vec2>*> ways;
  for (const RoadEdge& e : w.roads) ways.push_back(&e.pts);
  for (const Settlement& v : w.villages) ways.push_back(&v.way);
  for (const std::vector<Vec2>* pts : ways) {
    // the way in steps of about a cell, its level smoothed along it
    std::vector<Vec2> way;
    for (size_t i = 0; i + 1 < (*pts).size(); ++i) {
      const int steps = std::max(1, (int)std::ceil(dist((*pts)[i], (*pts)[i + 1]) / w.cell));
      for (int k = 0; k < steps; ++k) way.push_back((*pts)[i] + ((*pts)[i + 1] - (*pts)[i]) * ((float)k / (float)steps));
    }
    if (way.size() < 3) continue;
    std::vector<float> h;
    for (const Vec2& q : way) h.push_back(w.heightAt(q.x, q.y));
    for (int turn = 0; turn < 300; ++turn) {
      bool moved = false;
      for (size_t i = 0; i + 1 < h.size(); ++i) {
        const float most = kSteepestRoad * std::max(1.f, dist(way[i], way[i + 1])), step = h[i + 1] - h[i];
        const float over = std::fabs(step) - most;
        if (over <= 0.05f) continue;
        const float half = (step > 0 ? over : -over) * 0.5f;
        h[i] += half, h[i + 1] -= half;
        moved = true;
      }
      if (!moved) break;
    }
    for (size_t i = 0; i < way.size(); ++i) {
      const int cx = w.toCell(way[i].x), cy = w.toCell(way[i].y);
      for (int y = std::max(0, cy - 3); y <= std::min(S - 1, cy + 3); ++y)
        for (int x = std::max(0, cx - 3); x <= std::min(S - 1, cx + 3); ++x) {
          const float d = dist(w.cellCenter(x, y), way[i]) / w.cell;
          const float k = 1.f - smoothBetween(1.1f, 3.f, d);
          if (k <= 0.f) continue;
          want[(size_t)y * S + (size_t)x] += k * k * h[i];
          weight[(size_t)y * S + (size_t)x] += k * k;
        }
    }
  }
  const std::vector<const Settlement*> places = w.places();
  for (size_t i = 0; i < want.size(); ++i) {
    if (weight[i] <= 0.f || w.riverFlag[i] || w.height[i] < 0.3f) continue;
    const Vec2 c = w.cellCenter((int)(i % (size_t)S), (int)(i / (size_t)S));
    float k = std::min(1.f, weight[i]);
    for (const Settlement* s : places) k *= smoothBetween(s->radius * 1.0f, s->radius * 1.4f, dist(c, s->center));  // town ground is level already
    w.height[i] = std::max(0.6f, w.height[i] + (want[i] / weight[i] - w.height[i]) * k);
  }
}

void findPeaks(World& w) {
  const int S = w.S, R = 26;
  std::vector<std::pair<float, Vec2>> tops;
  for (int y = R; y < S - R; ++y)
    for (int x = R; x < S - R; ++x) {
      const float h = w.hAt(x, y);
      if (h < 150.f || w.hAt(x + 1, y) > h || w.hAt(x - 1, y) > h || w.hAt(x, y + 1) > h || w.hAt(x, y - 1) > h) continue;
      bool highest = true;
      for (int dy = -R; dy <= R && highest; ++dy)
        for (int dx = -R; dx <= R && highest; ++dx) highest = w.hAt(x + dx, y + dy) <= h;
      if (highest) tops.push_back({h, w.cellCenter(x, y)});
    }
  std::sort(tops.begin(), tops.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  w.peaks.clear();
  for (auto& t : tops) w.peaks.push_back(t.second);
}

}  // namespace land
