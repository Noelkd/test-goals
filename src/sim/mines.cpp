#include "sim/mines.h"

#include <algorithm>

#include "sim/sim.h"

namespace {
// The structure behind a kind of workplace, if it is one that runs out.
const StructureDef* pitDef(const Sim& sim, int site) {
  const Site& s = sim.jobs.sites[(size_t)site];
  if (s.guild < 0) return nullptr;
  const StructureDef& d = sim.jobs.at(s.guild).structures[(size_t)s.structure];
  return d.lasts > 0 ? &d : nullptr;
}
}  // namespace

void Mines::found(Sim& sim) {
  pits.clear(), tally = {};
  survey(sim, true);
}

void Mines::survey(Sim& sim, bool worked) {
  for (int k = 0; k < (int)sim.jobs.sites.size(); ++k) {
    const StructureDef* d = pitDef(sim, k);
    if (!d) continue;
    for (const Building& b : sim.world.buildings) {
      if (b.structureId != d->id || std::any_of(pits.begin(), pits.end(), [&](const Pit& p) { return p.building == b.id; })) continue;
      const int seed = (int)sim.world.params.seed;
      Pit p;
      p.building = b.id, p.town = b.settlement, p.site = k;
      p.had = p.left = d->lasts * (0.6f + 0.8f * hashFloat(b.id, seed, 9951));
      if (worked) p.left *= 0.35f + 0.65f * hashFloat(b.id, seed, 9952);
      else ++tally.opened;
      pits.push_back(p);
    }
  }
}

const Mines::Pit* Mines::of(const Sim& sim, const Agent& a) const {
  const Occupation& oc = sim.jobs.occ(a.occ);
  if (!oc.digs) return nullptr;
  const Pit* best = nullptr;
  for (const Pit& p : pits) {
    if (p.town != (int)a.settlement || p.site != oc.sites[0] || p.left <= 0) continue;
    if (p.building == a.workB) return &p;
    if (!best || p.left > best->left) best = &p;
  }
  return best;
}

float Mines::gradeOf(const Pit& p) const {
  if (p.left <= 0) return 0;
  return rules.dregs + (1.f - rules.dregs) * std::min(1.f, p.left / (p.had * rules.thin));
}

float Mines::grade(const Sim& sim, const Agent& a) const {
  const Pit* p = of(sim, a);
  return p ? gradeOf(*p) : 0.f;
}

bool Mines::anyFor(int town, int site) const {
  return std::any_of(pits.begin(), pits.end(), [&](const Pit& p) { return p.town == town && p.site == site && p.left > 0; });
}

std::string Mines::text(int building) const {
  for (const Pit& p : pits)
    if (p.building == building) return p.left > p.had * 0.6f ? "Plenty left to dig" : p.left > p.had * rules.thin ? "A good part of it is dug out" : "Nearly worked out";
  return {};
}

void Mines::night(Sim& sim) {
  survey(sim, false);
  const size_t K = sim.jobs.sites.size(), S = sim.world.settlements.size();
  std::vector<int> hands(S * K, 0);
  for (const Agent& a : sim.agents) {
    const Occupation& oc = sim.jobs.occ(a.occ);
    if (!a.alive || !oc.digs) continue;
    ++hands[a.settlement * K + (size_t)oc.sites[0]];
    if (a.offered <= 0) continue;
    if (const Pit* p = of(sim, a)) {
      Pit& dug = pits[(size_t)(p - pits.data())];
      const float days = std::min(a.offered, dug.left);
      dug.left -= days, tally.dug += days;
      if (dug.left < 1.f) dug.left = 0;
    }
  }
  bool closed = false;
  for (const Pit& p : pits) {
    if (p.left > 0) continue;
    Building& b = sim.world.buildings[(size_t)p.building];
    Settlement& s = sim.world.settlements[(size_t)p.town];
    const std::string what = util::lower(b.name), text = "The " + what + " of " + s.name + " is worked out.";
    sim.logEvent(1, text);
    sim.tidings.push_back(text);
    if (sim.tidings.size() > 24) sim.tidings.erase(sim.tidings.begin());
    b.structureId = "old_" + b.structureId, b.name = "Old " + b.name;  // it still looks like one, but is no place of work any more
    --s.structureCount[(size_t)b.job];
    ++tally.spent, closed = true;
  }
  pits.erase(std::remove_if(pits.begin(), pits.end(), [](const Pit& p) { return p.left <= 0; }), pits.end());
  if (closed) sim.buildingsChanged();
  for (size_t t = 0; t < S; ++t)
    for (size_t k = 0; k < K; ++k) {
      const int n = hands[t * K + k];
      if (n == 0) continue;
      float left = 0;
      for (const Pit& p : pits)
        if (p.town == (int)t && p.site == (int)k) left += p.left;
      if (left < rules.notice * (float)n) sim.planning.townAsks(sim, (int)t, sim.jobs.sites[k].guild, sim.jobs.sites[k].id);
    }
}
