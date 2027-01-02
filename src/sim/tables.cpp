#include "sim/tables.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kCell = 4.f;
constexpr float kReach = 1.0f;     // from the middle of a table to its furthest corner, and a little
constexpr float kPassage = 1.1f;   // free ground before a table

int64_t cellKey(int x, int y) { return ((int64_t)x << 32) ^ (int64_t)(uint32_t)y; }
int cellOf(float v) { return (int)std::floor(v / kCell); }

struct Pitch { float u, v, d; bool back; };
const std::vector<Pitch>& pitches() {
  static const std::vector<Pitch> all = [] {
    std::vector<Pitch> p;
    constexpr float kPeriod = FoldTables::kAisle + FoldTables::kBacks;
    for (int row = -14; row < 14; ++row)
      for (int c = -24; c <= 24; ++c)
        for (const bool back : {false, true}) {
          const float u = ((float)c + (row & 1 ? 0.5f : 0.f)) * FoldTables::kApart, v = (float)row * kPeriod + (back ? 0.5f : -0.5f) * FoldTables::kAisle;
          p.push_back({u, v, std::hypot(u, v), back});
        }
    std::sort(p.begin(), p.end(), [](const Pitch& a, const Pitch& b) { return a.d != b.d ? a.d < b.d : (a.u != b.u ? a.u < b.u : a.v < b.v); });
    return p;
  }();
  return all;
}

// The rows run along the longest side of the square.
float rowsOf(const Settlement& s) {
  float best = 0, yaw = 0;
  for (size_t i = 0; i < s.square.size(); ++i) {
    const Vec2 a = s.square[i], b = s.square[(i + 1) % s.square.size()];
    if (const float d = dist2(a, b); d > best) best = d, yaw = std::atan2(b.y - a.y, b.x - a.x);
  }
  return yaw;
}
}  // namespace

int tables::pitchesWithin(float radius) {
  const std::vector<Pitch>& p = pitches();
  return (int)(std::upper_bound(p.begin(), p.end(), radius, [](float r, const Pitch& x) { return r < x.d; }) - p.begin());
}

Vec2 tables::marketPitch(const Settlement& s, int i, float* yaw) {
  const Pitch& p = pitches()[(size_t)i % pitches().size()];
  const float rot = rowsOf(s), c = std::cos(rot), n = std::sin(rot);
  if (yaw) *yaw = rot + (p.back ? -1.5707963f : 1.5707963f);
  return {s.plaza.x + p.u * c - p.v * n, s.plaza.y + p.u * n + p.v * c};
}

Building FoldTable::frame(const World& w) const {
  Building b;
  b.kind = BK_stall;
  b.settlement = town;
  const std::vector<int>& stalls = w.settlements[(size_t)town].marketStalls;
  b.id = stalls.empty() ? 0 : stalls[0];  // whose light it has
  b.x = at.x, b.y = at.y, b.w = kWide, b.d = kDeep;
  b.rot = yaw;
  return b;
}

void FoldTables::clear() { all_.clear(), of_.clear(), packed_.clear(), cells_.clear(); }

const FoldTable* FoldTables::of(int agent) const {
  return agent >= 0 && agent < (int)of_.size() && of_[(size_t)agent] >= 0 ? &all_[(size_t)of_[(size_t)agent]] : nullptr;
}

void FoldTables::index() {
  cells_.clear();
  std::fill(of_.begin(), of_.end(), -1);
  for (size_t i = 0; i < all_.size(); ++i) {
    of_[(size_t)all_[i].agent] = (int)i;
    cells_[cellKey(cellOf(all_[i].at.x), cellOf(all_[i].at.y))].push_back((int)i);
  }
}

const FoldTable* FoldTables::hit(Vec2 p, float room) const {
  if (cells_.empty()) return nullptr;
  for (int x = cellOf(p.x - kReach - room); x <= cellOf(p.x + kReach + room); ++x)
    for (int y = cellOf(p.y - kReach - room); y <= cellOf(p.y + kReach + room); ++y) {
      const auto it = cells_.find(cellKey(x, y));
      if (it == cells_.end()) continue;
      for (int i : it->second) {
        const FoldTable& t = all_[(size_t)i];
        const float dx = p.x - t.at.x, dy = p.y - t.at.y, c = std::cos(t.yaw), s = std::sin(t.yaw);
        if (std::fabs(dx * c + dy * s) < FoldTable::kDeep * 0.5f + room && std::fabs(dy * c - dx * s) < FoldTable::kWide * 0.5f + room) return &t;
      }
    }
  return nullptr;
}

void FoldTables::near(Vec2 p, float radius, std::vector<const FoldTable*>& out) const {
  out.clear();
  if (cells_.empty()) return;
  for (int x = cellOf(p.x - radius); x <= cellOf(p.x + radius); ++x)
    for (int y = cellOf(p.y - radius); y <= cellOf(p.y + radius); ++y)
      if (const auto it = cells_.find(cellKey(x, y)); it != cells_.end())
        for (int i : it->second)
          if (dist2(all_[(size_t)i].at, p) < radius * radius) out.push_back(&all_[(size_t)i]);
}

bool FoldTables::carries(const Agent& a) const {
  if (a.id >= packed_.size() || of(a.id) || a.room >= 0) return false;
  return packed_[a.id] != 0;
}

int FoldTables::laidOut(const FoldTable& t, int32_t minute) const {
  int n = minute - t.since < kUnfold ? -1 : (minute - t.since - kUnfold) * kLay;
  if (t.packs >= 0) n = std::min(n, std::max(0, (kPack - 2 - (minute - t.packs)) * kLay));
  return n;
}

Vec2 FoldTables::before(const FoldTable& t, uint32_t who) {
  const float c = std::cos(t.yaw), s = std::sin(t.yaw);
  const float u = ((float)(hash64(who * 31u + 7u) % 3u) - 1.f) * 0.55f, v = FoldTable::kDeep * 0.5f + 0.42f + 0.15f * hashFloat((int)who, 3, 9801);
  return {t.at.x + c * v - s * u, t.at.y + s * v + c * u};
}

int FoldTables::toLookAt(const Sim& sim, const Agent& a, Vec2 goal) const {
  if (all_.empty() || hashFloat((int)a.id, sim.day(), 9802) > 0.6f) return -1;
  std::vector<const FoldTable*> there;
  near(goal, 30.f, there);
  if (there.empty()) return -1;
  const FoldTable& t = *there[(size_t)(hash64((uint64_t)a.id * 977u + (uint64_t)sim.day()) % there.size())];
  return t.packs < 0 && t.agent != (int)a.id ? t.agent : -1;
}

// Level ground for the table and for those who come to it, clear of walls, lanterns and the tables of others.
bool FoldTables::room(const Sim& sim, const FoldTable& t) const {
  const World& w = sim.world;
  const float c = std::cos(t.yaw), s = std::sin(t.yaw);
  auto P = [&](float ahead, float aside) { return Vec2{t.at.x + c * ahead - s * aside, t.at.y + s * ahead + c * aside}; };
  for (float u : {-0.5f, 0.f, 0.5f}) {
    for (float v : {-0.5f, 0.5f}) {
      const Vec2 p = P(v * FoldTable::kDeep, u * FoldTable::kWide);
      if (w.blocked(p.x, p.y, 0.15f)) return false;
    }
    const Vec2 p = P(FoldTable::kDeep * 0.5f + kPassage, u * FoldTable::kWide);
    if (w.blocked(p.x, p.y, 0.3f)) return false;
  }
  if (std::fabs(w.surfaceAt(P(0, -0.7f).x, P(0, -0.7f).y) - w.surfaceAt(P(0, 0.7f).x, P(0, 0.7f).y)) > 0.35f) return false;
  for (const StreetLantern& l : w.settlements[(size_t)t.town].lanterns)
    if (dist2(l.pos, t.at) < 1.2f * 1.2f) return false;
  std::vector<const FoldTable*> others;
  near(t.at, 2.2f, others);
  if (!others.empty()) return false;
  return !hit(t.pitch, 0.25f) && !hit(P(FoldTable::kDeep * 0.5f + 0.5f, 0.f), 0.25f);
}

bool FoldTables::putUp(Sim& sim, const Agent& a) {
  FoldTable t;
  t.agent = (int)a.id, t.was = a.person, t.town = a.settlement, t.pitch = a.pitch;
  t.since = t.seen = sim.minute();
  // into the aisle, on the square; in a street, with the back to the nearest wall
  const Settlement& s = sim.world.settlements[(size_t)a.settlement];
  float first = 0;
  const int place = (int)((a.spot >> 8) & 0xFFFFFFFFu) - (int)s.marketStalls.size();
  if ((uint8_t)(a.spot >> 40) == AT_market && place >= 0) tables::marketPitch(s, place, &first);
  else {
    float wall = 1e9f;
    for (int k = 0; k < 8; ++k) {
      const float ang = 0.7853982f * (float)k;
      for (float d = 0.5f; d < 5.f && d < wall; d += 0.5f)
        if (sim.world.blocked(a.pitch.x + std::cos(ang) * d, a.pitch.y + std::sin(ang) * d, 0.1f)) wall = d, first = ang + 3.14159265f;
    }
  }
  for (const float turn : {0.f, 3.14159265f, 1.5707963f, -1.5707963f}) {
    t.yaw = std::remainder(first + turn, 6.2831853f);
    t.at = {a.pitch.x + std::cos(t.yaw) * FoldTable::kFromOwner, a.pitch.y + std::sin(t.yaw) * FoldTable::kFromOwner};
    if (!room(sim, t)) continue;
    all_.push_back(t);
    index();
    return true;
  }
  return false;
}

void FoldTables::minute(Sim& sim) {
  const int32_t m = sim.minute();
  if (of_.size() != sim.agents.size()) clear(), of_.assign(sim.agents.size(), -1), packed_.assign(sim.agents.size(), 0);
  auto sells = [&](const Agent& a) { return a.alive && a.workB < 0 && a.workAt == AT_market && !a.hallDay && a.spell == Agent::Free && sim.jobs.occ(a.occ).table; };
  auto behind = [&](const Agent& a) { return a.loc == LOC_work && !a.moving; };
  auto inTime = [&](const Agent& a, int in) { return sim.inShift(a, ((m + in) / 60) % 24); };
  const size_t stood = all_.size();
  std::erase_if(all_, [&](FoldTable& t) {
    const Agent& a = sim.agents[(size_t)t.agent];
    if (!a.alive || a.person != t.was) return true;
    const bool here = behind(a);
    if (t.since > m) t.since = t.seen = m;  // the clock was put back
    if (here) t.seen = m;
    if (t.packs < 0 && !inTime(a, kPack)) t.packs = m;
    const bool stays = sells(a) && a.settlement == t.town && dist2(a.pitch, t.pitch) < 0.01f && inTime(a, 0) && m - t.seen < kAway;
    if (!stays) packed_[(size_t)t.agent] = 1;
    return !stays;
  });
  if (all_.size() != stood) index();
  static thread_local std::vector<int> someKept;
  auto& some = someKept;
  sim.sift(some, [&](const Agent& a) { return packed_[a.id] || sells(a); });
  for (const int i : some) {
    Agent& a = sim.agents[(size_t)i];
    if (!sells(a)) {
      if (packed_[a.id] && (!a.alive || a.loc == LOC_home || !sim.jobs.occ(a.occ).table)) packed_[a.id] = 0;
      continue;
    }
    if (const FoldTable* t = of((int)a.id)) {
      if (behind(a)) a.yaw = t->yaw;
      continue;
    }
    if (a.moving && a.moveTo == LOC_work) packed_[a.id] = 1;  // on the way to the market with it
    else if (a.loc == LOC_home) packed_[a.id] = 0;
    else if (behind(a) && !a.fetching && inTime(a, 0) && inTime(a, 40) && (m + (int)a.id) % 2 == 0 && putUp(sim, a)) packed_[a.id] = 0;
  }
}
