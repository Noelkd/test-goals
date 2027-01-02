#include "sim/arms.h"

#include <algorithm>

#include "sim/sim.h"

namespace {
constexpr uint8_t kNew = 250;

// What they would like: what the post names, or for the first kind of a thing, whichever they like best.
int asks(const Sim& sim, const Agent& a, int res) { return sim.econ.base(res) == res ? sim.kindFor(a, res, 1e30f) : res; }
bool sound(const Agent& a, int want) { return (size_t)want < a.wear.size() && a.wear[(size_t)want] > 0 && a.wear[(size_t)want] != Agent::kNoUse; }
}  // namespace

bool Arms::duty(const Sim& sim, const Agent& a, int want) {
  const auto& worn = sim.jobs.occ(a.occ).wears;
  return std::any_of(worn.begin(), worn.end(), [&](const Occupation::Worn& w) { return w.want == want; });
}

void Arms::found(Sim& sim) {
  racks.assign(sim.world.settlements.size(), {});
  tally = {};
  for (Agent& a : sim.agents)
    for (auto& w : sim.jobs.occ(a.occ).wears) {
      if ((size_t)w.want >= a.wear.size()) continue;
      a.wear[(size_t)w.want] = (uint8_t)(1 + a.rng.next() % kNew);
      sim.giveKind(a, (size_t)w.want, asks(sim, a, w.res));
    }
}

void Arms::handIn(Sim& sim, Agent& a) {
  if (a.settlement >= racks.size()) return;
  for (auto& w : sim.jobs.occ(a.occ).wears) {
    if (sound(a, w.want)) racks[a.settlement].push_back({sim.ownKind(a, (size_t)w.want), a.wear[(size_t)w.want]});
    if ((size_t)w.want < a.wear.size()) a.wear[(size_t)w.want] = Agent::kNoUse;
  }
}

// The best there is, and of two alike the kind they are used to.
bool Arms::issue(Sim& sim, Agent& a, int res, int want) {
  std::vector<Piece>& rack = racks[a.settlement];
  const int like = asks(sim, a, res);
  auto good = [&](const Piece& p) { return sim.econ.sameItem(p.res, res) ? (int)p.wear + (p.res == like ? 60 : 0) : -1; };
  const auto best = std::max_element(rack.begin(), rack.end(), [&](const Piece& x, const Piece& y) { return good(x) < good(y); });
  if (best == rack.end() || good(*best) < 0) return false;
  a.wear[(size_t)want] = best->wear;
  sim.giveKind(a, (size_t)want, best->res);
  rack.erase(best);
  ++tally.issued;
  return true;
}

bool Arms::buy(Sim& sim, Agent& a, int res, int want) {
  Settlement& s = sim.world.settlements[a.settlement];
  const int like = asks(sim, a, res);
  int got = s.marketStock[(size_t)like] >= 1.f ? like : -1;
  if (got < 0)  // the cheapest of the others
    for (int k : sim.econ.kindsOf(res))
      if (s.marketStock[(size_t)k] >= 1.f && (got < 0 || sim.priceOf(s.id, k) < sim.priceOf(s.id, got))) got = k;
  if (got < 0) return false;
  const bool house = sim.jobs.at(a.job).closed && a.settlement < sim.nobility.seats.size();
  double& chest = house ? sim.nobility.seats[a.settlement].coffer : s.treasury;
  const float price = sim.priceOf(s.id, got), own = house ? 0.f : std::clamp(a.coin - rules.keeps, 0.f, price), rest = price - own;
  if (rest > 0.f && chest - rest < (house ? 0.0 : (double)rules.reserve * s.population)) return false;
  a.coin -= own, chest -= rest, s.marketCoin += price;
  s.marketStock[(size_t)got] -= 1.f;
  sim.daySold_ += price, sim.retail_[(size_t)s.id * (size_t)sim.econ.count() + (size_t)got] += 1.f;
  if (got != like) s.demandToday[(size_t)got] += 1.f;
  a.wear[(size_t)want] = kNew;
  sim.giveKind(a, (size_t)want, got);
  ++tally.bought, tally.own += own, tally.town += rest;
  return true;
}

void Arms::night(Sim& sim) {
  if (racks.size() != sim.world.settlements.size()) racks.resize(sim.world.settlements.size());
  tally.without = 0;
  const size_t n = sim.agents.size(), start = n ? (size_t)(hash64((uint64_t)sim.day() * 37u + 11u) % n) : 0;  // nobody is always the first in line
  for (size_t i = 0; i < n; ++i) {
    Agent& a = sim.agents[(start + i) % n];
    if (!a.alive) continue;
    for (auto& w : sim.jobs.occ(a.occ).wears) {
      if ((size_t)w.want >= a.wear.size()) continue;
      uint8_t& wear = a.wear[(size_t)w.want];
      float& asked = sim.world.settlements[a.settlement].demandToday[(size_t)asks(sim, a, w.res)];
      const bool recruit = wear == Agent::kNoUse, had = !recruit && wear > 0;
      if (recruit) wear = 0;
      if (had) {
        const float use = (float)kNew / w.days;
        int less = (int)use;
        less += a.rng.f() < use - (float)less;
        wear = (uint8_t)std::max(0, (int)wear - less);
        if (wear > 0) continue;
        ++tally.wornOut;
        sim.clothes.leave(sim, a, sim.ownKind(a, (size_t)w.want));
      }
      if (issue(sim, a, w.res, w.want)) continue;
      asked += had || recruit ? 1.f : 0.1f;  // and they go on asking
      tally.without += !buy(sim, a, w.res, w.want);
    }
  }
}

bool Arms::dressed(const Sim& sim, const Agent& a) const {
  const auto& worn = sim.jobs.occ(a.occ).wears;
  return std::all_of(worn.begin(), worn.end(), [&](const Occupation::Worn& w) { return sound(a, w.want); });
}

float Arms::protects(const Sim& sim, const Agent& a) const {
  const std::vector<int>& wants = sim.econ.wants();
  for (size_t k = 0; k < wants.size(); ++k)
    if (wants[k] == sim.econ.armour) return !sound(a, (int)k) ? 0.f : sim.ownKind(a, k) == wants[k] ? rules.iron : rules.soft;
  return 0.f;
}

float Arms::worth(const Sim& sim, const Agent& a) const {
  const int tool = sim.jobs.occ(a.occ).tool;
  return 1.f + (protects(sim, a) > 0.f ? rules.mail : 0.f) + (tool >= 0 && tool == sim.econ.bows && a.toolWear < 1.f ? rules.bow : 0.f);
}
