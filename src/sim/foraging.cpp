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
constexpr float kThin = 0.3f;        // of a place, below which it takes longer to find anything
constexpr float kMoveOn = 0.1f;      // and below which one goes elsewhere
uint64_t patchKey(const Sim& sim, Vec2 at, int res) {
  const World& w = sim.world;
  return (uint64_t)(uint32_t)(w.toCell(at.y) * w.S + w.toCell(at.x)) << 16 | (uint64_t)(uint32_t)res;
}
}  // namespace

float Foraging::left(const Sim& sim, const Agent& a, int res) const { return left(sim, a.pitch, res); }

float Foraging::left(const Sim& sim, Vec2 at, int res) const {
  const ResourceDef& rd = sim.econ.def(res);
  if (rd.patch <= 0) return 1.f;
  const auto it = taken_.find(patchKey(sim, at, res));
  return it == taken_.end() ? 1.f : std::clamp((1.f - it->second / rd.patch) / kThin, 0.f, 1.f);
}

void Foraging::take(const Sim& sim, Vec2 at, int res, float qty) {
  if (const float most = sim.econ.def(res).patch; most > 0 && qty > 0) {
    float& t = taken_[patchKey(sim, at, res)];
    t = std::min(most, t + qty);
  }
}

int Foraging::plantOf(const Sim& sim, const Agent& a) const {
  const Task* t = sim.taskOf(a);
  if (!t || a.workB >= 0) return -1;
  for (auto* list : {&t->outputs, &t->laysUp})
    for (auto& i : *list)
      if (sim.econ.def(i.res).patch > 0) return i.res;
  return -1;
}

void Foraging::book(const Sim& sim, Agent& a) {
  if (a.gathered <= 0) return;
  if (const int res = plantOf(sim, a); res >= 0) {
    take(sim, a.pitch, res, a.gathered);
    if (left(sim, a.pitch, res) * kThin < kMoveOn && !a.moveOn) a.moveOn = true, ++bare;
  }
  a.gathered = 0;
}

void Foraging::night(const Sim& sim) {
  for (auto it = taken_.begin(); it != taken_.end();) {
    const ResourceDef& rd = sim.econ.def((int)(it->first & 0xFFFF));
    it->second -= rd.patch / std::max(1.f, rd.regrows);
    it = it->second <= 0.f ? taken_.erase(it) : std::next(it);
  }
}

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
      if (d >= best || left(sim, p, res) < 0.5f || sim.world.blocked(p.x, p.y, 0.5f) || sim.world.isWaterCell(sim.world.toCell(p.x), sim.world.toCell(p.y))) continue;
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
  const float found = kBasket * left(sim, a.errandAt, t.res);
  take(sim, a.errandAt, t.res, found / std::max(0.05f, sim.econ.def(t.res).foodValue()));
  a.larder = std::min(sim.econ.larderCap, a.larder + found);
  fed += found;
  sim.dayFoodProd_ += found;
}

void Foraging::minute(Sim& sim) {
  const int32_t m = sim.minute();
  if (m % 20 == 0)
    for (Agent& a : sim.agents) book(sim, a);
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
