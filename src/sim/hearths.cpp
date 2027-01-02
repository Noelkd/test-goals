#include "sim/hearths.h"

#include <algorithm>

#include "sim/sim.h"

namespace {
bool isHome(const Building& b) { return b.kind == BK_home || b.kind == BK_farmhouse; }
}  // namespace

float Hearths::pace(int season) {
  static constexpr float k[4] = {0.9f, 0.6f, 0.9f, 1.6f};  // GUESS. In summer the fire is only there to cook on
  return k[season & 3];
}

void Hearths::found(Sim& sim) {
  winter = rest = {};
  share(sim, true);
  look(sim);
}

// In every home somebody sees to the firewood, also where nobody was born with the habit.
void Hearths::share(Sim& sim, bool stocked) {
  wood_ = sim.econ.index("wood"), coal_ = sim.econ.index("coal");
  const int kw = sim.econ.wantIndex(wood_), kc = sim.econ.wantIndex(coal_);
  if (kw < 0) return;
  const std::vector<Building>& all = sim.world.buildings;
  std::vector<Agent*> first(all.size(), nullptr);
  std::vector<char> seen(all.size(), 0);
  for (Agent& a : sim.agents) {
    if (!a.alive || a.homeB < 0 || a.homeB >= (int)all.size() || !isHome(all[(size_t)a.homeB]) || (size_t)std::max(kw, kc) >= a.wear.size()) continue;
    if (!first[(size_t)a.homeB]) first[(size_t)a.homeB] = &a;
    if (a.wear[(size_t)kw] != Agent::kNoUse || (kc >= 0 && a.wear[(size_t)kc] != Agent::kNoUse)) seen[(size_t)a.homeB] = 1;
  }
  for (size_t b = 0; b < all.size(); ++b) {
    if (!first[b] || seen[b]) continue;
    Agent& a = *first[b];
    a.wear[(size_t)kw] = stocked ? (uint8_t)(1 + hash64(a.id * 53u + sim.world.params.seed) % 250u) : 0;
    if (!stocked) sim.world.settlements[a.settlement].demandToday[(size_t)wood_] += 1.f;
  }
}

void Hearths::look(Sim& sim) {
  wood_ = sim.econ.index("wood"), coal_ = sim.econ.index("coal");  // the list of wares may have been loaded anew
  const int kw = sim.econ.wantIndex(wood_), kc = sim.econ.wantIndex(coal_);
  const std::vector<Building>& all = sim.world.buildings;
  out_.assign(all.size(), 0), draughty_.assign(all.size(), 0);
  if (kw < 0 && kc < 0) return;
  std::vector<char> lived(all.size(), 0), fuel(all.size(), 0);
  const int building = sim.econ.index("building"), kb = building >= 0 ? sim.econ.wantIndex(building) : -1;
  std::vector<int16_t> waits(all.size(), 0);  // with no work done on the house, as against those with some
  auto has = [&](const Agent& a, int k) { return k >= 0 && (size_t)k < a.wear.size() && a.wear[(size_t)k] != Agent::kNoUse && a.wear[(size_t)k] > 0; };
  for (const Agent& a : sim.agents) {
    if (!a.alive) continue;
    if (a.homeB >= 0 && a.homeB < (int)all.size()) {
      lived[(size_t)a.homeB] = 1;
      if (kb >= 0 && (size_t)kb < a.wear.size() && a.wear[(size_t)kb] != Agent::kNoUse) waits[(size_t)a.homeB] += a.wear[(size_t)kb] ? -1 : 1;
      if (has(a, kw) || has(a, kc)) fuel[(size_t)a.homeB] = 1;
    }
    if (a.storeB >= 0 && a.storeB < (int)all.size() && ((wood_ >= 0 && Sim::stored(a, wood_) > 0.05f) || (coal_ >= 0 && Sim::stored(a, coal_) > 0.05f))) fuel[(size_t)a.storeB] = 1;
  }
  Tally& t = sim.season() == 3 ? winter : rest;
  for (size_t b = 0; b < all.size(); ++b) {
    if (!lived[b] || !isHome(all[b])) continue;
    ++t.homes;
    if (!fuel[b]) out_[b] = 1, ++t.out;
    if (waits[b] > 0) draughty_[b] = 1, ++t.draughty;
  }
}

void Hearths::minute(Sim& sim) {
  if (sim.minute() % 60 == 0) look(sim);
}

void Hearths::night(Sim& sim) { share(sim, false); }
