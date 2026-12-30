#include "world/lodes.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "world/climbs.h"

namespace lodes {

namespace {
// GUESS: metres, and ore as in GoldRules, picked by looking at the islands the generator makes.
constexpr float kApart = 900.f, kFromHouses = 700.f, kFromClimbs = 200.f;
constexpr float kLow = 30.f, kGentle = 0.12f, kSteep = 0.75f;
constexpr float kCampRoom = 8.f;
constexpr float kKm2Each = 14.f;      // of land to an outcrop
constexpr size_t kLeast = 8, kMost = 40;
constexpr float kGolden = 0.5f;       // the part of them with gold
constexpr float kPoor = 220.f, kRich = 900.f;
constexpr float kNear = 7500.f;       // as the crow flies, within which every town has one with gold if there is any outcrop

float slope(const World& w, Vec2 p) {
  constexpr float d = 9.f;
  const float dx = w.surfaceAt(p.x + d, p.y) - w.surfaceAt(p.x - d, p.y), dy = w.surfaceAt(p.x, p.y + d) - w.surfaceAt(p.x, p.y - d);
  return std::hypot(dx, dy) / (2.f * d);
}

float riches(int i, uint32_t seed) { return kPoor + (kRich - kPoor) * std::pow(hashFloat(i, (int)seed, 9901), 2.f); }
}  // namespace

void lay(World& w) {
  w.lodes.clear();
  if (w.settlements.empty()) return;
  size_t land = 0;
  for (uint8_t b : w.biome) land += b != B_Sea;
  const float km2 = (float)land * w.cell * w.cell * 1e-6f;
  const size_t want = std::clamp((size_t)(km2 / kKm2Each), kLeast, kMost);
  Rng r = Rng::fromSeed(w.params.seed, 9900);
  const std::vector<const Settlement*> places = w.places();
  const float size = w.worldSizeMeters();
  int walks = 0;
  for (int t = 0; t < 9000 && w.lodes.size() < want && walks < 150; ++t) {
    const Vec2 p{r.f() * size, r.f() * size};
    const uint8_t b = w.biomeAt(p.x, p.y);
    if (b != B_Grass && b != B_Forest && b != B_Rock && b != B_Mountain) continue;
    if (w.surfaceAt(p.x, p.y) < kLow) continue;
    if (const float s = slope(w, p); s < kGentle || s > kSteep) continue;
    if (std::any_of(places.begin(), places.end(), [&](const Settlement* s) { return dist(s->center, p) < s->radius + kFromHouses; })) continue;
    if (std::any_of(w.lodes.begin(), w.lodes.end(), [&](const Lode& l) { return dist(l.at, p) < kApart; })) continue;
    if (std::any_of(w.climbs.begin(), w.climbs.end(), [&](const ClimbSite& c) { return dist(c.camp, p) < kFromClimbs || dist(c.foot, p) < kFromClimbs; })) continue;
    if (w.atCaveMouth(p.x, p.y, 40.f) || w.buildingAt(p.x, p.y, 60.f) >= 0 || climbs::uneven(w, p, 3.f) > 4.f) continue;
    const Settlement* near = &w.settlements[0];
    for (auto& s : w.settlements)
      if (dist2(s.center, p) < dist2(near->center, p)) near = &s;
    if (dist(near->center, p) > kFurthest * 0.9f) continue;
    // level ground for a camp close by
    Lode l;
    l.at = p;
    float best = 1e9f;
    for (int k = 0; k < 90; ++k) {
      const float a = 2.399963f * (float)k, d = 19.f + 0.5f * (float)k;
      const Vec2 q{p.x + std::cos(a) * d, p.y + std::sin(a) * d};
      const float rough = climbs::uneven(w, q, kCampRoom);
      if (rough > 2.2f || w.atCaveMouth(q.x, q.y, 20.f)) continue;
      if (rough * 20.f + d < best) best = rough * 20.f + d, l.camp = q;
    }
    std::vector<Vec2> way;
    if (best > 1e8f || !climbs::trail(w, l.camp, p, 160.f, way)) continue;
    ++walks;
    if (!climbs::trail(w, near->center, l.camp, kFurthest, way, kCartSteep)) continue;
    const int i = (int)w.lodes.size();
    if (hashFloat(i, (int)w.params.seed, 9902) < kGolden) l.gold = riches(i, w.params.seed);
    w.lodes.push_back(l);
  }
  // no town is left without a hope
  for (auto& s : w.settlements) {
    int nearest = -1;
    bool gold = false;
    for (size_t i = 0; i < w.lodes.size(); ++i) {
      const float d = dist(w.lodes[i].at, s.center);
      if (d > kNear) continue;
      gold |= w.lodes[i].gold > 0;
      if (nearest < 0 || d < dist(w.lodes[(size_t)nearest].at, s.center)) nearest = (int)i;
    }
    if (!gold && nearest >= 0) w.lodes[(size_t)nearest].gold = riches(nearest, w.params.seed);
  }
}

std::string whereabouts(const World& w, const Lode& l, const Settlement& from) {
  static const char* const kWay[] = {"east", "south-east", "south", "south-west", "west", "north-west", "north", "north-east"};  // the map's y goes down
  const float a = std::atan2(l.at.y - from.center.y, l.at.x - from.center.x);
  const int k = ((int)std::lround(a / 0.785398f) + 8) % 8;
  return std::string(w.surfaceAt(l.at.x, l.at.y) > 250.f ? "in the mountains " : "in the hills ") + kWay[k] + " of " + from.name;
}

}  // namespace lodes
