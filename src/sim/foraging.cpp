#include "sim/foraging.h"

#include <algorithm>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
// GUESS: who goes, for how long, and what they come back with.
constexpr float kPoor = 2.f;         // coins, below which somebody goes
constexpr float kBare = 1.f;         // food units left in the larder, about a day's
constexpr float kBasket = 1.f;       // food units that a trip brings home
constexpr int kPicking = 90;         // minutes on the spot
constexpr int kLongest = 300;        // minutes, with the way there
constexpr int kFirst = 7, kLast = 18;  // o'clock: when they set off
}  // namespace

std::string Sim::plantPicked(const Agent& a, int res) const {
  const ResourceDef& rd = econ.def(res);
  std::vector<const WildPlant*> now;
  for (auto& p : rd.plants)
    if (p.months >> month() & 1) now.push_back(&p);
  if (now.empty()) return util::lower(rd.name);
  return now[hash64((uint64_t)a.id * 7919u + (uint64_t)(day() / 2)) % now.size()]->name;
}

const Foraging::Trip* Foraging::of(const Agent& a) const {
  if (a.fetching)
    for (auto& t : trips)
      if (t.who == (int)a.id) return &t;
  return nullptr;
}

std::string Foraging::text(const Sim& sim, const Agent& a) const {
  const Trip* t = of(a);
  if (!t) return {};
  return (t->until ? "gathering " : "off to gather ") + sim.plantPicked(a, t->res) + " for the pot";
}

void Foraging::sendOut(Sim& sim) {
  const int h = sim.hour(), day = sim.day();
  const int32_t m = sim.minute();
  // what there is to eat in the wild this month, and in which town one can get to it
  const size_t towns = sim.world.settlements.size();
  std::vector<std::vector<std::pair<int, const std::vector<Vec2>*>>> found(towns);
  for (int r = 0; r < sim.econ.count(); ++r) {
    const ResourceDef& rd = sim.econ.def(r);
    if (rd.plants.empty() || rd.foodValue() <= 0 || !rd.inSeason(sim.month())) continue;
    for (size_t t = 0; t < towns; ++t) {
      const bool shore = rd.grows == "water";
      const std::vector<Vec2>& at = shore ? sim.shore_[t] : (rd.grows == "forest" ? sim.woods_[t] : sim.wilds_[t]);
      if (!at.empty() && (!shore || sim.fishery.bySea((int)t))) found[t].push_back({r, &at});
    }
  }
  for (Agent& a : sim.agents) {
    if (!a.alive || a.coin >= kPoor || a.larder >= kBare || found[a.settlement].empty()) continue;
    if (a.fetching || a.moving || a.inCombat || a.spell || a.aboard || a.patrolDuty || a.onStage || a.seated || a.travelPhase != 0 || a.busyUntil > m || a.calledOn > m) continue;
    if (a.activity == ACT_sleep || a.health < 40.f || a.fatigue > 80.f || a.hunger > 90.f || sim.feuds.prisoner(a) || sim.jobs.at(a.job).closed) continue;
    if (sim.onDuty(a, h) && !a.shortOf) continue;                    // work comes first, if there is any
    if (hashFloat((int)a.id, day, 9311) > 0.7f || a.foraged == day) continue;  // not everybody every day
    const auto& [res, places] = found[a.settlement][hash64((uint64_t)a.id * 31u + (uint64_t)day) % found[a.settlement].size()];
    // of a few places the nearest
    bool any = false;
    float best = 1e30f;
    for (int k = 0; k < 5; ++k) {
      const Vec2 mid = (*places)[hash64((uint64_t)a.id * 97u + (uint64_t)(day * 8 + k)) % places->size()];
      const Vec2 p{mid.x + (hashFloat((int)a.id, day + k, 9312) - 0.5f) * 14.f, mid.y + (hashFloat((int)a.id, day + k, 9313) - 0.5f) * 14.f};
      const float d = dist2(p, {a.x, a.y});
      if (d >= best || sim.world.blocked(p.x, p.y, 0.5f) || sim.world.isWaterCell(sim.world.toCell(p.x), sim.world.toCell(p.y))) continue;
      best = d, a.errandAt = p, any = true;
    }
    if (!any) continue;
    a.foraged = day;
    if (!sim.startMove(a, LOC_errand, -1)) continue;
    a.fetching = true;
    trips.push_back({(int)a.id, a.person, res, m, 0});
    ++outings;
  }
}

void Foraging::finish(Sim& sim, const Trip& t, bool full) {
  Agent& a = sim.agents[(size_t)t.who];
  if (a.person != t.was) return;
  if (a.moving && a.moveTo == LOC_errand) a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_none, a.activity = ACT_idle;
  if (a.loc == LOC_errand) a.loc = LOC_none, a.activity = ACT_idle;
  a.fetching = false;
  if (!full || !a.alive) return;
  a.larder = std::min(sim.econ.larderCap, a.larder + kBasket);
  fed += kBasket;
  sim.dayFoodProd_ += kBasket;
}

void Foraging::minute(Sim& sim) {
  const int32_t m = sim.minute();
  if (m % 30 == 0 && sim.hour() >= kFirst && sim.hour() <= kLast) sendOut(sim);
  for (size_t i = 0; i < trips.size();) {
    Trip& t = trips[i];
    Agent& a = sim.agents[(size_t)t.who];
    const bool lost = !a.alive || a.person != t.was || m < t.began || m - t.began > kLongest || a.inCombat || a.spell;  // or the clock was set
    if (!lost && !a.moving) {
      if (a.loc != LOC_errand) sim.startMove(a, LOC_errand, -1);  // held up on the way
      else if (!t.until) t.until = m + kPicking;
      if (!a.moving) a.activity = ACT_work;
    }
    if (!lost && (!t.until || m < t.until)) {
      ++i;
      continue;
    }
    finish(sim, t, !lost);
    trips.erase(trips.begin() + (std::ptrdiff_t)i);
  }
}

void Foraging::settle(Sim& sim) {
  for (auto& t : trips) finish(sim, t, t.until != 0);
  trips.clear();
}
