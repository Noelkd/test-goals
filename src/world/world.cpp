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

float World::heightAt(float wx, float wy) const {
  float gx = wx / cell - 0.5f, gy = wy / cell - 0.5f;
  int x0 = (int)std::floor(gx), y0 = (int)std::floor(gy);
  float fx = gx - x0, fy = gy - y0;
  float h00 = hClamp(x0, y0), h10 = hClamp(x0 + 1, y0), h01 = hClamp(x0, y0 + 1), h11 = hClamp(x0 + 1, y0 + 1);
  return (h00 * (1 - fx) + h10 * fx) * (1 - fy) + (h01 * (1 - fx) + h11 * fx) * fy;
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

const Building* World::findPublic(int settlement, const std::string& structureId) const {
  for (auto& b : buildings)
    if (b.settlement == settlement && b.kind != BK_home && b.structureId == structureId) return &b;
  return nullptr;
}

const Building* World::findGuildHall(int settlement, int job) const {
  if (settlement < 0 || settlement >= (int)settlements.size()) return nullptr;
  const Settlement& s = settlements[(size_t)settlement];
  if (job < 0 || job >= (int)s.guildHall.size()) return nullptr;
  int bi = s.guildHall[(size_t)job];
  return bi >= 0 ? &buildings[(size_t)bi] : nullptr;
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

void paintMap(const World& w, std::vector<uint8_t>& rgb) {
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
          c = shade(c, 0.9f + 0.2f * n2);
        } break;
        case B_Rock: c = shade({132, 128, 122}, 0.88f + 0.22f * n1); break;
        case B_Mountain: {
          Col m1{150, 146, 140}, m2{206, 208, 212};
          float t = std::clamp((h - 95.f) / 60.f, 0.f, 1.f);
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

  // Plaza discs + building roofs
  auto put = [&](int x, int y, Col c) {
    if (x < 0 || y < 0 || x >= S || y >= S) return;
    size_t i = ((size_t)y * S + x) * 3;
    rgb[i] = clamp255(c.r);
    rgb[i + 1] = clamp255(c.g);
    rgb[i + 2] = clamp255(c.b);
  };
  for (auto& s : w.settlements) {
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
      "population=%d  buildings=%d  towns=%d  cityPop=%d  portTown=%d\n"
      "land=%.1f km2  forest=%.1f%%  farm=%.1f%%  roads=%.1f km  rivers=%d cells\n"
      "initial food=%.0f food-units (%.0f days)  generated in %.0f ms",
      population, buildings, towns, cityPop, portTown, landKm2, forestPct, farmPct, roadKm, (int)riverCells, initialFoodUnits,
      (double)foodDays, genMs);
}
