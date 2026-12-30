#include "world/worldgen.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>
#include <unordered_set>

#include "core/rng.h"
#include "world/climbs.h"
#include "world/lodes.h"
#include "world/landforms.h"
#include "world/noise.h"
#include "world/signposts.h"
#include "world/signs.h"
#include "world/town.h"

namespace {

inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline float sstep(float e0, float e1, float x) { return smoothBetween(e0, e1, x); }

std::string makeName(Rng& rng, const std::vector<std::string>& used, bool port, bool city) {
  static const char* pre[] = {"Ael", "Bran", "Cael", "Dun", "Eld", "Fen", "Gal", "Har", "Ith", "Jor", "Kel", "Lor",
                              "Mor", "Nor", "Oak", "Pell", "Quen", "Rav", "Sil", "Thal", "Ul", "Vor", "Wyn", "Yar",
                              "Ash", "Bri", "Cor", "Dray", "Ember", "Grey", "Hollow", "Iron", "Stone", "Thorn"};
  static const char* mid[] = {"a", "e", "i", "o", "ar", "el", "in", "or", "an", "en", "ir", "on", "yr"};
  static const char* sufT[] = {"ford", "wick", "mere", "stead", "gate", "field", "brook", "crest", "moor", "shire",
                               "fall", "hollow", "burn", "dale", "worth", "ley"};
  static const char* sufC[] = {"minster", "burgh", "haven", "keep", "spire", "crown", "arbor", "watch"};
  for (int attempt = 0; attempt < 200; ++attempt) {
    std::string n = pre[rng.irange(0, (int)(sizeof(pre) / sizeof(pre[0])) - 1)];
    if (rng.chance(0.55f)) n += mid[rng.irange(0, (int)(sizeof(mid) / sizeof(mid[0])) - 1)];
    n += (city ? sufC[rng.irange(0, (int)(sizeof(sufC) / sizeof(sufC[0])) - 1)] : sufT[rng.irange(0, (int)(sizeof(sufT) / sizeof(sufT[0])) - 1)]);
    if (port) n = "Port " + n;
    bool dup = false;
    for (auto& u : used)
      if (u == n) dup = true;
    if (!dup) return n;
  }
  return port ? "Port Havenfall" : "Eastmere";
}

std::string villageName(Rng& rng, const std::vector<std::string>& used) {
  static const char* pre[] = {"Ox", "Barley", "Apple", "Hazel", "Goose", "Mill", "Bram", "Elm", "Heath", "Crow", "Rye", "Plum", "Fern", "Lamb", "Clay", "Marl", "Swan", "Birch", "Honey", "Wheat"};
  static const char* suf[] = {"ham", "ton", "by", "thorpe", "cote", "ley", "wick", "stead", "combe", "den"};
  for (int attempt = 0; attempt < 400; ++attempt) {
    std::string n = pre[rng.irange(0, 19)];
    const char* end = suf[rng.irange(0, 9)];
    if (n.back() == end[0]) continue;
    n += end;
    if (attempt > 200) n = "Little " + n;
    if (std::find(used.begin(), used.end(), n) == used.end()) return n;
  }
  return "Newton";
}

struct Spec {
  std::string structureId, sprite, name;
  float w, d, h;
  int job = -1;
  uint8_t kind = BK_workplace;
  int capacity = 3;
  bool solid = true;
  float doorOffset = 1.0f;
  int res = -1;  // wares sold, for market stalls
  float gap = 0.15f;  // space kept free around it; town houses stand wall to wall
};

struct Gen {
  const WorldParams& p;
  World& w;
  const Jobs& jobs;
  const Economy& econ;
  ThreadPool& pool;
  util::Log& log;
  std::atomic<int>* progress = nullptr;
  const WorldGenHooks* hooks = nullptr;
  Noise n;
  Rng rng;
  int S = 0;
  float cell = 32.f;
  size_t N = 0;
  double t0 = 0;

  Gen(const WorldParams& pp, World& ww, const Jobs& jj, const Economy& ee, ThreadPool& pl, util::Log& lg)
      : p(pp), w(ww), jobs(jj), econ(ee), pool(pl), log(lg) {}

  void setProgress(int v) { if (progress) progress->store(v); }
  void status(const std::string& s) {
    if (hooks && hooks->status) hooks->status(s);
  }
  float fbmW(float x, float y, int oct) const { return n.fbm(x, y, oct); }

  std::vector<float> open;  // per cell: 1 on open plains, 0 in the hills and mountains

  // ------------------------------------------------------------ settlements
  float flatness(int cx, int cy, int rad) const {
    float sum = 0, cnt = 0;
    for (int dy = -rad; dy <= rad; dy += 2)
      for (int dx = -rad; dx <= rad; dx += 2) {
        if (dx * dx + dy * dy > rad * rad) continue;
        if (cx + dx < 1 || cy + dy < 1 || cx + dx >= S - 1 || cy + dy >= S - 1) return 9.f;
        sum += w.slopeAt(cx + dx, cy + dy);
        cnt += 1;
      }
    return cnt > 0 ? sum / cnt : 9.f;
  }
  // How much of the country around is open and dry, 0..1: there the fields will be.
  float fieldsAround(int cx, int cy) const {
    float sum = 0;
    for (int k = 0; k < 36; ++k) {
      const float a = (float)k * 2.399963f, r = 6.f + 20.f * std::sqrt(((float)k + 0.5f) / 36.f);
      const int x = std::clamp(cx + (int)(std::cos(a) * r), 0, S - 1), y = std::clamp(cy + (int)(std::sin(a) * r), 0, S - 1);
      if (w.hAt(x, y) > 1.f) sum += open[(size_t)y * S + (size_t)x];
    }
    return sum / 36.f;
  }
  bool nearRiver(int cx, int cy, int rad) const {
    for (int dy = -rad; dy <= rad; ++dy)
      for (int dx = -rad; dx <= rad; ++dx) {
        int x = cx + dx, y = cy + dy;
        if (x < 0 || y < 0 || x >= S || y >= S) continue;
        if (w.riverFlag[(size_t)y * S + x]) return true;
      }
    return false;
  }

  struct Cand {
    int x = -1, y = -1;
    float score = -1e30f;
    Vec2 seaDir;
  };

  Cand pickPort() {
    Rng r = Rng::fromSeed(p.seed, 101);
    Cand best;
    for (int t = 0; t < 5000; ++t) {
      int cx = r.irange(12, S - 13), cy = r.irange(12, S - 13);
      float h = w.height[(size_t)cy * S + cx];
      if (h < 1.2f || h > 8.5f) continue;
      if (nearRiver(cx, cy, 2)) continue;
      // look at neighbourhood: sea and land counts, centroid of sea
      int sea = 0, total = 0;
      float sx = 0, sy = 0;
      for (int dy = -8; dy <= 8; ++dy)
        for (int dx = -8; dx <= 8; ++dx) {
          if (dx * dx + dy * dy > 64) continue;
          int x = cx + dx, y = cy + dy;
          if (x < 0 || y < 0 || x >= S || y >= S) continue;
          ++total;
          if (w.height[(size_t)y * S + x] < 0.2f) {
            ++sea;
            sx += dx;
            sy += dy;
          }
        }
      if (sea < 12 || sea > total * 0.62f) continue;
      if (total - sea < 70) continue;
      float fl = flatness(cx, cy, 3);
      float score = -fl * 4.f + (1.f - std::fabs((float)sea / total - 0.3f)) * 0.6f + 0.5f * fieldsAround(cx, cy) + hashFloat(cx, cy, p.seed + 5) * 0.05f;
      if (score > best.score) {
        best.score = score;
        best.x = cx;
        best.y = cy;
        float l = std::sqrt(sx * sx + sy * sy);
        best.seaDir = l > 1e-3f ? Vec2{sx / l, sy / l} : Vec2{1, 0};
      }
    }
    return best;
  }

  Cand pickLand(int rad, float hMin, float hMax, const std::vector<Cand>& placed, float minSpacingCells, uint32_t stream) {
    Rng r = Rng::fromSeed(p.seed, stream);
    Cand best;
    for (int t = 0; t < 6000; ++t) {
      int cx = r.irange(10, S - 11), cy = r.irange(10, S - 11);
      float h = w.height[(size_t)cy * S + cx];
      if (h < hMin || h > hMax) continue;
      if (nearRiver(cx, cy, 2)) continue;
      bool ok = true;
      for (auto& c : placed) {
        float d = std::sqrt((float)((c.x - cx) * (c.x - cx) + (c.y - cy) * (c.y - cy)));
        if (d < minSpacingCells) {
          ok = false;
          break;
        }
      }
      if (!ok) continue;
      float fl = flatness(cx, cy, rad);
      float score = -fl * 5.f + 0.5f * fieldsAround(cx, cy) + (nearRiver(cx, cy, 7) ? 0.12f : 0.f) + hashFloat(cx, cy, p.seed + stream) * 0.04f;
      if (score > best.score) {
        best.score = score;
        best.x = cx;
        best.y = cy;
      }
    }
    return best;
  }

  int initSettlement(const Cand& c, bool isCity, bool isPort, int pop, const std::string& name) {
    Settlement s;
    s.id = (int)w.settlements.size();
    s.name = name;
    s.isCity = isCity;
    s.isPort = isPort;
    s.center = w.cellCenter(c.x, c.y);
    s.plaza = s.center;
    s.population = pop;
    s.radius = isCity ? clampf(12.f + 4.6f * std::sqrt((float)pop), 130.f, 620.f) : clampf(16.f + 4.6f * std::sqrt((float)pop), 96.f, 460.f);
    // average centre height (skip river cells)
    float hs = 0;
    int hn = 0;
    for (int dy = -2; dy <= 2; ++dy)
      for (int dx = -2; dx <= 2; ++dx) {
        size_t i = (size_t)(c.y + dy) * S + (c.x + dx);
        if (w.riverFlag[i]) continue;
        hs += w.height[i];
        ++hn;
      }
    s.flattenHeight = std::max(3.2f, hn > 0 ? hs / hn : 4.f);
    if (isPort) {
      // march from the centre toward the sea to find the shoreline
      Vec2 dir = c.seaDir;
      float len = 0;
      Vec2 last = s.center;
      for (float d = 0; d < s.radius * 3.f + cell * 8; d += 2.f) {
        Vec2 q{s.center.x + dir.x * d, s.center.y + dir.y * d};
        if (w.heightAt(q.x, q.y) < 0.3f) break;
        last = q;
        len = d;
      }
      s.port = last;
      s.dock = {last.x + dir.x * cell * 1.2f, last.y + dir.y * cell * 1.2f};
      s.spawn = {s.center.x + dir.x * (len - 6.f), s.center.y + dir.y * (len - 6.f)};
      Vec2 toward{last.x - dir.x * cell * 1.5f, last.y - dir.y * cell * 1.5f};
      s.spawn = toward;
      s.gateHint = dir;
    }
    w.settlements.push_back(s);
    return s.id;
  }

  void placeSettlements() {
    rng = Rng::fromSeed(p.seed, 55);
    std::vector<std::string> used;
    std::vector<Cand> placed;
    int reservePort = p.townCount > 0 ? 1 : 0;
    int townBudget = p.townCount;
    // The port town is always the first settlement (player start).
    if (townBudget > 0) {
      Cand port = pickPort();
      if (port.x < 0) {
        port = pickLand(4, 2.2f, 30.f, placed, 0.f, 202);
        port.seaDir = {1, 0};
        log.warn("No coastal site found for the port town; founding it inland");
      }
      bool isCityPort = p.cityCount > 0 && p.townCount == 0;
      int pop = clampf((float)rng.irange(p.townPopulationMin, p.townPopulationMax) * 1.05f, 600.f, 5000.f);
      if (isCityPort) pop = p.cityPopulation;
      std::string nm = makeName(rng, used, true, isCityPort);
      initSettlement(port, isCityPort, true, pop, nm);
      used.push_back(nm);
      placed.push_back(port);
      w.portIndex = 0;
      if (isCityPort) {
        w.cityIndex = 0;
        --townBudget;
      } else {
        --townBudget;
      }
    }
    // City
    for (int c = 0; c < p.cityCount; ++c) {
      if (w.cityIndex >= 0) break;
      float minSp = 0.34f * S;
      Cand city = pickLand(6, 3.5f, 52.f, placed, minSp, 303 + c);
      if (city.x < 0) city = pickLand(6, 3.0f, 60.f, placed, 0.22f * S, 303 + c);
      if (city.x >= 0) {
        std::string nm = makeName(rng, used, false, true);
        int sid = initSettlement(city, true, false, p.cityPopulation, nm);
        used.push_back(nm);
        placed.push_back(city);
        if (w.cityIndex < 0) w.cityIndex = sid;
      } else {
        log.warn("No site found for the city");
      }
    }
    // Towns
    float spacing = p.minTownSpacing * S;
    for (int t = 0; t < townBudget; ++t) {
      Cand c;
      for (int attempt = 0; attempt < 4 && c.x < 0; ++attempt) c = pickLand(4, 2.4f, 58.f, placed, spacing * (1.f - 0.16f * attempt), 500 + t * 4 + attempt);
      if (c.x < 0) {
        log.warn(util::fmt("Town %d: no site found with current spacing; skipped", t + 1));
        continue;
      }
      int pop = rng.irange(p.townPopulationMin, p.townPopulationMax);
      std::string nm = makeName(rng, used, false, false);
      initSettlement(c, false, false, pop, nm);
      used.push_back(nm);
      placed.push_back(c);
    }
    if (w.settlements.empty()) log.error("No settlements could be placed");
    (void)reservePort;
    log.info(util::fmt("Settlements: %d (city=%d, port=%d)", (int)w.settlements.size(), w.cityIndex, w.portIndex));
  }

  // ------------------------------------------------------------ villages
  static constexpr float kFieldsOut = 13.f;  // cells from the middle of a village to the last of its fields

  // How many work at the farmsteads of a town, and so live in its villages.
  int farmHands(const Settlement& s) const {
    const int farm = jobs.index("farm");
    int hands = 0;
    if (farm < 0) return 0;
    for (int o = jobs.at(farm).occFirst; o < jobs.at(farm).occFirst + jobs.at(farm).occCount; ++o)
      if (jobs.occ(o).at == AT_workshop) hands += s.occCounts[(size_t)o];
    return hands;
  }

  // The farm workers of a town live in villages near it: on level, open ground, by the high road if they can, with room
  // for their own fields all round and open country between them and the town.
  void placeVillages() {
    std::vector<std::string> used;
    for (auto& s : w.settlements) used.push_back(s.name);
    for (auto& t : w.settlements) {
      Rng r = Rng::fromSeed(p.seed, 700 + (uint64_t)t.id);
      const int people = farmHands(t);
      const int want = p.villagePeople > 0 && people >= 40 ? std::max(1, (int)std::lround((float)people / (float)p.villagePeople)) : 0;
      const size_t first = w.villages.size();
      for (int k = 0; k < want; ++k) {
        Cand best;
        for (int attempt = 0; attempt < 5 && best.x < 0; ++attempt) {
          const float near = t.radius + kFieldsOut * cell + 260.f - 60.f * (float)attempt, far = near + 1500.f + 800.f * (float)attempt;
          const float apart = (2.f * kFieldsOut - 2.f * (float)attempt) * cell;
          for (int n2 = 0; n2 < 1500; ++n2) {
            const float a = r.range(0.f, 6.2831853f), d = std::sqrt(r.range(near * near, far * far));
            const int cx = (int)((t.center.x + std::cos(a) * d) / cell), cy = (int)((t.center.y + std::sin(a) * d) / cell);
            if (cx < 16 || cy < 16 || cx >= S - 16 || cy >= S - 16) continue;
            const float h = w.height[(size_t)cy * S + cx];
            if (h < 2.4f || h > 90.f || nearRiver(cx, cy, 3)) continue;
            const Vec2 c = w.cellCenter(cx, cy);
            bool ok = true;
            for (auto& o : w.settlements) ok = ok && (o.id == t.id || dist(c, o.center) - o.radius > std::max(near - t.radius, dist(c, t.center) - t.radius));
            for (auto& v : w.villages) ok = ok && dist(c, v.center) > apart;
            if (!ok) continue;
            const float fl = flatness(cx, cy, 4);
            if (fl > 0.14f + 0.03f * (float)attempt) continue;
            const float road = std::sqrt(w.nearestRoadPoint(c, nullptr));
            const float score = -fl * 5.f + 0.9f * fieldsAround(cx, cy) - 0.5f * std::min(1.f, road / 700.f) - 0.35f * (d - near) / 1500.f;
            if (score > best.score) best.score = score, best.x = cx, best.y = cy;
          }
        }
        if (best.x < 0) break;
        Settlement v;
        v.id = (int)w.villages.size();
        v.town = t.id;
        v.name = villageName(r, used);
        used.push_back(v.name);
        v.center = v.plaza = w.cellCenter(best.x, best.y);
        v.flattenHeight = std::max(3.2f, w.height[(size_t)best.y * S + best.x]);
        w.villages.push_back(v);
      }
      const int got = (int)(w.villages.size() - first);
      if (got < want) log.info(util::fmt("%s: room for %d of %d villages", t.name.c_str(), got, want));
      for (int k = 0; k < got; ++k) {
        Settlement& v = w.villages[first + (size_t)k];
        v.population = people / got + (k < people % got);
        v.radius = clampf(24.f + 4.8f * std::sqrt((float)v.population), 66.f, 150.f);
        t.villagers += v.population;
      }
      // somebody keeps the tavern of each village; they are found among the farm hands
      const int keeper = jobs.occIndex("taverner");
      for (int k = 0; k < got && keeper >= 0; ++k) {
        const JobDef& farm = jobs.at(jobs.index("farm"));
        const auto it = std::max_element(t.occCounts.begin() + farm.occFirst, t.occCounts.begin() + farm.occFirst + farm.occCount);
        if (*it < 20) break;
        --*it, ++t.occCounts[(size_t)keeper];
        --t.jobCounts[(size_t)jobs.index("farm")], ++t.jobCounts[(size_t)jobs.occ(keeper).guild];
      }
    }
    log.info(util::fmt("Villages: %d", (int)w.villages.size()));
  }

  // A lane from every village to its town. A village that cannot be reached is given up, and its people live in the others.
  void genLanes() {
    std::vector<std::vector<Vec2>> pts(w.villages.size());
    std::vector<uint8_t> ok(pts.size(), 0);
    pool.parallelFor(pts.size(), 1, [&](size_t v, int) {
      bool wet = false;
      ok[v] = astar(w.villages[v].center, w.settlements[(size_t)w.villages[v].town].center, pts[v], wet);
    });
    for (size_t v = 0; v < pts.size(); ++v) {
      Settlement& s = w.villages[v];
      if (!ok[v]) {
        log.warn("No way from " + s.name + " to its town");
        pts[v] = {s.center, w.settlements[(size_t)s.town].center};
      }
      s.way = std::move(pts[v]);
      if (ok[v]) layRoad(s.way);
    }
  }

  // Marks the cells of a road, and its bridges.
  void layRoad(const std::vector<Vec2>& pts) {
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
      Vec2 a = pts[i], b = pts[i + 1];
      float l = dist(a, b);
      int steps = std::max(1, (int)(l / (cell * 0.4f)));
      for (int s2 = 0; s2 <= steps; ++s2) {
        float t = (float)s2 / steps;
        int x = (int)((a.x + (b.x - a.x) * t) / cell), y = (int)((a.y + (b.y - a.y) * t) / cell);
        if (x < 0 || y < 0 || x >= S || y >= S) continue;
        size_t idx = (size_t)y * S + x;
        w.roadFlag[idx] = 1;
        if (w.riverFlag[idx]) w.bridgeFlag[idx] = 1;
      }
    }
  }

  void flatten(const std::vector<Settlement>& places) {
    pool.parallelFor(S, 16, [&](size_t y, int) {
      for (int x = 0; x < S; ++x) {
        size_t i = (size_t)y * S + x;
        if (w.riverFlag[i]) continue;
        if (w.height[i] < 0.25f) continue;
        Vec2 c = w.cellCenter(x, y);
        for (auto& s : places) {
          float R = s.radius;
          float d = dist(c, s.center);
          if (d > R * 1.45f) continue;
          float t = sstep(R * 1.45f, R * 0.55f, d);
          float dn = d / R;
          float target = s.flattenHeight + dn * dn * 3.5f + (n.fbm(x * 0.06f, y * 0.06f, 2) - 0.5f) * 1.2f;
          float h = w.height[i];
          h = h + (target - h) * (t * 0.94f);
          if (h < 0.9f && t > 0.35f) h = 0.9f;
          if (s.isPort) h = std::min(h, 1.2f + 0.07f * std::max(0.f, dist(c, s.port) - 2.f * cell));  // down to the quay
          w.height[i] = h;
          break;
        }
      }
    });
  }

  // ------------------------------------------------------------ roads
  float roadCellCost(int x, int y) const {
    size_t i = (size_t)y * S + x;
    float h = w.height[i];
    if (h < 0.35f) return 1e30f;
    float sl = w.slopeAt(x, y);
    float c = 1.0f + sl * 34.f + (sl > 0.35f ? (sl - 0.35f) * 90.f : 0.f);  // round the mountains, not over them
    if (w.riverFlag[i]) c += 10.f;
    uint8_t b = w.biome[i];
    if (w.roadFlag[i]) c *= 0.55f;  // lanes join the high road
    if (b == B_Forest) c += 0.5f;
    else if (b == B_Farm) c += 0.12f;
    else if (b == B_Rock || b == B_Mountain) c += 7.f;
    else if (b == B_Beach) c += 0.3f;
    return c;
  }

  bool astar(const Vec2& aM, const Vec2& bM, std::vector<Vec2>& pts, bool& crossedWater) {
    pts.clear();
    crossedWater = false;
    int ax = std::clamp((int)(aM.x / cell), 1, S - 2), ay = std::clamp((int)(aM.y / cell), 1, S - 2);
    int bx = std::clamp((int)(bM.x / cell), 1, S - 2), by = std::clamp((int)(bM.y / cell), 1, S - 2);
    std::vector<float> g(N, 1e30f);
    std::vector<int32_t> from(N, -1);
    struct QN {
      float f;
      int32_t i;
      bool operator>(const QN& o) const { return f > o.f; }
    };
    std::priority_queue<QN, std::vector<QN>, std::greater<QN>> open;
    auto hfun = [&](int x, int y) {
      float dx = (float)std::abs(x - bx), dy = (float)std::abs(y - by);
      return (dx + dy) + (1.41421f - 2.f) * std::min(dx, dy);
    };
    int32_t start = (int32_t)ay * S + ax, goal = (int32_t)by * S + bx;
    g[(size_t)start] = 0;
    open.push({hfun(ax, ay), start});
    static const int dxs[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static const int dys[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    int expansions = 0;
    while (!open.empty() && expansions < (int)N) {
      QN cur = open.top();
      open.pop();
      int cx = cur.i % S, cy = cur.i / S;
      float gc = g[(size_t)cur.i];
      if (cur.f - hfun(cx, cy) > gc + 1e-4f) continue;
      if (cur.i == goal) break;
      ++expansions;
      for (int k = 0; k < 8; ++k) {
        int nx = cx + dxs[k], ny = cy + dys[k];
        if (nx < 1 || ny < 1 || nx >= S - 1 || ny >= S - 1) continue;
        float cc = roadCellCost(nx, ny);
        if (cc > 1e29f) continue;
        if (k >= 4) {  // no corner cutting
          if (roadCellCost(cx + dxs[k], cy) > 1e29f || roadCellCost(cx, cy + dys[k]) > 1e29f) continue;
        }
        float step = cc * (k >= 4 ? 1.41421f : 1.f);
        float ng = gc + step;
        size_t ni = (size_t)ny * S + nx;
        if (ng < g[ni]) {
          g[ni] = ng;
          from[ni] = cur.i;
          open.push({ng + hfun(nx, ny), (int32_t)ni});
        }
      }
    }
    if (from[(size_t)goal] < 0 && goal != start) return false;
    std::vector<int32_t> rev;
    int32_t cur = goal;
    int guard = 0;
    while (cur >= 0 && guard++ < S * S) {
      rev.push_back(cur);
      if (cur == start) break;
      cur = from[(size_t)cur];
    }
    std::reverse(rev.begin(), rev.end());
    for (size_t k = 0; k < rev.size(); k += 2) {
      int x = rev[k] % S, y = rev[k] / S;
      pts.push_back(w.cellCenter(x, y));
      if (w.riverFlag[(size_t)rev[k]]) crossedWater = true;
    }
    Vec2 lastP = w.cellCenter(goal % S, goal / S);
    if (pts.empty() || dist2(pts.back(), lastP) > 1.f) pts.push_back(lastP);
    return true;
  }

  void genRoads() {
    int ns = (int)w.settlements.size();
    if (ns < 2) return;
    std::unordered_set<int64_t> seen;
    std::vector<std::pair<int, int>> edges;
    auto addEdge = [&](int a, int b) {
      if (a == b) return;
      if (a > b) std::swap(a, b);
      int64_t key = (int64_t)a * 1000 + b;
      if (seen.count(key)) return;
      seen.insert(key);
      edges.push_back({a, b});
    };
    Rng r = Rng::fromSeed(p.seed, 909);
    for (int t = 0; t < ns; ++t) {
      if (t == w.cityIndex) continue;
      if (w.cityIndex >= 0) addEdge(t, w.cityIndex);
      // nearest other towns
      std::vector<std::pair<float, int>> others;
      for (int o = 0; o < ns; ++o) {
        if (o == t || o == w.cityIndex || (o == w.cityIndex && w.cityIndex >= 0)) continue;
        if (o == w.cityIndex) continue;
        others.push_back({dist(w.settlements[(size_t)t].center, w.settlements[(size_t)o].center), o});
      }
      std::sort(others.begin(), others.end());
      if (others.empty()) continue;
      int extra = 0;
      if (p.roadNetwork > 0.3f && r.chance(p.roadNetwork * 0.8f)) extra = 1;
      if (p.roadNetwork > 0.75f && r.chance(p.roadNetwork * 0.5f)) extra = 2;
      for (int e = 0; e < extra && e < (int)others.size(); ++e) addEdge(t, others[(size_t)e].second);
    }
    // ensure every settlement has at least one road
    std::vector<int> deg((size_t)ns, 0);
    for (auto& e : edges) {
      deg[(size_t)e.first]++;
      deg[(size_t)e.second]++;
    }
    for (int t = 0; t < ns; ++t) {
      if (deg[(size_t)t] > 0) continue;
      int best = -1;
      float bd = 1e30f;
      for (int o = 0; o < ns; ++o) {
        if (o == t) continue;
        float d = dist(w.settlements[(size_t)t].center, w.settlements[(size_t)o].center);
        if (d < bd) {
          bd = d;
          best = o;
        }
      }
      if (best >= 0) addEdge(t, best);
    }

    int E = (int)edges.size();
    std::vector<std::vector<Vec2>> paths((size_t)E);
    std::vector<uint8_t> ok((size_t)E, 0), crossed((size_t)E, 0);
    pool.parallelFor((size_t)E, 1, [&](size_t e, int) {
      bool cw = false;
      ok[e] = astar(w.settlements[(size_t)edges[e].first].center, w.settlements[(size_t)edges[e].second].center, paths[e], cw) ? 1 : 0;
      crossed[e] = cw ? 1 : 0;
    });
    for (int e = 0; e < E; ++e) {
      if (!ok[(size_t)e]) {
        log.warn(util::fmt("No road route found between %s and %s", w.settlements[(size_t)edges[(size_t)e].first].name.c_str(),
                           w.settlements[(size_t)edges[(size_t)e].second].name.c_str()));
        continue;
      }
      RoadEdge re;
      re.a = edges[(size_t)e].first;
      re.b = edges[(size_t)e].second;
      re.pts = paths[(size_t)e];
      re.bridge = crossed[(size_t)e];
      float len = 0;
      for (size_t i = 0; i + 1 < re.pts.size(); ++i) len += dist(re.pts[i], re.pts[i + 1]);
      re.length = len;
      layRoad(re.pts);
      w.roads.push_back(std::move(re));
    }
    log.info(util::fmt("Roads: %d edges", (int)w.roads.size()));
  }

  // ------------------------------------------------------------ biomes
  void genBiomes() {
    const uint32_t seed = p.seed;
    // initial biome classification from height/slope
    constexpr float kTreeline = 300.f, kCliff = 0.62f, kSteepestField = 0.16f;
    pool.parallelFor(S, 16, [&](size_t y, int) {
      for (int x = 0; x < S; ++x) {
        size_t i = (size_t)y * S + x;
        float h = w.height[i];
        float sl = w.slopeAt(x, y);
        uint8_t b = B_Grass;
        if (h < 0.f) b = B_Sea;
        else if (h < 2.0f + n.value(x * 0.09f, y * 0.09f) * 1.4f) b = B_Beach;
        else if (h > kTreeline + (n.value(x * 0.09f, y * 0.09f) - 0.5f) * 110.f) b = B_Mountain;
        else if (sl > kCliff + (n.value(x * 0.3f, y * 0.3f) - 0.5f) * 0.2f && h > 12.f) b = B_Rock;
        w.biome[i] = b;
      }
    });

    // distance (in cells) to nearest settlement + nearest settlement id
    std::vector<float> df(N, 1e9f);
    std::vector<int16_t> nearS(N, -1);
    const std::vector<const Settlement*> places = w.places();  // nearS counts these
    for (size_t k = 0; k < places.size(); ++k) {
      const Settlement& s = *places[k];
      int cx = (int)(s.center.x / cell), cy = (int)(s.center.y / cell);
      for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
          int x = cx + dx, y = cy + dy;
          if (x < 0 || y < 0 || x >= S || y >= S) continue;
          float d = dist(w.cellCenter(x, y), s.center) / cell;
          size_t i = (size_t)y * S + x;
          if (d < df[i]) {
            df[i] = d;
            nearS[i] = (int16_t)k;
          }
        }
    }
    auto relax = [&](size_t i, size_t j, float step) {
      if (df[j] + step < df[i]) {
        df[i] = df[j] + step;
        nearS[i] = nearS[j];
      }
    };
    const float D1 = 1.f, D2 = 1.41421f;
    for (int y = 0; y < S; ++y)
      for (int x = 0; x < S; ++x) {
        size_t i = (size_t)y * S + x;
        if (x > 0) relax(i, i - 1, D1);
        if (y > 0) relax(i, i - S, D1);
        if (x > 0 && y > 0) relax(i, i - S - 1, D2);
        if (x + 1 < S && y > 0) relax(i, i - S + 1, D2);
      }
    for (int y = S - 1; y >= 0; --y)
      for (int x = S - 1; x >= 0; --x) {
        size_t i = (size_t)y * S + x;
        if (x + 1 < S) relax(i, i + 1, D1);
        if (y + 1 < S) relax(i, i + S, D1);
        if (x + 1 < S && y + 1 < S) relax(i, i + S + 1, D2);
        if (x > 0 && y + 1 < S) relax(i, i + S - 1, D2);
      }

    // farm mask + forest noise
    std::vector<float> fnoise(N, 0.f);
    // Rural land: dry land outside every settlement's built-up ground. Farms grow in a belt around
    // each settlement; forests cover the rest of the countryside up to the requested coverage.
    auto rural = [&](size_t i) -> bool {
      uint8_t b = w.biome[i];
      if (b != B_Grass && b != B_Beach) return false;
      if (w.riverFlag[i]) return false;
      int ns = nearS[i];
      if (ns < 0) return false;
      float R = places[(size_t)ns]->radius / cell;
      return df[i] > R * 1.06f + 0.6f;
    };
    // Every village has its fields around it, as many as its people work, the best land near by first. A town without
    // villages is ringed by them itself.
    std::vector<uint8_t> field(N, 0);
    {
      std::vector<std::vector<std::pair<float, int>>> land(places.size());
      std::vector<uint8_t> villages(w.settlements.size(), 0);
      for (auto& v : w.villages) villages[(size_t)v.town] = 1;
      // what can be walked to from a village without crossing a river, but by a bridge
      std::vector<uint8_t> dry(N, 0);
      std::vector<int> walk;
      for (auto& v : w.villages) {
        const int cx = w.toCell(v.center.x), cy = w.toCell(v.center.y), most = (int)(1.4f * kFieldsOut) + 2;
        walk.assign(1, cy * S + cx);
        std::unordered_set<int> seen{walk[0]};
        for (size_t k = 0; k < walk.size(); ++k) {
          const int x = walk[k] % S, y = walk[k] / S;
          dry[(size_t)walk[k]] = 1;
          static const int kD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
          for (auto& d : kD) {
            const int nx = x + d[0], ny = y + d[1], i = ny * S + nx;
            if (std::abs(nx - cx) > most || std::abs(ny - cy) > most || nx < 0 || ny < 0 || nx >= S || ny >= S) continue;
            if (w.height[(size_t)i] < 0.3f || (w.riverFlag[(size_t)i] && !w.roadFlag[(size_t)i]) || !seen.insert(i).second) continue;
            walk.push_back(i);
          }
        }
      }
      for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
          const size_t i = (size_t)y * S + x;
          if (!rural(i) || w.roadFlag[i]) continue;
          const int ns = nearS[i];
          const Settlement& s = *places[(size_t)ns];
          const float R = s.radius / cell * 1.09f;
          if (s.town < 0 ? villages[(size_t)s.id] : !dry[i]) continue;
          if (df[i] <= R || df[i] >= (s.town < 0 ? R + 22.f : 1.4f * kFieldsOut) || w.slopeAt(x, y) > kSteepestField) continue;
          const float poor = 1.f - n.fbm(x * 0.05f + 31.f, y * 0.05f + 17.f, 3);
          land[(size_t)ns].push_back({df[i] - R + 14.f * poor, (int)i});
        }
      for (size_t k = 0; k < places.size(); ++k) {
        const int hands = places[k]->town >= 0 ? places[k]->population : farmHands(*places[k]);
        const size_t most = (size_t)((float)hands * 3.3f * p.farmBelt);
        std::sort(land[k].begin(), land[k].end());
        for (size_t c = 0; c < std::min(most, land[k].size()); ++c) field[(size_t)land[k][c].second] = 1;
      }
    }
    auto isFarm = [&](size_t i) { return field[i] != 0; };
    pool.parallelFor(S, 16, [&](size_t y, int) {
      for (int x = 0; x < S; ++x) {
        size_t i = (size_t)y * S + x;
        if (!rural(i)) continue;
        fnoise[i] = n.fbm(x * 0.021f + 11.3f, y * 0.021f + 4.7f, 4) * 0.72f + n.fbm(x * 0.085f + 3.f, y * 0.085f + 7.f, 2) * 0.28f;
      }
    });
    std::vector<float> vals;
    vals.reserve(N / 2);
    for (size_t i = 0; i < N; ++i) {
      if (!rural(i)) continue;
      if (isFarm(i)) continue;  // fields are not forest
      vals.push_back(fnoise[i]);
    }
    float forestThr = 2.f;  // nothing passes
    if (!vals.empty() && p.forestCoverage > 0.001f) {
      size_t k = (size_t)((1.f - clampf(p.forestCoverage, 0.f, 0.95f)) * (float)(vals.size() - 1));
      std::nth_element(vals.begin(), vals.begin() + (long)k, vals.end());
      forestThr = vals[k];
    }

    // classify farm / forest / grass
    pool.parallelFor(S, 16, [&](size_t y, int) {
      for (int x = 0; x < S; ++x) {
        size_t i = (size_t)y * S + x;
        if (!rural(i)) continue;
        if (isFarm(i)) {
          const Settlement& s = *places[(size_t)nearS[i]];
          w.biome[i] = B_Farm;
          w.owner[i] = (uint8_t)(s.town >= 0 ? s.town : s.id);
          float r = hashFloat(x / 2, y / 2, seed + 5);
          w.farmCrop[i] = r < 0.52f ? 0 : (r < 0.82f ? 1 : 2);
        } else if (p.forestCoverage > 0.001f && fnoise[i] >= forestThr) {
          w.biome[i] = B_Forest;
        }
      }
    });

    // town ground, rivers, roads
    pool.parallelFor(S, 16, [&](size_t y, int) {
      for (int x = 0; x < S; ++x) {
        size_t i = (size_t)y * S + x;
        if (w.biome[i] == B_Sea) continue;
        if (w.riverFlag[i]) {
          w.biome[i] = B_River;
          continue;
        }
        int ns = nearS[i];
        if (ns >= 0) {
          const Settlement& s = *places[(size_t)ns];
          float R = s.radius / cell;
          if (df[i] <= R * 1.03f && w.height[i] > 0.3f) {
            w.biome[i] = B_Town;
            w.owner[i] = (uint8_t)(s.town >= 0 ? s.town : s.id);
            continue;
          }
        }
        if (w.roadFlag[i] && w.height[i] > 0.3f) w.biome[i] = B_Road;
      }
    });
  }

  // ------------------------------------------------------------ buildings
  std::vector<std::vector<int>> localGrid;
  int lgN = 48;
  float lgCell = 16.f, lgOriginX = 0, lgOriginY = 0;

  void localReset(const Vec2& c) {
    localGrid.assign((size_t)lgN * lgN, {});
    lgOriginX = c.x - lgN * lgCell * 0.5f;
    lgOriginY = c.y - lgN * lgCell * 0.5f;
  }
  bool localOverlap(const Building& nb, float pad) const {
    const float r = 0.5f * std::sqrt(nb.w * nb.w + nb.d * nb.d) + pad;
    int gx0 = std::clamp((int)((nb.x - r - lgOriginX) / lgCell), 0, lgN - 1), gx1 = std::clamp((int)((nb.x + r - lgOriginX) / lgCell), 0, lgN - 1);
    int gy0 = std::clamp((int)((nb.y - r - lgOriginY) / lgCell), 0, lgN - 1), gy1 = std::clamp((int)((nb.y + r - lgOriginY) / lgCell), 0, lgN - 1);
    for (int gy = gy0; gy <= gy1; ++gy)
      for (int gx = gx0; gx <= gx1; ++gx)
        for (int bi : localGrid[(size_t)gy * lgN + gx])
          if (town::rectsOverlap(w.buildings[(size_t)bi], nb, pad)) return true;
    return false;
  }
  void localAdd(int bi) {
    const Building& b = w.buildings[(size_t)bi];
    float br = 0.5f * std::sqrt(b.w * b.w + b.d * b.d);
    int gx0 = std::clamp((int)((b.x - br - lgOriginX) / lgCell), 0, lgN - 1), gx1 = std::clamp((int)((b.x + br - lgOriginX) / lgCell), 0, lgN - 1);
    int gy0 = std::clamp((int)((b.y - br - lgOriginY) / lgCell), 0, lgN - 1), gy1 = std::clamp((int)((b.y + br - lgOriginY) / lgCell), 0, lgN - 1);
    for (int gy = gy0; gy <= gy1; ++gy)
      for (int gx = gx0; gx <= gx1; ++gx) localGrid[(size_t)gy * lgN + gx].push_back(bi);
  }

  int village_ = -1;  // what is being built belongs to this village, or to the town itself

  int tryPlace(int sid, const Vec2& pos, float rot, const Spec& sp, int16_t requiredBiome, float maxR, bool checkOverlap = true) {
    const Settlement& s = w.place(sid, village_);
    if (dist(pos, s.center) > maxR) return -1;
    uint8_t b = w.biomeAt(pos.x, pos.y);
    if (b != requiredBiome) return -1;
    if (w.heightAt(pos.x, pos.y) < 0.4f) return -1;
    Building bd;
    bd.id = (int)w.buildings.size();
    bd.structureId = sp.structureId;
    bd.spriteName = sp.sprite;
    bd.name = sp.name;
    bd.x = pos.x;
    bd.y = pos.y;
    bd.rot = rot;
    bd.w = sp.w;
    bd.d = sp.d;
    bd.h = sp.h;
    bd.settlement = sid;
    bd.village = village_;
    bd.job = sp.job;
    bd.capacity = sp.capacity;
    bd.kind = sp.kind;
    bd.solid = sp.solid;
    bd.stallRes = (int16_t)sp.res;
    float ddx = std::cos(rot), ddy = std::sin(rot);
    bd.doorX = pos.x + ddx * (sp.d * 0.5f + sp.doorOffset);
    bd.doorY = pos.y + ddy * (sp.d * 0.5f + sp.doorOffset);
    if (checkOverlap && localOverlap(bd, sp.gap)) return -1;
    w.buildings.push_back(bd);
    localAdd(bd.id);
    return bd.id;
  }

  // Connect doors to nearest street-graph node (sets doorNode and returns it).
  int nearestStreetNode(const Settlement& s, float px, float py) const {
    int best = 0;
    float bd = 1e30f;
    for (size_t i = 0; i < s.streets.size(); ++i) {
      float d = (s.streets[i].p.x - px) * (s.streets[i].p.x - px) + (s.streets[i].p.y - py) * (s.streets[i].p.y - py);
      if (d < bd) {
        bd = d;
        best = (int)i;
      }
    }
    return best;
  }

  // Where the country roads leave the town, as seen from the square.
  std::vector<float> gatesOf(const Settlement& s) const {
    std::vector<float> out;
    for (auto& e : w.roads) {
      if (e.a != s.id && e.b != s.id) continue;
      for (size_t k = 0; k < e.pts.size(); ++k) {
        const Vec2& q = e.a == s.id ? e.pts[k] : e.pts[e.pts.size() - 1 - k];
        if (dist(q, s.center) < s.radius) continue;
        out.push_back(std::atan2(q.y - s.center.y, q.x - s.center.x));
        break;
      }
    }
    for (auto& v : w.villages) {  // its lanes, and of a village the one it has
      if (s.town >= 0 ? v.id != s.id : v.town != s.id) continue;
      for (size_t k = 0; k < v.way.size(); ++k) {
        const Vec2& q = s.town >= 0 ? v.way[k] : v.way[v.way.size() - 1 - k];
        if (dist(q, s.center) < s.radius) continue;
        out.push_back(std::atan2(q.y - s.center.y, q.x - s.center.x));
        break;
      }
    }
    if (s.isPort) out.push_back(std::atan2(s.gateHint.y, s.gateHint.x));
    return out;
  }

  // Builds on the first frontage with room, trying them in the order given by `cost` (lower first).
  template <class Cost>
  int placeOnStreet(int sid, const Spec& sp, Cost cost) {
    const Settlement& s = w.place(sid, village_);
    std::vector<std::pair<float, int>> order;
    for (size_t i = 0; i < s.frontages.size(); ++i) order.push_back({cost(s.frontages[i]), (int)i});
    std::sort(order.begin(), order.end());
    for (auto& o : order) {
      const Frontage& f = s.frontages[(size_t)o.second];
      const float len = dist(f.a, f.b);
      town::Plot plot;
      for (float t = 0.f; t + sp.w <= len; t += 1.2f) {
        if (!town::plotOnFrontage(w, s, f, t, sp.w, sp.d, plot)) continue;
        const int bi = tryPlace(sid, plot.pos, plot.rot, sp, B_Town, s.radius * 1.05f);
        if (bi >= 0) return bi;
      }
    }
    return -1;
  }

  // The nearest good place for something that belongs outside the streets; -1 if there is none within a walk.
  int placeInCountry(int sid, const Spec& sp, uint8_t ground, Rng& r) {
    const float way = r.range(0.f, 6.2831853f);  // the side of town where such work is done
    const std::vector<town::Spot> spots = town::countrySpots(w, w.settlements[(size_t)sid], sp.w, sp.d, ground, way);
    Spec q = sp;
    q.gap = 4.f;
    for (size_t i = 0; i < spots.size() && i < 400; ++i)
      if (const int bi = tryPlace(sid, spots[i].pos, spots[i].rot, q, w.biomeAt(spots[i].pos.x, spots[i].pos.y), 1e9f); bi >= 0) return bi;
    return -1;
  }

  // Terraces fill the streets from the middle outwards; further out the houses stand apart among gardens. In a town that
  // has the streets for more houses than it needs, `lots` in all, the others are empty plots, most of them further out.
  void buildHomes(int sid, int homes, int lots, Rng& r) {
    Settlement& s = village_ >= 0 ? w.villages[(size_t)village_] : w.settlements[(size_t)sid];
    int built = 0, plots = 0;
    auto house = [&](float u) {
      Spec sp;
      sp.kind = BK_home;
      sp.name = "Home";
      sp.capacity = 5;
      sp.doorOffset = 0.8f;
      auto set = [&](const char* id, float hw, float hd, float hh) { sp.structureId = sp.sprite = id, sp.w = hw, sp.d = hd, sp.h = hh; };
      if (u < 0.44f) set("house_small", r.range(5.6f, 6.4f), r.range(8.4f, 9.4f), r.range(5.4f, 6.6f));
      else if (u < 0.80f) set("house_medium", r.range(6.4f, 7.4f), r.range(9.4f, 10.8f), r.range(6.6f, 8.2f));
      else if (u < 0.94f || !s.isCity) set("house_large", r.range(7.8f, 8.8f), r.range(10.6f, 12.f), r.range(7.6f, 9.2f)), sp.capacity = 6;
      else set("tenement", r.range(9.4f, 10.6f), r.range(11.f, 12.4f), r.range(9.f, 10.5f)), sp.capacity = 8;
      return sp;
    };
    std::vector<std::pair<float, int>> order;
    for (size_t i = 0; i < s.frontages.size(); ++i) order.push_back({s.frontages[i].dist * r.range(0.9f, 1.1f), (int)i});
    std::sort(order.begin(), order.end());
    for (int pass = 0; pass < 2 && built + plots < lots; ++pass)  // the second pass fills the gaps with small houses
      for (auto& o : order) {
        if (built + plots >= lots) break;
        const Frontage& f = s.frontages[(size_t)o.second];
        const float len = dist(f.a, f.b);
        const bool suburb = f.dist > s.radius * 0.6f;
        town::Plot plot;
        for (float t = r.range(0.f, 1.f); t < len && built + plots < lots;) {
          const float left = (float)(lots - homes - plots) / (float)(lots - built - plots);  // the share of plots in what is to come
          const bool empty = built >= homes || (pass == 0 && left > 0.f && r.f() < left * (0.35f + 0.9f * f.dist / s.radius));
          if (empty) {
            const float pw = r.range(9.f, 10.6f), pd = 12.f;
            if (pass == 0 && town::plotOnFrontage(w, s, f, t, pw, pd, plot)) {
              Building lot;
              lot.x = plot.pos.x, lot.y = plot.pos.y, lot.rot = plot.rot, lot.w = pw, lot.d = pd;
              if (!localOverlap(lot, 0.2f) && std::none_of(s.plots.begin(), s.plots.end(), [&](const EmptyPlot& e) { return town::rectsOverlap(asBuilding(e), lot, 0.2f); })) {
                s.plots.push_back({plot.pos, plot.rot, pw, pd});
                ++plots;
                t += pw + 0.4f;
                continue;
              }
            }
            if (built >= homes) {
              if (pass > 0) return trees(s, r);
              t += 1.5f;
              continue;
            }
          }
          // the rich live by the square
          const Spec sp = house(pass ? 0.f : clampf(r.f() + 0.22f - 0.4f * f.dist / s.radius, 0.f, 0.999f));
          if (town::plotOnFrontage(w, s, f, t, sp.w, sp.d, plot) && !onPlot(s, plot, sp) && tryPlace(sid, plot.pos, plot.rot, sp, B_Town, s.radius * 1.05f) >= 0) {
            ++built;
            t += sp.w + (pass ? 0.2f : (suburb ? r.range(1.2f, 5.f) : (r.chance(0.12f) ? 2.2f : 0.2f)));
          } else {
            t += 0.8f;
          }
        }
      }
    if (built < homes) log.warn(util::fmt("%s: %d homes did not fit", s.name.c_str(), homes - built));

    trees(s, r);
  }

  static Building asBuilding(const EmptyPlot& e) {
    Building b;
    b.x = e.pos.x, b.y = e.pos.y, b.rot = e.rot, b.w = e.w, b.d = e.d;
    return b;
  }
  static bool onPlot(const Settlement& s, const town::Plot& at, const Spec& sp) {
    const Building b = asBuilding({at.pos, at.rot, sp.w, sp.d});
    return std::any_of(s.plots.begin(), s.plots.end(), [&](const EmptyPlot& e) { return town::rectsOverlap(asBuilding(e), b, 0.1f); });
  }

  // In the yards and gardens behind the houses.
  void trees(Settlement& s, Rng& r) {
    for (auto& b : s.blocks) {
      Vec2 lo = b.p[0], hi = b.p[0], mid;
      for (auto& q : b.p) lo = {std::min(lo.x, q.x), std::min(lo.y, q.y)}, hi = {std::max(hi.x, q.x), std::max(hi.y, q.y)}, mid = mid + q * (1.f / (float)b.p.size());
      const bool suburb = dist(mid, s.center) > s.radius * 0.55f;
      const int tries = (int)((hi.x - lo.x) * (hi.y - lo.y) / (suburb ? 150.f : 600.f));
      for (int k = 0; k < tries; ++k) {
        const town::Plot q{{r.range(lo.x, hi.x), r.range(lo.y, hi.y)}, 0.f};
        if (dist(q.pos, s.center) > s.radius || !town::clearOfStreets(w, s, q, 2.5f, 2.5f)) continue;
        Building probe;
        probe.x = q.pos.x, probe.y = q.pos.y, probe.w = probe.d = 2.f;
        if (!localOverlap(probe, 0.8f) && !onPlot(s, q, Spec{"", "", "", 4.f, 4.f, 1.f})) s.trees.push_back(q.pos);
      }
    }
  }

  // Farmsteads for so many hands, all over the fields around the place.
  void buildFarmsteads(int sid, int hands, Rng& r) {
    const Settlement& s = w.place(sid, village_);
    const int farmJob = jobs.index("farm");
    if (farmJob >= 0 && hands > 0) {
      const JobDef& fj = jobs.at(farmJob);
      const StructureDef* ws = nullptr;
      for (auto& st : fj.structures)
        if (!st.guildHall && !st.publicBuilding) {
          ws = &st;
          break;
        }
      if (ws) {
        int cap = std::max(1, ws->capacity);
        int need = (hands + cap - 1) / cap;
        Spec sp{ws->id, ws->sprite, ws->name, ws->width, ws->depth, ws->height, farmJob, BK_farmhouse, cap, true};
        sp.doorOffset = 1.5f;
        sp.gap = 6.f;
        // gather farm cells owned by this settlement, pseudo-shuffled
        struct FC { uint32_t key; int x, y; };
        std::vector<FC> cells;
        for (int y = 0; y < S; ++y)
          for (int x = 0; x < S; ++x) {
            size_t i = (size_t)y * S + x;
            if (w.biome[i] == B_Farm && w.owner[i] == sid && w.villageNear(sid, w.cellCenter(x, y)) == village_) cells.push_back({(uint32_t)hash64(((uint64_t)y * S + x) ^ (p.seed * 31 + 7)), x, y});
          }
        std::sort(cells.begin(), cells.end(), [](const FC& a, const FC& b) { return a.key < b.key; });
        int placedFarm = 0;
        for (auto& c : cells) {
          if (placedFarm >= need) break;
          Vec2 p = w.cellCenter(c.x, c.y);
          p.x += r.range(-8.f, 8.f);
          p.y += r.range(-8.f, 8.f);
          if (dist(p, s.center) < s.radius * 1.02f) continue;
          float rot = r.range(0.f, 6.2831853f);
          if (tryPlace(sid, p, rot, sp, B_Farm, 1e9f) >= 0) ++placedFarm;
        }
        // if the belt ran out, top up closer to town on any free farm/town cell
        if (placedFarm < need) {
          for (int attempt = 0; attempt < 400 && placedFarm < need; ++attempt) {
            float ang = r.range(0.f, 6.2831853f), rr = s.radius * r.range(1.0f, 1.3f);
            Vec2 p{s.center.x + std::cos(ang) * rr, s.center.y + std::sin(ang) * rr};
            uint8_t bb = w.biomeAt(p.x, p.y);
            if (bb != B_Farm && bb != B_Town) continue;
            if (tryPlace(sid, p, r.range(0.f, 6.2831853f), sp, bb, 1e9f) >= 0) ++placedFarm;
          }
        }
        w.settlements[(size_t)sid].structureCount[(size_t)farmJob] += placedFarm;
      }
    }
  }

  void attachDoors(int sid) {
    const Settlement& s = w.place(sid, village_);
    for (auto& bd : w.buildings)
      if (bd.settlement == sid && bd.village == village_) bd.doorNode = nearestStreetNode(s, bd.doorX, bd.doorY);
  }

  // Homes round a small green with a well, a tavern and a stall or two, and the farmsteads in the fields.
  void buildVillage(Settlement& s) {
    const int sid = s.town;
    Rng r = Rng::fromSeed(p.seed, 2300 + (uint64_t)s.id * 17);
    village_ = s.id;
    town::planStreets(w, s, gatesOf(s), r);
    localReset(s.center);
    for (auto& b : w.buildings)  // the mills and quarries of the town
      if (dist({b.x, b.y}, s.center) < 700.f) localAdd(b.id);
    const float Rp = s.radius * 0.2f, ang = r.range(0.f, 6.2831853f);
    const Vec2 to{std::cos(ang), std::sin(ang)};
    auto byGreen = [&](const Vec2& near) { return [near](const Frontage& f) { return dist((f.a + f.b) * 0.5f, near) + (f.square ? 0.f : 500.f); }; };
    const int name = (int)(hash64(p.seed + (uint64_t)s.id * 97u) % 144u);
    Spec inn{"tavern", "tavern", signs::tavernName(name % 12, name / 12), 10.5f, 11.f, 8.f, -1, BK_public, 0, true};
    if (const int bi = placeOnStreet(sid, inn, byGreen(s.center + to * Rp)); bi >= 0) s.taverns.push_back(bi);
    else log.warn(s.name + ": no room for the tavern");
    Spec well{"well", "well", "Well", 5.f, 5.f, 4.f, -1, BK_public, 0, true};
    tryPlace(sid, s.center - to * (Rp * 0.25f), 0.f, well, B_Town, s.radius);
    // the stalls sell what a village does not grow itself, brought from the town
    const int stalls = s.population > 120 ? 2 : 1;
    for (int k = 0; k < stalls; ++k) {
      const std::vector<int>& foods = econ.foods();
      const int bread = std::max(0, econ.index("bread"));
      Spec sp{"market_stall", k ? "stall_gold" : "stall_red", "Market Stall", 6.f, 4.f, 4.f, -1, BK_stall, 0, false};
      sp.doorOffset = 0.2f;
      sp.res = k == 0 && econ.def(bread).food ? bread : foods[(size_t)(s.id + k) % foods.size()];
      sp.name = econ.def(sp.res).name + " Stall";
      int bi = -1;
      for (int turn = 0; turn < 24 && bi < 0; ++turn) {
        const float a = ang + 1.9f + (float)k * 1.6f + 0.4f * (float)turn, d = Rp * (0.62f - 0.1f * (float)(turn % 3));
        bi = tryPlace(sid, {s.center.x + std::cos(a) * d, s.center.y + std::sin(a) * d}, a + 3.14159265f, sp, B_Town, s.radius);
      }
      if (bi >= 0) s.marketStalls.push_back(bi);
      else log.warn(s.name + ": no room for a stall");
    }
    const int homes = (int)std::ceil((float)s.population / 4.8f);
    buildHomes(sid, homes, homes, r);
    buildFarmsteads(sid, s.population, r);
    attachDoors(sid);
    // the lane begins at the last house of the village and ends at the first of the town
    const Settlement& t = w.settlements[(size_t)sid];
    std::vector<Vec2> way;
    for (const Vec2& q : s.way)
      if (dist(q, s.center) > s.radius && dist(q, t.center) > t.radius) way.push_back(q);
    if (way.empty()) way.push_back((s.center + t.center) * 0.5f);
    s.way = std::move(way);
    s.outNode = nearestStreetNode(s, s.way.front().x, s.way.front().y);
    s.townNode = nearestStreetNode(t, s.way.back().x, s.way.back().y);
    village_ = -1;
  }

  static constexpr int kHallMembers = 4;  // residents a guild needs before a town has a hall for it

  void placeBuildings() {
    int J = jobs.count();
    int farmJob = jobs.index("farm");
    for (int sid = 0; sid < (int)w.settlements.size(); ++sid) {
      Settlement& s = w.settlements[(size_t)sid];
      Rng r = Rng::fromSeed(p.seed, 1300 + sid * 17);
      float baseAngle = r.range(0.f, 6.2831853f);
      town::planStreets(w, s, gatesOf(s), r);
      localReset(s.center);
      const float Rp = s.radius * (s.isCity ? 0.17f : 0.20f);
      auto bySquare = [&](const Vec2& near) {
        return [near](const Frontage& f) { return dist((f.a + f.b) * 0.5f, near) + (f.square ? 0.f : 500.f); };
      };
      // --- Town hall (also the government guild hall)
      int govJob = jobs.index("government");
      float thW = s.isCity ? 24.f : 17.f, thD = s.isCity ? 16.f : 12.f, thH = s.isCity ? 15.f : 11.f;
      {
        Spec sp{"town_hall", "town_hall", "Town Hall", thW, thD, thH, govJob, BK_guildhall, 8, true};
        int bi = placeOnStreet(sid, sp, bySquare({s.center.x, s.center.y - Rp}));  // on the north side of the square
        if (bi >= 0 && govJob >= 0) s.guildHall[(size_t)govJob] = bi;
        if (bi < 0) log.warn(s.name + ": could not place town hall");
      }
      // --- Landmarks east / west / south of the plaza
      {
        struct LM { const char* id; const char* sprite; const char* name; float w, d, h; float ang; };
        LM lms[] = {{"temple", "temple", "Temple", 13.f, 21.f, 16.f, 0.04f},
                    {"tavern", "tavern", "Tavern", 16.f, 12.f, 9.f, 3.10f},
                    {"healer", "healer", "Healer's House", 10.f, 9.f, 8.f, 1.5707963f}};
        for (auto& lm : lms) {
          const float ang = baseAngle + lm.ang;
          Spec sp{lm.id, lm.sprite, lm.name, lm.w, lm.d, lm.h, -1, BK_public, 0, true};
          if (placeOnStreet(sid, sp, bySquare({s.center.x + std::cos(ang) * Rp, s.center.y + std::sin(ang) * Rp})) < 0)
            log.warn(s.name + ": no room for the " + lm.name);
        }
        // well in the plaza
        {
          Vec2 pos{s.center.x + Rp * 0.3f, s.center.y + Rp * 0.34f};
          Spec sp{"well", "well", "Well", 5.f, 5.f, 4.f, -1, BK_public, 0, true};
          tryPlace(sid, pos, 0.f, sp, B_Town, s.radius * 1.02f);
        }
        // market stalls around the plaza: one per food at least, the rest selling trade goods
        const int nFoods = (int)econ.foods().size();
        int stalls = std::max(nFoods + 3, s.population / 320);
        for (int i = 0; i < stalls; ++i) {
          float ang = baseAngle + 0.9f + (float)i * 6.2831853f / (float)stalls;
          Spec sp{"market_stall", (i % 3 == 0) ? "stall_red" : ((i % 3 == 1) ? "stall_gold" : "stall_green"), "Market Stall", 6.f, 4.f, 4.f, -1, BK_stall, 0, false};
          sp.doorOffset = 0.2f;
          // assign wares: foods first so every food is sold, then the remaining goods in order
          int chosen = -1;
          if (i < nFoods) chosen = econ.foods()[(size_t)i];
          else {
            std::vector<int> goods;
            for (int r = 0; r < econ.count(); ++r)
              if (!econ.def(r).food && !econ.def(r).service && econ.base(r) == r) goods.push_back(r);
            if (!goods.empty()) chosen = goods[(size_t)((i - nFoods) % (int)goods.size())];
            else chosen = econ.foods()[(size_t)((i - nFoods) % nFoods)];
          }
          sp.res = chosen;
          if (chosen >= 0) sp.name = econ.def(chosen).name + " Stall";
          int bi = -1;
          // The planned spot first, then neighbours on the ring and inner/outer radii; a stall that
          // still cannot be placed is logged instead of silently leaving its wares off the market.
          static const float kRadii[] = {0.62f, 0.55f, 0.72f, 0.48f, 0.80f};
          static const float kAngleOff[] = {0.f, 0.25f, -0.25f, 0.5f, -0.5f};
          const float step = 6.2831853f / (float)stalls;
          for (float rf : kRadii) {
            for (float af : kAngleOff) {
              float a2 = ang + af * step;
              float r2 = Rp * rf;
              Vec2 p2{s.center.x + std::cos(a2) * r2, s.center.y + std::sin(a2) * r2};
              bi = tryPlace(sid, p2, a2 + 3.14159265f, sp, B_Town, s.radius * 1.02f);
              if (bi >= 0) break;
            }
            if (bi >= 0) break;
          }
          if (bi >= 0 && chosen >= 0) s.marketStalls.push_back(bi);
          else if (chosen >= 0) log.warn(util::fmt("%s: no room for the %s stall", s.name.c_str(), econ.def(chosen).name.c_str()));
        }
      }
      // --- Guild halls (every guild with members, the government's hall is the town hall)
      // Halls stand on the square and the main streets; each trade's workshops keep together in a street of
      // their own, the smelly and noisy ones well away from the middle.
      auto byHall = [](const Frontage& f) { return f.dist - (f.half > 3.f ? 45.f : 0.f) - (f.square ? 30.f : 0.f); };
      std::vector<Vec2> quarter((size_t)J, s.center);
      for (int j = 0; j < J; ++j) {
        static const char* kFoul[] = {"tanners", "butchers", "founders", "blacksmith", "necromancer", "chandlers"};
        bool foul = false;
        for (auto* n : kFoul) foul |= jobs.at(j).id == n;
        const float ang = r.range(0.f, 6.2831853f), rr = s.radius * (foul ? r.range(0.62f, 0.78f) : r.range(0.25f, 0.5f));
        quarter[(size_t)j] = {s.center.x + std::cos(ang) * rr, s.center.y + std::sin(ang) * rr};
      }
      // An alehouse for every couple of hundred people, along the busier streets
      {
        const int more = (s.population - s.villagers) / 220;
        const uint32_t base = (uint32_t)(r.next() % 144u);
        auto name = [&](int k) {
          const uint32_t n = (base + (uint32_t)k * 31u) % 144u;  // no two alike in one town
          return signs::tavernName((int)(n % 12u), (int)(n / 12u));
        };
        for (auto& b : w.buildings)
          if (b.settlement == sid && b.structureId == "tavern") b.name = name(0), s.taverns.push_back(b.id);
        for (int k = 1; k <= more; ++k) {
          Spec sp{"tavern", "tavern", name(k), 10.5f, 11.f, 8.f, -1, BK_public, 0, true};
          const float ang = r.range(0.f, 6.2831853f), rr = s.radius * std::sqrt(r.range(0.05f, 0.6f));
          const Vec2 q{s.center.x + std::cos(ang) * rr, s.center.y + std::sin(ang) * rr};
          const int bi = placeOnStreet(sid, sp, [q](const Frontage& f) { return dist((f.a + f.b) * 0.5f, q) - f.half * 12.f; });
          if (bi >= 0) s.taverns.push_back(bi);
        }
      }
      auto placeWorkshop = [&](const Spec& sp) {
        const Vec2 q = quarter[(size_t)sp.job];
        return placeOnStreet(sid, sp, [q](const Frontage& f) { return dist((f.a + f.b) * 0.5f, q); }) >= 0;
      };
      for (int j = 0; j < J; ++j) {
        if (s.jobCounts[(size_t)j] <= 0) continue;
        if (s.jobCounts[(size_t)j] < kHallMembers) continue;  // too few to keep a hall; they meet on the square
        if (s.guildHall[(size_t)j] >= 0) continue;  // government meets in the town hall placed above
        const JobDef& job = jobs.at(j);
        const StructureDef* hall = job.guildHall();
        if (!hall) continue;
        Spec sp{hall->id, job.guildHallSprite, job.guildName + " Hall", hall->width, hall->depth, hall->height, j, BK_guildhall, std::max(hall->capacity, 4), true};
        sp.doorOffset = 1.2f;
        const int placedBi = placeOnStreet(sid, sp, byHall);
        if (placedBi >= 0) s.guildHall[(size_t)j] = placedBi;
        else log.warn(util::fmt("%s: no room for guild hall %s", s.name.c_str(), job.guildName.c_str()));
      }

      // --- Workplaces (non-farm jobs)
      // How many people would work in each kind of building: every trade counts for the first it names, and one whose
      // work changes from day to day for each in proportion.
      std::vector<float> hands(jobs.sites.size(), 0.f);
      for (int o = 0; o < jobs.occCount(); ++o) {
        const Occupation& oc = jobs.occ(o);
        const float people = (float)s.occCounts[(size_t)o];
        float often = 0, stays = 0;
        for (auto& t : oc.tasks) often += (float)t.often, stays += t.moves ? 0.f : (float)t.often;
        if (!oc.sites.empty()) hands[(size_t)oc.sites[0]] += people * (often > 0 ? stays / often : 1.f);
        for (auto& t : oc.tasks)
          if (t.moves && !t.place.sites.empty()) hands[(size_t)t.place.sites[0]] += people * (float)t.often / often;
      }
      std::vector<Spec> workSpecs, extraSpecs, countrySpecs;
      std::vector<uint8_t> ground;
      auto specOf = [&](const StructureDef& st, int j) { return Spec{st.id, st.sprite, st.name, st.width, st.depth, st.height, j, BK_workplace, std::max(1, st.capacity), true}; };
      for (int j = 0; j < J; ++j) {
        const JobDef& job = jobs.at(j);
        if (job.worksInHall) s.structureCount[(size_t)j] = 1;
        const bool established = s.isCity && s.guildHall[(size_t)j] >= 0 && s.jobCounts[(size_t)j] > 0;
        bool first = true;
        for (int k = 0; k < (int)job.structures.size(); ++k) {
          const StructureDef& st = job.structures[(size_t)k];
          if (st.publicBuilding || st.guildHall || (j == farmJob && k == 0)) continue;  // farmsteads come later
          float people = 0;
          for (size_t q = 0; q < jobs.sites.size(); ++q)
            if (jobs.sites[q].guild == j && jobs.sites[q].structure == k) people = hands[q];
          const int workers = (int)std::lround(people), cap = std::max(1, st.capacity);
          int count = workers >= std::max(1, st.hands) ? (workers + cap - 1) / cap : 0;
          // The city already supports the first workshop of each guild and the first tier of guild improvements; the
          // highest tier can only be commissioned by a ranking guild member (the player).
          const bool improvement = !first || job.worksInHall;
          if (count == 0 && established && st.hands == 0 && j != farmJob && st.minRank <= 1) {
            if (improvement) extraSpecs.push_back(specOf(st, j));
            else count = 1;
          }
          // the watch has its jail, the fire brigade its cistern and the army its armoury in every town where they have a hall
          if (count == 0 && job.worksInHall && !s.isCity && s.guildHall[(size_t)j] >= 0 && job.guild.ranks.size() > 1 && job.guild.ranks[1].requiresStructure == st.id) extraSpecs.push_back(specOf(st, j));
          first = false;
          s.structureCount[(size_t)j] += count;
          for (int c = 0; c < count; ++c) {
            if (st.ground == GR_street) workSpecs.push_back(specOf(st, j));
            else countrySpecs.push_back(specOf(st, j)), ground.push_back(st.ground);
          }
        }
      }
      int workFailed = 0;
      for (auto& sp : workSpecs)
        if (!placeWorkshop(sp)) ++workFailed;
      if (workFailed) log.warn(util::fmt("%s: %d workplaces did not fit", s.name.c_str(), workFailed));

      // --- Guild improvements (first tier) go in before homes: the markets and keeps need the best plots
      for (auto& sp : extraSpecs)
        if (!placeWorkshop(sp)) log.warn(util::fmt("%s: %s did not fit", s.name.c_str(), sp.name.c_str()));

      // --- Mills, tanneries, mines...: at the edge of town, by the water, in the woods and the hills
      for (size_t i = 0; i < countrySpecs.size(); ++i)
        if (placeInCountry(sid, countrySpecs[i], ground[i], r) < 0) --s.structureCount[(size_t)countrySpecs[i].job], log.info(util::fmt("%s has no place for a %s", s.name.c_str(), countrySpecs[i].name.c_str()));

      buildHomes(sid, (int)std::ceil((float)(s.population - s.villagers) / 5.f), (int)std::ceil((float)s.population / 5.f), r);
      if (std::none_of(w.villages.begin(), w.villages.end(), [&](const Settlement& v) { return v.town == sid; })) buildFarmsteads(sid, farmHands(s), r);

      // --- Attach doors to the street graph
      attachDoors(sid);

      // --- Port dressing (dock, ship, lighthouse)
      if (s.isPort) {
        Vec2 dir = s.gateHint;
        Vec2 dockMid = s.port;
        {
          Spec sp{"dock", "dock", "Dock", 26.f, 7.f, 2.f, -1, BK_public, 0, false};
          sp.doorOffset = 0.f;
          tryPlace(sid, dockMid, std::atan2(dir.y, dir.x), sp, B_Beach, 1e9f, false);
          Vec2 pd{s.port.x - dir.x * 4.f, s.port.y - dir.y * 4.f};
          if (w.biomeAt(pd.x, pd.y) == B_Town || w.biomeAt(pd.x, pd.y) == B_Beach) tryPlace(sid, pd, std::atan2(dir.y, dir.x), sp, w.biomeAt(pd.x, pd.y), 1e9f, false);
        }
        {
          Spec sp{"ship", "ship", "Ship's Berth", 20.f, 8.f, 14.f, -1, BK_public, 0, false};
          sp.doorOffset = 0.f;
          Vec2 q{s.dock.x + dir.x * 16.f, s.dock.y + dir.y * 16.f};
          tryPlace(sid, q, std::atan2(dir.y, dir.x) + 1.5707963f, sp, B_Sea, 1e9f, false);
        }
        {
          Spec sp{"lighthouse", "lighthouse", "Lighthouse", 8.f, 8.f, 24.f, -1, BK_public, 0, true};
          Vec2 perp{-dir.y, dir.x};
          bool up = false;
          for (int k = 0; k < 24 && !up; ++k) {  // either side of the dock, further out until there is room
            const float side = k & 1 ? -1.f : 1.f, out = 20.f + 5.f * (float)(k / 2);
            Vec2 q{s.port.x - dir.x * 10.f + perp.x * side * out, s.port.y - dir.y * 10.f + perp.y * side * out};
            uint8_t bb = w.biomeAt(q.x, q.y);
            if (bb == B_Beach || bb == B_Grass || bb == B_Town) up = tryPlace(sid, q, std::atan2(dir.y, dir.x), sp, bb, 1e9f) >= 0;
          }
        }
      }
    }
    for (auto& v : w.villages) buildVillage(v);
    pool.parallelFor(w.buildings.size(), 64, [&](size_t i, int) { town::finishBuilding(w, w.buildings[i]); });
    // global spatial index
    w.buildings.shrink_to_fit();
    w.buildSpatialIndex();
    for (auto& s : w.settlements) town::placeLanterns(w, s);
    log.info(util::fmt("Buildings: %d", (int)w.buildings.size()));
  }

  // ------------------------------------------------------------ population & stocks
  void runAllocate() {
    Rng ar = Rng::fromSeed(p.seed, 4242);
    allocatePopulation(w, jobs, econ, ar, log);
  }
};

}  // namespace

// ================================================================ public API

void allocatePopulation(World& w, const Jobs& jobs, const Economy& econ, Rng& rng, util::Log& log) {
  const int J = jobs.count(), O = jobs.occCount();
  double totalPop = 0;
  // The fraction of a person left over in one town is carried to the next, so that rare trades turn up
  // somewhere on the island in the right numbers instead of being rounded away everywhere.
  std::vector<double> carry((size_t)O, 0.0);
  std::vector<int> world((size_t)O, 0);
  int staple = 0;  // the commonest trade evens out the rounding
  for (int o = 0; o < O; ++o)
    if (jobs.occ(o).share > jobs.occ(staple).share) staple = o;
  int cityId = -1;
  for (auto& s : w.settlements) {
    if (s.isCity) cityId = s.id;
    s.jobCounts.assign((size_t)J, 0);
    s.structureCount.assign((size_t)J, 0);
    s.guildHall.assign((size_t)J, -1);
    s.occCounts.assign((size_t)O, 0);
    int assigned = 0;
    for (int o = 0; o < O; ++o) {
      const double exact = (double)jobs.occ(o).share * s.population + carry[(size_t)o];
      const int n = std::max(0, (int)std::floor(exact + 0.5));
      carry[(size_t)o] = exact - n;
      s.occCounts[(size_t)o] = n;
      assigned += n;
    }
    s.occCounts[(size_t)staple] += s.population - assigned;
    for (int o = 0; s.occCounts[(size_t)staple] < 0; o = (o + 1) % O)  // tiny towns: take from whoever has people
      if (o != staple && s.occCounts[(size_t)o] > 0) {
        s.occCounts[(size_t)o]--;
        s.occCounts[(size_t)staple]++;
      }
    for (int o = 0; o < O; ++o) world[(size_t)o] += s.occCounts[(size_t)o];
    totalPop += s.population;
  }
  // Nobody is left out: a trade too rare for any town still has one follower in the city.
  if (cityId >= 0) {
    Settlement& c = w.settlements[(size_t)cityId];
    for (int o = 0; o < O; ++o) {
      if (world[(size_t)o] > 0 || jobs.occ(o).share <= 0) continue;
      const int donor = (int)(std::max_element(c.occCounts.begin(), c.occCounts.end()) - c.occCounts.begin());
      if (c.occCounts[(size_t)donor] < 2) break;
      c.occCounts[(size_t)donor]--;
      c.occCounts[(size_t)o]++;
    }
  }
  // and no town goes without somebody to light its streets
  for (int o = 0; o < O; ++o) {
    if (jobs.occ(o).shift != SHIFT_lamps) continue;
    for (auto& s : w.settlements) {
      if (s.occCounts[(size_t)o] > 0 || s.occCounts[(size_t)staple] < 2) continue;
      s.occCounts[(size_t)staple]--;
      s.occCounts[(size_t)o]++;
    }
  }
  // Posts that every town has, whatever its size, are filled from the commonest trades, one from each in turn.
  for (auto& s : w.settlements) {
    std::vector<int> common((size_t)O);
    for (int o = 0; o < O; ++o) common[(size_t)o] = o;
    std::stable_sort(common.begin(), common.end(), [&](int l, int r) { return s.occCounts[(size_t)l] > s.occCounts[(size_t)r]; });
    size_t next = 0;
    for (int o = 0; o < O; ++o)
      for (int k = s.isCity ? jobs.occ(o).perCity : jobs.occ(o).perTown; k > 0; --k) {
        const size_t donor = (size_t)common[next++ % std::min<size_t>(8, common.size())];
        if (s.occCounts[donor] < 2) continue;
        s.occCounts[donor]--;
        s.occCounts[(size_t)o]++;
      }
  }
  for (auto& s : w.settlements)
    for (int o = 0; o < O; ++o) s.jobCounts[(size_t)jobs.occ(o).guild] += s.occCounts[(size_t)o];
  (void)econ;
  (void)rng;
  log.info(util::fmt("Population allocated: %.0f residents, %d trades in %d guilds, %d settlements", totalPop, O, J, (int)w.settlements.size()));
}

void initMarkets(World& w, const Jobs& jobs, const Economy& econ, WorldStats* so) {
  (void)jobs;
  int R = econ.count();
  double totalFood = 0, totalPop = 0;
  double minDays = 1e9;
  std::vector<double> totalStock((size_t)R, 0.0);
  for (auto& s : w.settlements) {
    s.marketStock.assign((size_t)R, 0.f);
    s.priceMul.assign((size_t)R, 1.f);
    for (auto* v : {&s.demandToday, &s.demandAvg, &s.supplyToday, &s.supplyAvg}) v->assign((size_t)R, 0.f);
    float pop = (float)s.population;
    float foodUnits = pop * w.params.initialFoodDays;
    float shareSum = 0;
    for (int f : econ.foods()) shareSum += econ.def(f).initialShare;
    for (int f : econ.foods()) {
      const ResourceDef& rd = econ.def(f);
      float share = shareSum > 1e-6f ? rd.initialShare / shareSum : 1.f / (float)econ.foods().size();
      float units = foodUnits * share;
      s.marketStock[(size_t)f] = units / std::max(0.01f, rd.nutrition);
      s.demandAvg[(size_t)f] = 0.9f * pop * share / std::max(0.01f, rd.nutrition);
    }
    for (int r = 0; r < R; ++r) {
      const ResourceDef& rd = econ.def(r);
      if (rd.food) continue;
      float days = w.params.initialGoodsDays / 60.f;
      s.marketStock[(size_t)r] = pop * rd.stockPerCapita * days;
      s.demandAvg[(size_t)r] = pop * rd.stockPerCapita / (rd.service ? 1.f : 15.f);  // the shelves are stocked for what is usually asked for
    }
    s.marketCoin = pop * 14.0;
    s.treasury = pop * 6.0;
    double fu = 0;
    for (int f : econ.foods()) fu += (double)s.marketStock[(size_t)f] * econ.def(f).nutrition;
    totalFood += fu;
    totalPop += pop;
    minDays = std::min(minDays, fu / std::max(1.0, (double)pop));
    for (int r = 0; r < R; ++r) totalStock[(size_t)r] += s.marketStock[(size_t)r];
  }
  if (so) {
    so->population = (int)totalPop;
    so->initialFoodUnits = totalFood;
    so->foodDays = (int)std::floor(std::min(minDays, 9999.0));
    so->initialStock = totalStock;
  }
}

bool generateWorld(const WorldParams& p, World& w, const Jobs& jobs, const Economy& econ, ThreadPool& pool, util::Log& log,
                   std::atomic<int>* progress, WorldStats* statsOut, const WorldGenHooks* hooks) {
  double t0 = util::nowSeconds();
  Gen g(p, w, jobs, econ, pool, log);
  g.progress = progress;
  g.hooks = hooks;
  g.S = std::clamp(p.size, 128, 2048);
  g.cell = p.cellMeters;
  g.N = (size_t)g.S * g.S;
  g.n.seed = p.seed * 2654435761u + 97u;
  g.setProgress(2);
  g.status("Shaping the island");
  w = World{};
  w.params = p;
  w.S = g.S;
  w.cell = g.cell;
  w.height.assign(g.N, 0.f);
  w.biome.assign(g.N, B_Sea);
  w.owner.assign(g.N, 255);
  w.roadFlag.assign(g.N, 0);
  w.bridgeFlag.assign(g.N, 0);
  w.riverFlag.assign(g.N, 0);
  w.farmCrop.assign(g.N, 0);
  w.cityIndex = -1;
  w.portIndex = -1;

  double stageT = util::nowSeconds();
  auto stamp = [&](const char* what) {
    double now = util::nowSeconds();
    log.info(util::fmt("  [gen] %-28s %6.0f ms", what, (now - stageT) * 1000.0));
    stageT = now;
  };
  land::raise(w, g.n, pool, g.open);
  stamp("heights");
  g.setProgress(18);
  if (const int made = land::carveRivers(w, g.n); made < p.riverCount)
    log.warn(util::fmt("Rivers: created %d of %d (not enough high ground)", made, p.riverCount));
  stamp("rivers");
  g.setProgress(30);
  g.placeSettlements();
  if (w.settlements.empty()) {
    log.error("World generation failed: no settlement sites found");
    return false;
  }
  stamp("settlements");
  g.setProgress(36);
  g.status("Raising the land");
  g.flatten(w.settlements);
  g.runAllocate();
  stamp("flatten");
  g.setProgress(42);
  g.status("Laying roads");
  g.genRoads();
  g.placeVillages();
  g.flatten(w.villages);
  g.genLanes();
  land::gradeRoads(w);
  stamp("roads");
  g.setProgress(55);
  g.status("Growing forests and fields");
  g.genBiomes();
  land::findPeaks(w);
  stamp("biomes");
  g.setProgress(70);
  g.status("Building the city and towns");
  g.placeBuildings();
  stamp("buildings");
  caves::dig(w);
  stamp("caves");
  climbs::find(w);
  stamp("climbs");
  lodes::lay(w);
  stamp("lodes");
  signposts::plant(w);
  stamp("signposts");
  g.setProgress(92);
  g.status("Stocking granaries");
  initMarkets(w, jobs, econ, statsOut);
  stamp("markets");

  // -------- stats
  WorldStats st;
  if (statsOut) st = *statsOut;
  int land = 0, forest = 0, farm = 0, river = 0;
  for (size_t i = 0; i < g.N; ++i) {
    uint8_t b = w.biome[i];
    if (b != B_Sea) ++land;
    if (b == B_Forest) ++forest;
    if (b == B_Farm) ++farm;
    if (b == B_River) ++river;
  }
  double cellKm2 = (double)w.cell * (double)w.cell / 1e6;
  st.population = 0;
  st.cityPop = w.cityIndex >= 0 ? w.settlements[(size_t)w.cityIndex].population : 0;
  for (auto& s : w.settlements) st.population += s.population;
  st.towns = (int)w.settlements.size() - (w.cityIndex >= 0 ? 1 : 0);
  st.buildings = (int)w.buildings.size();
  st.portTown = w.portIndex;
  st.landKm2 = land * cellKm2;
  st.forestPct = land > 0 ? 100.0 * forest / land : 0;
  st.farmPct = land > 0 ? 100.0 * farm / land : 0;
  st.riverCells = river;
  double roadKm = 0;
  for (auto& r : w.roads) roadKm += r.length / 1000.0;
  for (auto& v : w.villages)
    for (size_t i = 0; i + 1 < v.way.size(); ++i) roadKm += dist(v.way[i], v.way[i + 1]) / 1000.0;
  st.villages = (int)w.villages.size();
  st.roadKm = roadKm;
  st.genMs = (util::nowSeconds() - t0) * 1000.0;
  if (statsOut) *statsOut = st;
  g.status("Done");
  g.setProgress(100);
  log.info(util::fmt("World generated in %.0f ms: pop=%d, buildings=%d, land=%.0f km2, forest=%.0f%%, farm=%.0f%%, roads=%.1f km",
                     st.genMs, st.population, st.buildings, st.landKm2, st.forestPct, st.farmPct, st.roadKm));
  return true;
}
