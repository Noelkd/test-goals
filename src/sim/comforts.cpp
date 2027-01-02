#include "sim/comforts.h"

#include <algorithm>

#include "sim/sim.h"

bool Comforts::has(const Agent& a, int k) { return k >= 0 && (size_t)k < a.wear.size() && a.wear[(size_t)k] != Agent::kNoUse && a.wear[(size_t)k] > 0; }

void Comforts::look(Sim& sim) {  // the list of wares may have been loaded anew
  auto want = [&](const char* id) { const int r = sim.econ.index(id); return r < 0 ? -1 : sim.econ.wantIndex(r); };
  prayers_ = want("prayers"), laundry_ = want("laundry"), housework_ = want("housework"), shaves_ = want("shaves");
  const std::vector<int>& wants = sim.econ.wants();
  washes_.assign(wants.size(), 0);
  for (size_t k = 0; k < wants.size(); ++k) washes_[k] = sim.econ.def(wants[k]).washes;
}

void Comforts::found(Sim& sim) {
  grief_.clear(), tally = {};
  look(sim);
  calm_.assign(sim.world.settlements.size(), 1.f);
}

float Comforts::wearPace(const Agent& a, size_t want) const {
  if (laundry_ < 0 || want >= washes_.size() || !washes_[want] || (size_t)laundry_ >= a.wear.size() || a.wear[(size_t)laundry_] == Agent::kNoUse) return 1.f;  // they wash at home
  return a.wear[(size_t)laundry_] > 0 ? rules.washed : rules.unwashed;
}

// The closest family of those who died since yesterday.
void Comforts::bereave(Sim& sim) {
  const int32_t day = sim.day();
  for (const FamilyNews& n : sim.families.news()) {
    if (n.kind != FamilyNews::Death) continue;
    const Person& dead = sim.families.person(n.who);
    std::vector<PersonId> kin = sim.families.childrenOf(n.who);
    for (PersonId id : {sim.families.spouseOf(n.who), dead.mother, dead.father}) kin.push_back(id);
    for (PersonId id : kin) {
      const Person& p = sim.families.person(id);
      if (id == kNoPerson || !p.alive() || p.agent < 0 || sim.agents[(size_t)p.agent].person != id) continue;
      Agent& a = sim.agents[(size_t)p.agent];
      a.belonging = std::max(0.f, a.belonging - rules.loss);
      grief_[id] = day + rules.mourning, ++tally.mourners;
    }
  }
}

float Comforts::covered(const Sim& sim, int town) const {
  int want = 0, got = 0;
  for (const Agent& a : sim.agents)
    if (a.alive && a.settlement == town && prayers_ >= 0 && (size_t)prayers_ < a.wear.size() && a.wear[(size_t)prayers_] != Agent::kNoUse) ++want, got += a.wear[(size_t)prayers_] > 0;
  return want ? (float)got / (float)want : 1.f;
}

void Comforts::night(Sim& sim) {
  look(sim);
  calm_.resize(sim.world.settlements.size(), 1.f);
  for (size_t t = 0; t < calm_.size(); ++t) calm_[t] += rules.settles * (std::min(1.f, covered(sim, (int)t) / rules.enough) - calm_[t]);
  bereave(sim);
  const int32_t day = sim.day();
  for (auto it = grief_.begin(); it != grief_.end();) {
    const Person& p = sim.families.person(it->first);
    if (day >= it->second || !p.alive() || p.agent < 0 || sim.agents[(size_t)p.agent].person != it->first) {
      it = grief_.erase(it);
      continue;
    }
    Agent& a = sim.agents[(size_t)p.agent];
    const bool prayed = prays(a);
    a.belonging = std::max(0.f, a.belonging - (prayed ? rules.consoled : rules.grief));
    if (prayed && ((uint32_t)day + it->first) % 3 == 0) --it->second;
    tally.consoled += prayed;
    ++it;
  }
  tally.washed = tally.unwashed = 0;
  for (Agent& a : sim.agents) {
    if (!a.alive) continue;
    if (prays(a) && a.health < rules.unwell) a.health = std::min(rules.unwell, a.health + rules.mends);
    if (has(a, housework_)) a.fatigue = std::max(0.f, a.fatigue - rules.rested);
    if (has(a, shaves_)) a.belonging = std::min(100.f, a.belonging + rules.shaved);
    if (laundry_ >= 0 && (size_t)laundry_ < a.wear.size() && a.wear[(size_t)laundry_] != Agent::kNoUse) ++(a.wear[(size_t)laundry_] > 0 ? tally.washed : tally.unwashed);
  }
}
