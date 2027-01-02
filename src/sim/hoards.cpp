#include "sim/hoards.h"

#include <algorithm>
#include <numeric>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kNothing = 0.01f;  // less than this is nothing
}

void Hoards::found(Sim& sim) {
  hoards.clear(), barrows_.clear(), tally = {};
  const int seed = (int)sim.world.params.seed, towns = (int)sim.world.settlements.size();
  auto add = [&](Kind kind, int town, int place, float holds) {
    Hoard h;
    h.kind = kind, h.town = town, h.place = place, h.had = h.left = holds;
    hoards.push_back(h);
  };
  for (int t = 0; t < towns; ++t) {
    barrows_.push_back(hoards.size());
    for (int p = 0; p < (int)sim.wilds_[(size_t)t].size(); ++p) {
      const bool any = hashFloat(t * 4096 + p, seed, 9961) < rules.barrows;
      add(Barrow, t, p, any ? rules.leastB + (rules.mostB - rules.leastB) * hashFloat(t * 4096 + p, seed, 9962) : 0.f);
    }
  }
  rocks_ = hoards.size();
  for (int c = 0; c < (int)sim.world.climbs.size(); ++c) add(Rock, -1, c, rules.leastR + (rules.mostR - rules.leastR) * hashFloat(c, seed, 9963));
  yards_ = hoards.size();
  for (int t = 0; t < towns; ++t) add(Churchyard, t, 0, rules.graves * (float)sim.world.settlements[(size_t)t].population);
  open_.assign((size_t)towns, 1);
  look(sim, false);
}

// Is there anything left round each town, or behind a rock that its adventurers can walk to?
void Hoards::look(Sim& sim, bool tell) {
  for (size_t t = 0; t < open_.size(); ++t) {
    const Settlement& s = sim.world.settlements[t];
    bool any = false;
    for (size_t i = barrows_[t]; i < (t + 1 < barrows_.size() ? barrows_[t + 1] : rocks_) && !any; ++i) any = hoards[i].left > 0;
    for (size_t c = 0; rocks_ + c < yards_ && !any; ++c) any = hoards[rocks_ + c].left > 0 && dist(sim.world.climbs[c].camp, s.center) < sim.expeditions.rules.furthest;
    if (open_[t] && !any && tell) {
      const std::string text = "There is no treasure left to be found round " + s.name + ".";
      sim.logEvent(1, text);
      sim.tidings.push_back(text);
      if (sim.tidings.size() > 24) sim.tidings.erase(sim.tidings.begin());
    }
    open_[t] = any;
  }
}

void Hoards::plan(Sim& sim) {
  std::vector<int> hands(hoards.size(), 0);
  for (Agent& a : sim.agents) {
    a.hoard = -1;
    if (!a.alive || a.workB >= 0 || sim.jobs.occ(a.occ).unearths < 0) continue;
    if (a.workAt == AT_churchyard) a.hoard = (int32_t)(yards_ + a.settlement);
    else if (const int p = a.workAt == AT_wilds ? Sim::placeOfSpot(a) : -1; p >= 0 && p < (int)sim.wilds_[a.settlement].size()) a.hoard = (int32_t)barrows_[a.settlement] + p;
    if (a.hoard >= 0) ++hands[(size_t)a.hoard];
  }
  for (size_t i = 0; i < hoards.size(); ++i) hoards[i].each = hoards[i].left / (float)std::max(1, hands[i]);
}

void Hoards::night(Sim& sim) {
  for (Agent& a : sim.agents) {
    if (a.hoard >= 0 && a.unearthed > 0) {
      Hoard& h = hoards[(size_t)a.hoard];
      const bool was = h.left > 0;
      tally.found += a.unearthed;
      h.left -= a.unearthed;
      if (h.left < kNothing) h.left = 0;
      tally.emptied += was && h.left <= 0 && h.kind == Barrow;
    }
    a.unearthed = 0;
  }
  look(sim, true);
}

void Hoards::bury(Sim& sim, Agent& a) {
  const int k = sim.econ.wantIndex(sim.econ.trinkets);
  if (k < 0 || !sim.owns(a, k) || hashFloat((int)a.person, sim.day(), 9964) >= rules.buried) return;
  hoards[yards_ + a.settlement].left += 1.f;
  tally.buried += 1;
  a.wear[(size_t)k] = 0;  // and nobody inherits it
}

float Hoards::share(const Agent& a) const { return a.hoard >= 0 && (a.workAt == AT_wilds || a.workAt == AT_churchyard) ? std::max(0.f, hoards[(size_t)a.hoard].each - a.unearthed) : 0.f; }

float Hoards::atRock(int climb) const { return hoards[rocks_ + (size_t)climb].left; }

float Hoards::takeRock(int climb, float most) {
  Hoard& h = hoards[rocks_ + (size_t)climb];
  const float q = std::min(most, h.left);
  if (q <= 0) return 0;
  h.left -= q, tally.found += q;
  if (h.left < kNothing) h.left = 0, ++tally.emptied;
  return q;
}

float Hoards::atBarrow(int town, int place) const {
  const size_t i = barrows_[(size_t)town] + (size_t)place;
  return i < ((size_t)town + 1 < barrows_.size() ? barrows_[(size_t)town + 1] : rocks_) ? hoards[i].left : 0.f;
}

bool Hoards::anyFor(const Sim& sim, int town, int occ) const {
  return sim.jobs.occ(occ).at == AT_churchyard ? hoards[yards_ + (size_t)town].left >= 1.f : wilds(town);
}

double Hoards::left() const {
  return std::accumulate(hoards.begin(), hoards.end(), 0.0, [](double s, const Hoard& h) { return s + h.left; });
}
