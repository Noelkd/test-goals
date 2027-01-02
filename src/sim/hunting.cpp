#include "sim/hunting.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"
#include "wild/wildlife.h"

namespace {
using namespace wild;
static_assert(Hunting::kKinds == SP_COUNT);

// GUESS: what a day is worth is about what hunters earned before, when their furs came out of nowhere.
struct Game {
  float days;               // of good work for one of them; 0: nobody hunts it
  float meat, skins, furs;  // from each
  float back;               // the chance, every night, that a family makes up for one it has lost
};
constexpr Game kGame[SP_COUNT] = {
    {2.8f, 8.f, 2.f, 0.f, 0.07f},     // deer
    {0.5f, 0.8f, 0.5f, 0.3f, 0.20f},  // hare
    {0.8f, 0.f, 0.f, 1.f, 0.10f},     // fox
    {0.f, 0.f, 0.f, 0.f, 0.10f},      // boar, wolves and bears are left to people with swords
    {0.f, 0.f, 0.f, 0.f, 0.10f},
    {0.f, 0.f, 0.f, 0.f, 0.05f},
};
constexpr float kWalk = 1500.f;    // metres beyond the last houses that they go for game
constexpr float kNear = 18.f, kFar = 32.f;  // metres they keep from the middle of a family

int64_t keyOf(int x, int y) { return ((int64_t)x << 32) | (uint32_t)y; }

// Which family lives in a square follows from the seed of the world, so the same wood always has the same wolves.
bool familyOf(const World& w, int dx, int dy, Hunting::Den* out) {
  constexpr float kDen = Hunting::kDen;
  Rng r = Rng::fromSeed(hash2(dx, dy, (uint64_t)w.params.seed * 31 + 97), 77);
  for (int tries = 0; tries < 6; ++tries) {
    const Vec2 p{((float)dx + r.f()) * kDen, ((float)dy + r.f()) * kDen};
    const uint8_t bio = w.biomeAt(p.x, p.y);
    if (bio != B_Forest && bio != B_Grass && bio != B_Farm && bio != B_Mountain) continue;
    if (w.heightAt(p.x, p.y) < 1.5f || w.buildingAt(p.x, p.y, 15.f) >= 0) continue;
    //                                            deer  hare  fox   boar  wolf  bear, in hundredths of all dens
    static const int kForest[SP_COUNT] = {26, 8, 10, 13, 9, 6};
    static const int kGrass[SP_COUNT] = {17, 25, 7, 2, 3, 0};
    static const int kFarm[SP_COUNT] = {3, 22, 6, 0, 0, 0};
    static const int kMountain[SP_COUNT] = {12, 0, 0, 0, 9, 14};
    const int* share = bio == B_Forest ? kForest : (bio == B_Grass ? kGrass : (bio == B_Farm ? kFarm : kMountain));
    int roll = r.irange(0, 99), s = 0;
    while (s < SP_COUNT && roll >= share[s]) roll -= share[s++];
    if (s == SP_COUNT) return false;  // an empty square
    const Kind& k = kind((uint8_t)s);
    for (const Settlement* t : w.places())
      if (dist(p, t->center) < t->radius * 1.15f + (k.dangerous ? 260.f : 30.f)) return false;
    if (k.dangerous) {  // they keep away from the roads
      const int cx = w.toCell(p.x), cy = w.toCell(p.y);
      for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x)
          if (w.biomeAtCell(cx + x, cy + y) == B_Road) return false;
    }
    out->x = dx, out->y = dy;
    out->species = (uint8_t)s;
    out->count = r.irange(k.least, k.most);
    out->home = p;
    return true;
  }
  return false;
}
}  // namespace

int Hunting::Den::alive() const { return count - std::popcount(gone); }

void Hunting::found(Sim& sim) {
  clear();
  const int n = (int)std::ceil(sim.world.worldSizeMeters() / kDen);
  Den d;
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x)
      if (familyOf(sim.world, x, y, &d)) dens.push_back(d);
  chart(sim);
  for (Agent& a : sim.agents)  // off to where the animals are
    if (a.alive && sim.jobs.occ(a.occ).hunts && a.workB < 0) giveGround(sim, a, 1u);
}

void Hunting::chart(const Sim& sim) {
  const World& w = sim.world;
  houses_ = w.buildings.size();
  index_.clear();
  reach_.assign(w.settlements.size(), {});
  for (int i = 0; i < (int)dens.size(); ++i) {
    const Den& d = dens[(size_t)i];
    index_[keyOf(d.x, d.y)] = i;
    if (kGame[d.species].days <= 0 || w.slopeAt(w.toCell(d.home.x), w.toCell(d.home.y)) > 0.5f) continue;
    for (const Settlement& s : w.settlements)
      if (dist(s.center, d.home) < s.radius + kWalk) reach_[(size_t)s.id].push_back(i);
  }
}

const Hunting::Den* Hunting::at(int x, int y) const {
  const auto it = index_.find(keyOf(x, y));
  return it == index_.end() ? nullptr : &dens[(size_t)it->second];
}

void Hunting::killed(int x, int y, int member) {
  if (const auto it = index_.find(keyOf(x, y)); it != index_.end()) dens[(size_t)it->second].gone |= 1u << member;
}

bool Hunting::fair(const Den& d, bool poacher) const { return kGame[d.species].days > 0 && d.alive() > (poacher ? 0 : 1); }

float Hunting::plenty(int town) const {
  int is = 0, was = 0;
  for (int i : reach_[(size_t)town]) is += dens[(size_t)i].alive(), was += dens[(size_t)i].count;
  return was ? (float)is / (float)was : 0.f;
}

std::vector<int> Hunting::alive() const {
  std::vector<int> n(kKinds, 0);
  for (const Den& d : dens) n[d.species] += d.alive();
  return n;
}

std::string Hunting::text(const Agent& a) const {
  const auto it = where_.find((int)a.id);
  if (it == where_.end()) return {};
  const uint8_t s = dens[(size_t)it->second].species;
  return s == SP_deer ? "stalking deer" : s == SP_hare ? "after hares" : "waiting for a fox";
}

// The nearest game from where they are, more or less, and not where another one already is.
bool Hunting::giveGround(Sim& sim, Agent& a, uint32_t salt) {
  const World& w = sim.world;
  const auto was = where_.find((int)a.id);
  const int before = was == where_.end() ? -1 : was->second;
  where_.erase((int)a.id);
  if (a.settlement >= reach_.size()) return false;
  const bool poacher = sim.jobs.at(a.job).underworld;
  const Settlement& s = w.settlements[a.settlement];
  const Vec2 from = before >= 0 ? dens[(size_t)before].home : a.homeB >= 0 ? Vec2{w.buildings[(size_t)a.homeB].x, w.buildings[(size_t)a.homeB].y} : s.center;
  std::vector<std::pair<float, int>> near;
  for (int i : reach_[a.settlement]) {
    const Den& d = dens[(size_t)i];
    if (i == before || !fair(d, poacher)) continue;
    near.push_back({(100.f + dist(from, d.home)) * (0.6f + 0.8f * hashFloat((int)a.id, i, salt)), i});
  }
  std::sort(near.begin(), near.end());
  for (const auto& [far, i] : near) {
    if (std::any_of(where_.begin(), where_.end(), [&, i = i](const auto& o) { return o.second == i; })) continue;
    const Vec2 home = dens[(size_t)i].home;
    for (int k = 0; k < 12; ++k) {
      const float turn = 6.2832f * (hashFloat((int)a.id, i, 8311) + (float)k / 12.f), off = kNear + (kFar - kNear) * hashFloat(i, k, 8312);
      const Vec2 p{home.x + std::cos(turn) * off, home.y + std::sin(turn) * off};
      if (w.blocked(p.x, p.y, 0.5f) || w.heightAt(p.x, p.y) < 0.6f || w.isWaterCell(w.toCell(p.x), w.toCell(p.y))) continue;
      a.pitch = p;
      where_[(int)a.id] = i;
      return true;
    }
  }
  return false;
}

void Hunting::minute(Sim& sim) {
  const int meat = sim.econ.index("meat"), furs = sim.econ.index("furs");
  static thread_local std::vector<int> someKept;
  auto& some = someKept;
  sim.sift(some, [](const Agent& a) { return !(a.stalked <= 0.f); });
  for (const int i : some) {
    Agent& a = sim.agents[(size_t)i];
    const float work = a.stalked;  // done this minute, in days
    a.stalked = 0;
    const auto it = where_.find((int)a.id);
    if (!a.alive || it == where_.end() || a.workB >= 0 || !sim.jobs.occ(a.occ).hunts) continue;
    Den& d = dens[(size_t)it->second];
    const bool poacher = sim.jobs.at(a.job).underworld;
    if (!fair(d, poacher)) {  // somebody else was quicker
      a.moveOn = true;
      continue;
    }
    const Game& g = kGame[d.species];
    if (a.rng.f() >= work / g.days) continue;
    int nth = (int)(a.rng.f() * (float)d.alive()) % d.alive(), member = 0;
    while ((d.gone >> member & 1u) || nth-- > 0) ++member;
    d.gone |= 1u << member;
    ++tally.shot[d.species], tally.poached += poacher, tally.meat += g.meat;
    Settlement& town = sim.world.settlements[a.settlement];
    auto take = [&](int res, float q) {
      if (res < 0 || q <= 0) return;
      Sim::stow(a, res, q);
      town.supplyToday[(size_t)res] += q;
      const double food = (double)q * sim.econ.def(res).foodValue();
      town.foodProducedToday += food, sim.dayFoodProd_ += food;
    };
    take(meat, g.meat), take(sim.econ.skins, g.skins), take(furs, g.furs);
  }
}

void Hunting::night(Sim& sim) {
  const int day = sim.day();
  for (Den& d : dens) {
    if (!d.gone || hashFloat(d.x, d.y, 8313u + (uint32_t)day) >= kGame[d.species].back) continue;
    d.gone &= d.gone - 1;
    ++tally.born;
  }
  for (auto it = where_.begin(); it != where_.end();) {  // those who died, or do something else now
    const Agent& a = sim.agents[(size_t)it->first];
    if (a.alive && sim.jobs.occ(a.occ).hunts) ++it;
    else it = where_.erase(it);
  }
  if (sim.world.buildings.size() == houses_) return;
  // nothing lives where somebody has built
  std::vector<int> now(dens.size(), -1);
  std::vector<Den> left;
  for (size_t i = 0; i < dens.size(); ++i)
    if (sim.world.buildingAt(dens[i].home.x, dens[i].home.y, 15.f) < 0) now[i] = (int)left.size(), left.push_back(dens[i]);
  dens = std::move(left);
  for (auto it = where_.begin(); it != where_.end();)
    if ((it->second = now[(size_t)it->second]) < 0) it = where_.erase(it);
    else ++it;
  chart(sim);
}
