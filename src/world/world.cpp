#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "core/rng.h"
#include "core/util.h"

// ---------------------------------------------------------------- WorldParams

std::string WorldParams::toXml() const {
  std::string s = "<world\n";
  auto a = [&](const char* k, const std::string& v) { s += "    " + std::string(k) + "=\"" + v + "\"\n"; };
  a("seed", std::to_string(seed));
  a("size", std::to_string(size));
  a("cell-meters", util::fmt("%.2f", cellMeters));
  a("city-count", std::to_string(cityCount));
  a("town-count", std::to_string(townCount));
  a("island-radius", util::fmt("%.3f", islandRadius));
  a("coast-roughness", util::fmt("%.3f", coastRoughness));
  a("mountains", util::fmt("%.3f", mountains));
  a("forest-coverage", util::fmt("%.3f", forestCoverage));
  a("farm-belt", util::fmt("%.3f", farmBelt));
  a("river-count", std::to_string(riverCount));
  a("river-width", util::fmt("%.2f", riverWidth));
  a("road-network", util::fmt("%.3f", roadNetwork));
  a("city-population", std::to_string(cityPopulation));
  a("town-population-min", std::to_string(townPopulationMin));
  a("town-population-max", std::to_string(townPopulationMax));
  a("village-people", std::to_string(villagePeople));
  a("min-town-spacing", util::fmt("%.3f", minTownSpacing));
  a("initial-food-days", util::fmt("%.1f", initialFoodDays));
  a("initial-goods-days", util::fmt("%.1f", initialGoodsDays));
  s += "/>\n";
  return s;
}

static uint32_t attrU32(const xml::Node& n, const char* k, uint32_t d) {
  if (!n.has(k)) return d;
  return (uint32_t)std::strtoul(n.attr(k).c_str(), nullptr, 10);
}
static int attrI(const xml::Node& n, const char* k, int d) {
  if (!n.has(k)) return d;
  return (int)std::strtol(n.attr(k).c_str(), nullptr, 10);
}
static float attrF(const xml::Node& n, const char* k, float d) {
  if (!n.has(k)) return d;
  return std::strtof(n.attr(k).c_str(), nullptr);
}

WorldParams WorldParams::fromXml(const xml::Node& n, WorldParams p) {
  p.seed = attrU32(n, "seed", p.seed);
  p.size = std::clamp(attrI(n, "size", p.size), 128, 2048);
  p.cellMeters = std::clamp(attrF(n, "cell-meters", p.cellMeters), 8.f, 128.f);
  p.cityCount = std::clamp(attrI(n, "city-count", p.cityCount), 0, 3);
  p.townCount = std::clamp(attrI(n, "town-count", p.townCount), 0, 16);
  p.islandRadius = std::clamp(attrF(n, "island-radius", p.islandRadius), 0.4f, 0.98f);
  p.coastRoughness = std::clamp(attrF(n, "coast-roughness", p.coastRoughness), 0.f, 1.2f);
  p.mountains = std::clamp(attrF(n, "mountains", p.mountains), 0.f, 1.f);
  p.forestCoverage = std::clamp(attrF(n, "forest-coverage", p.forestCoverage), 0.f, 0.9f);
  p.farmBelt = std::clamp(attrF(n, "farm-belt", p.farmBelt), 0.f, 1.f);
  p.riverCount = std::clamp(attrI(n, "river-count", p.riverCount), 0, 24);
  p.riverWidth = std::clamp(attrF(n, "river-width", p.riverWidth), 0.8f, 5.f);
  p.roadNetwork = std::clamp(attrF(n, "road-network", p.roadNetwork), 0.f, 1.f);
  p.cityPopulation = std::clamp(attrI(n, "city-population", p.cityPopulation), 200, 20000);
  p.townPopulationMin = std::clamp(attrI(n, "town-population-min", p.townPopulationMin), 100, 10000);
  p.townPopulationMax = std::clamp(attrI(n, "town-population-max", p.townPopulationMax), p.townPopulationMin, 20000);
  p.villagePeople = std::clamp(attrI(n, "village-people", p.villagePeople), 0, 600);
  p.minTownSpacing = std::clamp(attrF(n, "min-town-spacing", p.minTownSpacing), 0.04f, 0.4f);
  p.initialFoodDays = std::clamp(attrF(n, "initial-food-days", p.initialFoodDays), 0.f, 400.f);
  p.initialGoodsDays = std::clamp(attrF(n, "initial-goods-days", p.initialGoodsDays), 0.f, 400.f);
  return p;
}

bool WorldParams::save(const std::string& path) const {
  return util::writeTextFile(path, "<?xml version=\"1.0\"?>\n" + toXml());
}

bool WorldParams::load(const std::string& path) {
  xml::Node root;
  std::string err;
  if (!xml::parseFile(path, root, err)) return false;
  if (root.tag != "world") return false;
  *this = fromXml(root, WorldParams{});
  return true;
}

// ---------------------------------------------------------------- World helpers

// The room on this floor that holds the point; on a threshold the nearer one.
static int roomAt(const Building& b, const Vec2& l, int floor) {
  int best = 0;
  float bd = 1e30f;
  for (size_t i = 0; i < b.rooms.size(); ++i) {
    const Room& r = b.rooms[i];
    if (r.floor != floor) continue;
    const float d = std::max({r.u0 - l.x, l.x - r.u1, 0.f}) + std::max({r.v0 - l.y, l.y - r.v1, 0.f});
    if (d < bd) bd = d, best = (int)i;
  }
  return best;
}

float World::heightAt(float wx, float wy) const {
  float gx = wx / cell - 0.5f, gy = wy / cell - 0.5f;
  int x0 = (int)std::floor(gx), y0 = (int)std::floor(gy);
  float fx = gx - x0, fy = gy - y0;
  float h00 = hClamp(x0, y0), h10 = hClamp(x0 + 1, y0), h01 = hClamp(x0, y0 + 1), h11 = hClamp(x0 + 1, y0 + 1);
  return (h00 * (1 - fx) + h10 * fx) * (1 - fy) + (h01 * (1 - fx) + h11 * fx) * fy;
}

float World::pierLength(const Building& dock) const {
  for (float d = 0; d <= 120.f; d += 2.f) {
    const Vec2 p = dock.toWorld(0, dock.d * 0.5f + d);
    if (biomeAt(p.x, p.y) == B_Sea && heightAt(p.x, p.y) < -1.f) return d;
  }
  return 0;
}

float World::surfaceAt(float wx, float wy) const {
  const float gx = wx / cell, gy = wy / cell;
  const int x = (int)std::floor(gx), y = (int)std::floor(gy);
  const float fx = gx - (float)x, fy = gy - (float)y;
  auto corner = [&](int i, int j) { return 0.25f * (hClamp(i - 1, j - 1) + hClamp(i, j - 1) + hClamp(i - 1, j) + hClamp(i, j)); };
  const float b = corner(x + 1, y), c = corner(x, y + 1);
  if (fx + fy <= 1.f) {
    const float a = corner(x, y);
    return a + (b - a) * fx + (c - a) * fy;
  }
  const float d = corner(x + 1, y + 1);
  return d + (c - d) * (1.f - fx) + (b - d) * (1.f - fy);
}

int World::insideOf(float wx, float wy, int* room, int floor) const {
  const int bi = buildingAt(wx, wy, 0.f);
  if (bi < 0 || buildings[(size_t)bi].rooms.empty()) return -1;
  if (room) *room = roomAt(buildings[(size_t)bi], buildings[(size_t)bi].toLocal(wx, wy), floor);
  return bi;
}

int World::floorAt(float wx, float wy, int floor) const {
  const int bi = buildingAt(wx, wy, 0.f);
  if (bi < 0 || !buildings[(size_t)bi].twoFloors()) return 0;
  const Building& b = buildings[(size_t)bi];
  return floorAfter(b, b.toLocal(wx, wy), floor);
}

bool World::onStairs(float wx, float wy) const {
  const int bi = buildingAt(wx, wy, 0.f);
  return bi >= 0 && buildings[(size_t)bi].stairs.holds(buildings[(size_t)bi].toLocal(wx, wy));
}

float World::groundAt(float wx, float wy, int floor) const {
  const int bi = insideOf(wx, wy);
  if (bi < 0) return surfaceAt(wx, wy);
  const Building& b = buildings[(size_t)bi];
  const Vec2 l = b.toLocal(wx, wy);
  if (b.stairs.holds(l)) return b.floorY + b.stairs.climbed(l) * (floorLevel(b, 1) - b.floorY);
  return floorLevel(b, b.twoFloors() ? floor : 0);
}

int World::caveNear(float wx, float wy, float margin) const {
  for (size_t i = 0; i < caves.size(); ++i) {
    const float dx = wx - caves[i].midX, dy = wy - caves[i].midY, r = caves[i].reach + margin;
    if (dx * dx + dy * dy < r * r) return (int)i;
  }
  return -1;
}

bool World::atCaveMouth(float wx, float wy, float radius) const {
  const int c = caveNear(wx, wy, radius);
  if (c < 0) return false;
  const Cave& k = caves[(size_t)c];
  const float dx = wx - k.mouthX, dy = wy - k.mouthY, along = dx * k.dirX + dy * k.dirY, aside = std::fabs(dy * k.dirX - dx * k.dirY);
  return along > -12.f - radius && along < 9.f + radius && aside < 3.2f + radius;
}

float World::standingAt(float wx, float wy, float y, int floor, int* cave) const {
  if (cave) *cave = -1;
  const float up = groundAt(wx, wy, floor);
  const int c = caveNear(wx, wy);
  if (c < 0) return up;
  const Cave::Spot s = caves[(size_t)c].at(wx, wy);
  // on the hill, unless the hillside is open here or they are below it
  if (!s.in || up <= s.floor || (up >= s.roof && y > up - 0.9f)) return up;
  if (cave && up > s.floor + 2.2f) *cave = c;
  return s.floor;
}

bool World::rockAt(float wx, float wy, float y, float radius) const {
  if (surfaceAt(wx, wy) < y + 0.5f) return false;  // out in the open
  const int c = caveNear(wx, wy);
  if (c < 0) return true;
  const Cave::Spot s = caves[(size_t)c].at(wx, wy);
  return s.gap < radius || s.floor > y + 0.7f;
}

bool blockedInside(const Building& b, const Vec2& l, float radius, bool furniture, int floor) {
  const float hu = b.w * 0.5f, hv = b.d * 0.5f, au = std::fabs(l.x), in = 0.2f + radius;  // the walls have some thickness
  if (au > hu - in || l.y < -hv + in) return true;
  if (l.y > hv - in && (floor > 0 || au > doorHalf(b) - radius)) return true;
  if (b.twoFloors()) {  // the closed side of the flight; upstairs the banister goes on to the front wall
    const Stairs& s = b.stairs;
    if (std::fabs(l.x - s.inner()) < radius + 0.08f && l.y > s.v0 - radius && (floor > 0 || l.y < s.v1 + radius)) return true;
    // downstairs its high end is closed too
    if (floor == 0 && std::fabs(l.y - s.v0) < radius + 0.08f && l.x > s.u0 - radius && l.x < s.u1 + radius) return true;
  }
  for (auto& p : b.partitions) {
    if (p.floor != floor) continue;
    const bool alongU = p.v0 == p.v1;
    const float along = alongU ? l.x : l.y, off = std::fabs(alongU ? l.y - p.v0 : l.x - p.u0);
    if (off > radius + 0.08f || along < (alongU ? p.u0 : p.v0) - radius || along > (alongU ? p.u1 : p.v1) + radius) continue;
    if (along > p.gap0 + radius && along < p.gap1 - radius) continue;
    return true;
  }
  if (furniture)
    for (auto& f : b.furniture)
      if (b.rooms[f.room].floor == floor && std::fabs(l.x - f.u) < f.w * 0.5f + radius * 0.5f && std::fabs(l.y - f.v) < f.d * 0.5f + radius * 0.5f) return true;
  return false;
}

bool blockedInYard(const Building& b, const Vec2& l, float radius) {
  for (auto& f : b.furniture)
    if (std::fabs(l.x - f.u) < f.w * 0.5f + radius && std::fabs(l.y - f.v) < f.d * 0.5f + radius) return true;
  return false;
}

bool World::blocked(float wx, float wy, float radius, bool furniture, int floor) const {
  if (bgW <= 0) return false;
  const int gx = std::clamp((int)std::floor(wx / (cell * bgBucket)), 0, bgW - 1);
  const int gy = std::clamp((int)std::floor(wy / (cell * bgBucket)), 0, bgW - 1);
  for (int bi : bgrid[(size_t)gy * bgW + gx]) {
    const Building& b = buildings[(size_t)bi];
    if (!b.solid) continue;
    const float reach = 0.5f * std::sqrt(b.w * b.w + b.d * b.d) + radius;
    if (dist2({b.x, b.y}, {wx, wy}) > reach * reach) continue;
    const Vec2 l = b.toLocal(wx, wy);
    const float hu = b.w * 0.5f, hv = b.d * 0.5f, au = std::fabs(l.x), av = std::fabs(l.y);
    if (au > hu + radius || av > hv + radius) continue;
    if (b.yard) {
      if (blockedInYard(b, l, radius)) return true;
      continue;
    }
    if (b.rooms.empty()) return true;
    if (blockedInside(b, l, radius, furniture, b.twoFloors() ? floor : 0)) return true;
  }
  return false;
}

bool World::clearLine(Vec2 a, Vec2 b) const {
  const float len = dist(a, b);
  const int n = (int)std::ceil(len);
  for (int i = 0; i <= n; ++i) {
    const Vec2 p = a + (b - a) * ((float)i / (float)std::max(1, n));
    if (blocked(p.x, p.y, 0.3f)) return false;
  }
  return true;
}

void World::straighten(std::vector<Vec2>& way, size_t from) const {
  size_t kept = from;
  for (size_t i = from; i + 1 < way.size(); ++kept) {
    size_t next = i + 1;
    for (size_t k = std::min(way.size() - 1, i + 6); k > next; --k)
      if (dist2(way[i], way[k]) < 70.f * 70.f && clearLine(way[i], way[k])) next = k;
    way[kept + 1] = way[next];
    i = next;
  }
  way.resize(std::min(way.size(), kept + 1));
}

Vec2 World::roomSpot(const Building& b, int room, uint32_t key) const {
  const Room& r = b.rooms[(size_t)std::clamp(room, 0, (int)b.rooms.size() - 1)];
  const float m = 0.4f;
  Vec2 best{(r.u0 + r.u1) * 0.5f, (r.v0 + r.v1) * 0.5f};
  const Stairs& s = b.stairs;
  const bool stairs = b.twoFloors() && (r.type == RM_landing || room == 0);  // they end in this room
  if (r.type == RM_landing) best.y = (r.v0 + s.v0) * 0.5f;
  for (int t = 0; t < 14; ++t) {
    const float u = r.u0 + m + (r.u1 - r.u0 - 2 * m) * hashFloat((int)key, t, 9101), v = r.v0 + m + (r.v1 - r.v0 - 2 * m) * hashFloat((int)key, t, 9102);
    bool free = !stairs || u < s.u0 - m || u > s.u1 + m || v < s.v0 - m;
    for (auto& f : b.furniture)
      if (b.rooms[f.room].floor == r.floor && std::fabs(u - f.u) < f.w * 0.5f + 0.25f && std::fabs(v - f.v) < f.d * 0.5f + 0.25f) { free = false; break; }
    if (free) { best = {u, v}; break; }
  }
  return b.toWorld(best.x, best.y);
}

void World::indoorRoute(const Building& b, Vec2 from, Vec2 to, std::vector<Vec2>& out, int fromFloor, int toFloor) const {
  const size_t n = b.rooms.size();
  const float front = b.d * 0.5f, kStep = 0.4f;  // kStep: how far either side of a doorway to aim for, to cross it squarely
  const Vec2 a = b.toLocal(from.x, from.y), z = b.toLocal(to.x, to.y);
  auto inside = [&](const Vec2& l) { return std::fabs(l.x) <= b.w * 0.5f && std::fabs(l.y) <= front; };
  const bool aIn = inside(a), zIn = inside(z);
  if (n == 0 || (!aIn && !zIn)) {
    out.push_back(to);
    return;
  }
  const Stairs& st = b.stairs;
  Vec2 at = a;
  int floor = aIn ? fromFloor : 0;
  auto go = [&](const Vec2& p) { out.push_back(b.toWorld(p.x, p.y)), at = p; };
  // On through one room to a point in it, round the stairs if they are in between.
  auto cross = [&](const Vec2& p) {
    auto byStairs = [&](const Vec2& q) { const Room& r = b.rooms[(size_t)roomAt(b, q, floor)]; return &r == &b.rooms[0] || r.type == RM_landing; };
    if (b.twoFloors() && !st.holds(at) && !st.holds(p) && byStairs(at) && byStairs(p)) {
      // Along the wall there is the foot of the flight (1) and the place behind it (-1); the rest of the room is
      // beside it (0). Upstairs the opening goes on to the front wall.
      const float off = 0.45f, by = st.inner() - (float)st.side * off;
      auto zone = [&](const Vec2& q) { return (q.x - st.inner()) * (float)st.side < 0.f ? 0 : (floor > 0 || q.y < st.v0 ? -1 : 1); };
      auto turn = [&](int z) { return z > 0 ? st.v1 + off : st.v0 - off; };
      const int from = zone(at), to = zone(p);
      if (from != to) {
        // straight past the end if that is clear of the corner, else round it
        const float brush = st.inner() - (float)st.side * 0.2f;  // a little to the side of it
        const float v = at.y + (p.y - at.y) * (brush - at.x) / (std::fabs(p.x - at.x) > 1e-3f ? p.x - at.x : 1e-3f);
        auto clear = [&](int z) { return z > 0 ? v > turn(z) : v < turn(z); };
        const bool direct = from == 0 ? clear(to) : (to == 0 && clear(from));
        if (!direct) {
          if (from != 0) go({st.mid(), turn(from)}), go({by, turn(from)});
          if (to != 0) go({by, turn(to)}), go({st.mid(), turn(to)});
        }
      }
      if (zone(at) == 0 && to == 0) {  // past the whole flight: not so close as to brush against it
        const float along = std::fabs(p.y - at.y) > 1e-3f ? p.y - at.y : 1e-3f;
        auto brushes = [&](float v) {  // where the way is level with this end of it, or as near as it gets
          const float t = std::clamp((v - at.y) / along, 0.f, 1.f), y = at.y + along * t;
          return y > st.v0 - 0.1f && y < st.v1 + 0.1f && (at.x + (p.x - at.x) * t - st.inner()) * (float)st.side > -0.15f;
        };
        if (brushes(st.v0) || brushes(st.v1)) go({by, std::clamp(at.y, turn(-1), turn(1))}), go({by, std::clamp(p.y, turn(-1), turn(1))});
      }
    }
    go(p);
  };
  const Vec2 step{0.f, front + kStep}, hall{0.f, front - 0.2f - kStep};
  if (!aIn) go(step);
  if (!aIn || (floor == 0 && a.y > hall.y && std::fabs(a.x) < doorHalf(b))) go(hall);  // clear of the door posts
  // The ways on from a room: doorways, and the stairs (numbered after the last doorway).
  const int kFlight = (int)b.partitions.size();
  struct Way { Vec2 s0, s1; int r0 = -1, r1 = -1; };
  std::vector<Way> ways((size_t)kFlight + 1);
  for (int i = 0; i < kFlight; ++i) {
    const Partition& p = b.partitions[(size_t)i];
    if (p.gap0 >= p.gap1) continue;
    Way& w = ways[(size_t)i];
    const float m = (p.gap0 + p.gap1) * 0.5f;
    if (p.v0 == p.v1) w.s0 = {m, p.v0 - kStep}, w.s1 = {m, p.v0 + kStep};
    else w.s0 = {p.u0 - kStep, m}, w.s1 = {p.u0 + kStep, m};
    w.r0 = roomAt(b, w.s0, p.floor), w.r1 = roomAt(b, w.s1, p.floor);
  }
  if (b.twoFloors()) {
    Way& w = ways[(size_t)kFlight];
    w.s0 = {st.mid(), st.v1 + 0.45f}, w.s1 = {st.mid(), st.v0 - 0.45f};
    w.r0 = roomAt(b, w.s0, 0), w.r1 = roomAt(b, w.s1, 1);
  }
  const int start = roomAt(b, at, floor), goal = roomAt(b, zIn ? z : hall, zIn ? toFloor : 0);
  // breadth first from the goal, so that the links lead from the start towards it
  std::vector<int> via(n, -1), next(n, -1), todo{goal};
  next[(size_t)goal] = goal;
  for (size_t k = 0; k < todo.size() && next[(size_t)start] < 0; ++k)
    for (size_t i = 0; i < ways.size(); ++i) {
      const Way& w = ways[i];
      const int other = w.r0 == todo[k] ? w.r1 : (w.r1 == todo[k] ? w.r0 : -1);
      if (other < 0 || next[(size_t)other] >= 0) continue;
      next[(size_t)other] = todo[k];
      via[(size_t)other] = (int)i;
      todo.push_back(other);
    }
  for (int r = start; r != goal && next[(size_t)r] >= 0; r = next[(size_t)r]) {
    const int i = via[(size_t)r];
    const Way& w = ways[(size_t)i];
    const bool ahead = w.r0 == r;
    if (i == kFlight) {
      const Vec2 foot{st.mid(), st.v1 - 0.1f}, top{st.mid(), st.v0 + 0.1f};
      if (!st.holds(at)) cross(ahead ? w.s0 : w.s1), go(ahead ? foot : top);
      go(ahead ? top : foot);
      floor = ahead ? 1 : 0;
      go(ahead ? w.s1 : w.s0);
      continue;
    }
    if (st.holds(at)) go(floor > 0 ? Vec2{st.mid(), st.v0 - 0.45f} : Vec2{st.mid(), st.v1 + 0.45f});  // they were standing on the stairs
    cross(ahead ? w.s0 : w.s1);
    go(ahead ? w.s1 : w.s0);
  }
  if (st.holds(at) && !(zIn && st.holds(z))) go(floor > 0 ? Vec2{st.mid(), st.v0 - 0.45f} : Vec2{st.mid(), st.v1 + 0.45f});
  if (zIn) cross(z);
  else cross(hall), go(step), go(z);
  out.back() = to;
}

std::string roomName(const Building& b, int room) {
  static const char* kNames[RM_COUNT] = {"Hall", "Kitchen", "Bedchamber", "Shop", "Workshop", "Store room", "Office", "Council chamber",
                                         "Taproom", "Nave", "Ward", "Dormitory", "Cell", "Landing"};
  if (room < 0 || room >= (int)b.rooms.size()) return "";
  const uint8_t t = b.rooms[(size_t)room].type;
  std::string n = kNames[t];
  if (b.kind == BK_home && t == RM_workroom) n = "Workroom";
  if (b.kind == BK_guildhall && t == RM_hall) n = "Great hall";
  if (b.spriteName == "temple" && t == RM_office) n = b.rooms[(size_t)room].floor ? "Scriptorium" : "Vestry";
  if (b.spriteName == "tavern" && t == RM_chamber) n = "Guest room";
  if (b.spriteName == "healer" && t == RM_shop) n = "Dispensary";
  if ((b.spriteName == "watch_house" || b.spriteName == "jail") && t == RM_office) n = "Guardroom";
  int same = 0, nth = 0;
  for (int i = 0; i < (int)b.rooms.size(); ++i)
    if (b.rooms[(size_t)i].type == t && !(n == "Vestry" || n == "Scriptorium")) nth += i <= room, ++same;
  if (same > 1) n += " " + std::to_string(nth);
  return n;
}

float World::slopeAt(int x, int y) const {
  float dx = (hClamp(x + 1, y) - hClamp(x - 1, y)) / (2 * cell);
  float dy = (hClamp(x, y + 1) - hClamp(x, y - 1)) / (2 * cell);
  return std::sqrt(dx * dx + dy * dy);  // rise over run (0 = flat)
}

void World::buildSpatialIndex() {
  bgBucket = 8;
  bgW = (S + bgBucket - 1) / bgBucket;
  bgrid.assign((size_t)bgW * bgW, {});
  for (size_t i = 0; i < buildings.size(); ++i) spatialAdd((int)i);
}

void World::spatialAdd(int bi) {
  if (bgW <= 0) return;
  const Building& b = buildings[(size_t)bi];
  float r = 0.5f * std::sqrt(b.w * b.w + b.d * b.d);
  const float bucketMeters = cell * (float)bgBucket;
  int x0 = std::clamp((int)std::floor((b.x - r) / bucketMeters), 0, bgW - 1);
  int x1 = std::clamp((int)std::floor((b.x + r) / bucketMeters), 0, bgW - 1);
  int y0 = std::clamp((int)std::floor((b.y - r) / bucketMeters), 0, bgW - 1);
  int y1 = std::clamp((int)std::floor((b.y + r) / bucketMeters), 0, bgW - 1);
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) bgrid[(size_t)y * bgW + x].push_back(bi);
}

void World::buildingsNear(float wx, float wy, float radius, std::vector<int>& out) const {
  out.clear();
  if (bgW <= 0) return;
  int gx0 = (int)std::floor((wx - radius) / (cell * bgBucket));
  int gx1 = (int)std::floor((wx + radius) / (cell * bgBucket));
  int gy0 = (int)std::floor((wy - radius) / (cell * bgBucket));
  int gy1 = (int)std::floor((wy + radius) / (cell * bgBucket));
  float r2 = radius * radius;
  for (int gy = std::max(0, gy0); gy <= std::min(bgW - 1, gy1); ++gy)
    for (int gx = std::max(0, gx0); gx <= std::min(bgW - 1, gx1); ++gx)
      for (int bi : bgrid[(size_t)gy * bgW + gx]) {
        const Building& b = buildings[(size_t)bi];
        if (dist2({b.x, b.y}, {wx, wy}) <= r2) out.push_back(bi);
      }
}

static bool pointInBuilding(const Building& b, float px, float py, float pad) {
  float dx = px - b.x, dy = py - b.y;
  float c = std::cos(-b.rot), s = std::sin(-b.rot);
  float lx = dx * c - dy * s, ly = dx * s + dy * c;
  // local x runs along the facing direction (depth), local y along the frontage (width)
  return std::fabs(lx) <= b.d * 0.5f + pad && std::fabs(ly) <= b.w * 0.5f + pad;
}

int World::buildingAt(float wx, float wy, float pad) const {
  if (bgW <= 0) return -1;
  int gx = std::clamp((int)std::floor(wx / (cell * bgBucket)), 0, bgW - 1);
  int gy = std::clamp((int)std::floor(wy / (cell * bgBucket)), 0, bgW - 1);
  int best = -1;
  float bestD = 1e30f;
  for (int bi : bgrid[(size_t)gy * bgW + gx]) {
    const Building& b = buildings[(size_t)bi];
    if (!b.solid) continue;
    if (pointInBuilding(b, wx, wy, pad)) {
      float d = dist2({b.x, b.y}, {wx, wy});
      if (d < bestD) {
        bestD = d;
        best = bi;
      }
    }
  }
  return best;
}

int World::countStructures(int settlement, const std::string& structureId) const {
  int n = 0;
  for (auto& b : buildings)
    if (b.settlement == settlement && b.structureId == structureId) ++n;
  return n;
}

const Building* World::findPublic(int settlement, const std::string& structureId, int village) const {
  for (auto& b : buildings)
    if (b.settlement == settlement && b.village == village && b.kind != BK_home && b.structureId == structureId) return &b;
  return nullptr;
}

const Building* World::findGuildHall(int settlement, int job) const {
  if (settlement < 0 || settlement >= (int)settlements.size()) return nullptr;
  const Settlement& s = settlements[(size_t)settlement];
  if (job < 0 || job >= (int)s.guildHall.size()) return nullptr;
  int bi = s.guildHall[(size_t)job];
  return bi >= 0 ? &buildings[(size_t)bi] : nullptr;
}

std::vector<const Settlement*> World::places() const {
  std::vector<const Settlement*> v;
  for (auto* all : {&settlements, &villages})
    for (auto& s : *all) v.push_back(&s);
  return v;
}

int World::villageNear(int town, const Vec2& p) const {
  int best = -1;
  float bd = dist(p, settlements[(size_t)town].center) - settlements[(size_t)town].radius;
  for (auto& v : villages)
    if (v.town == town)
      if (const float d = dist(p, v.center) - v.radius; d < bd) bd = d, best = v.id;
  return best;
}

int World::villageAt(float wx, float wy) const {
  for (auto& v : villages)
    if (dist({wx, wy}, v.center) < v.radius * 1.35f) return v.id;
  return -1;
}

// Down the streets of one place.
static bool alongStreets(const Settlement& s, int from, int to, std::vector<Vec2>& out) {
  const int n = (int)s.streets.size();
  if (n == 0 || s.hop.size() != (size_t)n * (size_t)n) return false;
  from = std::clamp(from, 0, n - 1), to = std::clamp(to, 0, n - 1);
  const size_t had = out.size();
  for (int c = from;; c = s.hop[(size_t)c * (size_t)n + (size_t)to]) {
    if (c == 0xFFFF) return out.resize(had), false;
    out.push_back(s.streets[(size_t)c].p);
    if (c == to) return true;
  }
}

bool World::way(int town, int fromVillage, int fromNode, int toVillage, int toNode, std::vector<Vec2>& out) const {
  if (fromVillage == toVillage) return alongStreets(place(town, fromVillage), fromNode, toNode, out);
  if (fromVillage >= 0) {
    const Settlement& v = villages[(size_t)fromVillage];
    alongStreets(v, fromNode, v.outNode, out);
    out.insert(out.end(), v.way.begin(), v.way.end());
    fromNode = v.townNode;
  }
  if (toVillage < 0) return alongStreets(settlements[(size_t)town], fromNode, toNode, out);
  const Settlement& v = villages[(size_t)toVillage];
  alongStreets(settlements[(size_t)town], fromNode, v.townNode, out);
  out.insert(out.end(), v.way.rbegin(), v.way.rend());
  return alongStreets(v, v.outNode, toNode, out);
}

Settlement* World::settlementNear(float wx, float wy, float margin) const {
  const Settlement* best = nullptr;
  float bd = 1e30f;
  for (auto& s : settlements) {
    float d = dist({wx, wy}, s.center);
    if (d <= s.radius * 1.35f + margin && d < bd) {
      bd = d;
      best = &s;
    }
  }
  if (!best)
    for (auto& v : villages)
      if (const float d = dist({wx, wy}, v.center); d <= v.radius * 1.35f + margin && d < bd) bd = d, best = &settlements[(size_t)v.town];
  return const_cast<Settlement*>(best);
}

float World::distToSettlement(int s, float wx, float wy) const { return dist({wx, wy}, settlements[(size_t)s].center); }

float World::nearestRoadPoint(const Vec2& p, Vec2* out, int* edgeIdx) const {
  float best = 1e30f;
  for (size_t e = 0; e < roads.size(); ++e) {
    auto& pts = roads[e].pts;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
      Vec2 a = pts[i], b = pts[i + 1];
      float abx = b.x - a.x, aby = b.y - a.y;
      float len2 = abx * abx + aby * aby;
      float t = len2 > 1e-6f ? std::clamp(((p.x - a.x) * abx + (p.y - a.y) * aby) / len2, 0.f, 1.f) : 0.f;
      Vec2 q{a.x + abx * t, a.y + aby * t};
      float d2 = dist2(p, q);
      if (d2 < best) {
        best = d2;
        if (out) *out = q;
        if (edgeIdx) *edgeIdx = (int)e;
      }
    }
  }
  return best;
}

// ---------------------------------------------------------------- map painting

namespace {
inline uint8_t clamp255(float v) { return (uint8_t)std::clamp((int)std::lround(v), 0, 255); }
struct Col {
  float r, g, b;
};
inline Col mix(Col a, Col b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline Col shade(Col c, float f) { return {c.r * f, c.g * f, c.b * f}; }
}  // namespace

void paintMap(const World& w, std::vector<uint8_t>& rgb, bool ground) {
  const int S = w.S;
  rgb.assign((size_t)S * S * 3, 0);
  const uint32_t seed = w.params.seed;

  // Roof colours per settlement building kind.
  for (int y = 0; y < S; ++y) {
    for (int x = 0; x < S; ++x) {
      size_t i = (size_t)y * S + x;
      uint8_t b = w.biome[i];
      float n1 = hashFloat(x, y, seed * 7 + 1);
      float n2 = hashFloat(x / 3, y / 3, seed * 7 + 2);
      float h = w.height[i];
      Col c{90, 140, 70};
      switch (b) {
        case B_Sea: {
          float depth = std::clamp(-h / 28.f, 0.f, 1.f);
          Col shallow{64, 164, 186}, deep{18, 58, 108};
          c = mix(shallow, deep, depth);
          c = shade(c, 0.94f + 0.12f * n1);
        } break;
        case B_Beach: c = shade({214, 196, 140}, 0.92f + 0.16f * n1); break;
        case B_Grass: {
          Col g1{104, 150, 74}, g2{128, 168, 86};
          c = mix(g1, g2, std::clamp(n2 * 0.8f + 0.3f * n1, 0.f, 1.f));
          c = shade(c, 0.9f + 0.2f * n1);
        } break;
        case B_Forest: {
          float canopy = hashFloat(x / 2, y / 2, seed * 3 + 9);
          Col f1{38, 84, 46}, f2{62, 112, 58};
          c = mix(f1, f2, canopy * 0.7f + 0.3f * n1);
          c = shade(c, 0.86f + 0.28f * n1);
        } break;
        case B_Farm: {
          uint8_t crop = w.farmCrop[i];
          Col a{198, 168, 78}, bb{164, 130, 52};
          if (crop == 1) {
            a = {112, 156, 70};
            bb = {84, 128, 56};
          } else if (crop == 2) {
            a = {140, 170, 92};
            bb = {116, 146, 78};
          }
          int stripe = (int)((x * 3 + y * 2 + (w.owner[i] * 5)) % 4);
          c = (stripe < 2) ? a : bb;
          c = shade(c, 0.92f + 0.16f * n1);
        } break;
        case B_Road: c = shade({164, 136, 96}, 0.9f + 0.2f * n1); break;
        case B_River: {
          Col r1{62, 150, 196}, r2{40, 110, 164};
          c = mix(r1, r2, std::clamp(n1 * 0.6f + 0.2f, 0.f, 1.f));
        } break;
        case B_Town: {
          Col t1{146, 132, 116}, t2{124, 112, 100};
          c = mix(t1, t2, n1 > 0.5f ? 0.8f : 0.2f);
          if (ground) c = mix({118, 142, 82}, {142, 128, 98}, 0.25f + 0.5f * n2);  // yards: grass and trodden earth
          if (ground && w.villageAt(w.cellCenter(x, y).x, w.cellCenter(x, y).y) >= 0) c = mix(c, {112, 146, 78}, 0.65f);
          c = shade(c, 0.9f + 0.2f * n2);
        } break;
        case B_Rock: c = shade({132, 128, 122}, 0.88f + 0.22f * n1); break;
        case B_Mountain: {
          Col m1{150, 146, 140}, m2{206, 208, 212};
          float t = std::clamp((h - 430.f) / 90.f, 0.f, 1.f);
          c = mix(m1, m2, t);
          c = shade(c, 0.88f + 0.22f * n1);
        } break;
        default: break;
      }
      if (b == B_River && n1 > 0.86f) c = shade(c, 1.2f);
      rgb[i * 3 + 0] = clamp255(c.r);
      rgb[i * 3 + 1] = clamp255(c.g);
      rgb[i * 3 + 2] = clamp255(c.b);
    }
  }

  // Bridges
  for (int y = 0; y < S; ++y)
    for (int x = 0; x < S; ++x) {
      size_t i = (size_t)y * S + x;
      if (w.bridgeFlag[i]) {
        rgb[i * 3 + 0] = 168;
        rgb[i * 3 + 1] = 128;
        rgb[i * 3 + 2] = 84;
      }
    }

  if (ground) return;

  // Plaza discs + building roofs
  auto put = [&](int x, int y, Col c) {
    if (x < 0 || y < 0 || x >= S || y >= S) return;
    size_t i = ((size_t)y * S + x) * 3;
    rgb[i] = clamp255(c.r);
    rgb[i + 1] = clamp255(c.g);
    rgb[i + 2] = clamp255(c.b);
  };
  for (const Settlement* at : w.places()) {
    const Settlement& s = *at;
    float plazaR = s.radius * 0.24f;
    for (int y = std::max(0, w.toCell(s.plaza.y - plazaR)); y <= std::min(S - 1, w.toCell(s.plaza.y + plazaR)); ++y)
      for (int x = std::max(0, w.toCell(s.plaza.x - plazaR)); x <= std::min(S - 1, w.toCell(s.plaza.x + plazaR)); ++x) {
        Vec2 p = w.cellCenter(x, y);
        if (dist(p, s.plaza) <= plazaR) put(x, y, {172, 160, 140});
        else if (dist(p, s.plaza) <= plazaR + w.cell) put(x, y, {150, 138, 120});
      }
  }
  for (auto& bd : w.buildings) {
    Col roof{122, 72, 56};
    if (bd.kind == BK_guildhall) roof = {118, 86, 150};
    else if (bd.kind == BK_public) roof = {150, 130, 90};
    else if (bd.kind == BK_home) roof = {128, 86, 66};
    else if (bd.kind == BK_stall) roof = {186, 120, 70};
    else if (bd.kind == BK_farmhouse) roof = {140, 104, 74};
    int x0 = w.toCell(bd.x), y0 = w.toCell(bd.y);
    int rx = std::max(1, (int)std::lround(bd.w * 0.5f / w.cell));
    int ry = std::max(1, (int)std::lround(bd.d * 0.5f / w.cell));
    for (int y = y0 - ry; y <= y0 + ry; ++y)
      for (int x = x0 - rx; x <= x0 + rx; ++x) put(x, y, roof);
  }
}

void downscaleRgb(const std::vector<uint8_t>& src, int sw, int sh, std::vector<uint8_t>& dst, int dw, int dh) {
  dst.assign((size_t)dw * dh * 3, 0);
  if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
  for (int y = 0; y < dh; ++y) {
    int sy = (int)((int64_t)y * sh / dh);
    for (int x = 0; x < dw; ++x) {
      int sx = (int)((int64_t)x * sw / dw);
      size_t si = ((size_t)sy * sw + sx) * 3, di = ((size_t)y * dw + x) * 3;
      dst[di] = src[si];
      dst[di + 1] = src[si + 1];
      dst[di + 2] = src[si + 2];
    }
  }
}

bool writePpm(const std::string& path, const std::vector<uint8_t>& rgb, int w, int h) {
  std::ofstream f(path, std::ios::binary);
  if (!f) return false;
  f << "P6\n" << w << " " << h << "\n255\n";
  f.write((const char*)rgb.data(), (std::streamsize)rgb.size());
  return (bool)f;
}

std::string WorldStats::summary() const {
  return util::fmt(
      "population=%d  buildings=%d  towns=%d  villages=%d  cityPop=%d  portTown=%d\n"
      "land=%.1f km2  forest=%.1f%%  farm=%.1f%%  roads=%.1f km  rivers=%d cells\n"
      "initial food=%.0f food-units (%.0f days)  generated in %.0f ms",
      population, buildings, towns, villages, cityPop, portTown, landKm2, forestPct, farmPct, roadKm, (int)riverCells, initialFoodUnits,
      (double)foodDays, genMs);
}
