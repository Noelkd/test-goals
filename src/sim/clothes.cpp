#include "sim/clothes.h"

#include <algorithm>
#include <cmath>

#include "sim/sim.h"

namespace {
constexpr float kEasyPurse = 14.f;  // coins, above which people begin to spend more freely
constexpr int kEvery = 10;          // minutes
constexpr float kKeeps = 3.f;       // coins a dealer does not spend: food money
constexpr float kMarketDays = 20.f; // of demand that the market takes

void add(std::vector<Ware>& to, int res, float qty) {
  if (res < 0 || qty <= 0.f) return;
  for (Ware& w : to)
    if (w.res == res) {
      w.qty += qty;
      return;
    }
  to.push_back({res, qty});
}

float mendsADay(const Sim& sim, const Agent& dealer) {
  for (auto& i : sim.jobs.occ(dealer.occ).inputs)
    if (i.res == sim.econ.castOffs) return i.qty;
  return 0.f;
}

void count(const Sim& sim, Clothes::Tally& t, const Ware& w) { (w.res == sim.econ.castOffs ? t.mendable : w.res == sim.econ.rags ? t.rags : t.scrap) += w.qty; }
}  // namespace

float Clothes::ease(float coin) { return 1.f + std::clamp((coin - kEasyPurse) / kEasyPurse, 0.f, 6.f); }

void Clothes::renew(const Sim& sim, Agent& a, size_t want, bool second) const {
  const int res = sim.econ.wants()[want];
  const ResourceDef& rd = sim.econ.def(res);
  const int worn = rd.second >= 0 && a.secondHand ? rd.second : sim.ownKind(a, want);
  a.wear[want] = 250;
  bool mendable = false;
  if (rd.second >= 0) {
    // the purse as it was before they paid
    const float before = a.coin + sim.priceOf(a.settlement, second ? rd.second : res);
    mendable = !a.secondHand && a.rng.f() < 1.f - (1.f - rules.mends) / ease(before);
    a.secondHand = second;
    if (second) a.wear[want] = (uint8_t)std::clamp(250.f * sim.econ.def(rd.second).lifeDays / std::max(1.f, rd.lifeDays), 1.f, 250.f);
  }
  if (a.bundle.empty()) a.bundledOn = sim.day();
  if (mendable) return add(a.bundle, sim.econ.castOffs, 1.f);
  add(a.bundle, sim.econ.rags, rd.rags);
  leave(sim, a, worn);
}

void Clothes::leave(const Sim& sim, Agent& a, int res) const {
  for (auto& left : sim.econ.def(res).scrap) {
    float over = left.qty;
    if (const int fire = sim.hearths.isFuel(left.res) ? sim.econ.wantIndex(left.res) : -1; fire >= 0 && (size_t)fire < a.wear.size() && a.wear[(size_t)fire] != Agent::kNoUse) {
      const float burns = std::min(left.qty, 1.f - (float)a.wear[(size_t)fire] / 250.f);
      a.wear[(size_t)fire] = (uint8_t)((float)a.wear[(size_t)fire] + 250.f * burns + 0.5f);
      over -= burns;
      if (over < 0.5f) continue;  // the rest is kindling; but of a cart there are beams to sell
    }
    if (a.bundle.empty()) a.bundledOn = sim.day();
    add(a.bundle, left.res, over);
  }
}

float Clothes::worn(const Sim& sim, const Agent& a) const {
  const std::vector<int>& wants = sim.econ.wants();
  for (size_t k = 0; k < wants.size() && k < a.wear.size(); ++k)
    if (sim.econ.def(wants[k]).second >= 0) return a.wear[k] == Agent::kNoUse ? 0.f : 1.f - (float)a.wear[k] / 250.f;
  return 0.f;
}

void Clothes::minute(Sim& sim) {
  if (sim.minute() % kEvery != 0 || sim.econ.castOffs < 0) return;
  std::vector<std::vector<Agent*>> dealers(sim.world.settlements.size());
  bool any = false;
  for (Agent& a : sim.agents)
    if (a.alive && a.loc == LOC_work && !a.moving && !a.spell && sim.jobs.occ(a.occ).oldClothes && sim.onShift(a)) dealers[a.settlement].push_back(&a), any = true;
  if (!any) return;
  for (Agent& a : sim.agents) {
    if (a.bundle.empty() || !a.alive || a.activity == ACT_sleep || a.spell || a.aboard) continue;
    Settlement& town = sim.world.settlements[a.settlement];
    // the nearest who has room for some of it, can pay for that, and will deal with them
    auto takes = [&](const Agent& d, const Ware& w) {
      const bool mends = w.res == sim.econ.castOffs, rag = w.res == sim.econ.rags;
      if (!mends && !rag && std::find(sim.econ.scraps.begin(), sim.econ.scraps.end(), w.res) == sim.econ.scraps.end()) return false;
      return Sim::stored(d, w.res) + w.qty <= (mends ? std::max(1.f, rules.keepDays * mendsADay(sim, d)) : rag ? rules.ragStore : rules.scrapStore);
    };
    auto worthTo = [&](const Agent& d) {
      float worth = 0;
      for (const Ware& w : a.bundle)
        if (takes(d, w)) worth += w.qty * sim.priceOf(a.settlement, w.res) * rules.dealerPays;
      return worth;
    };
    Agent* to = nullptr;
    float best = 1e30f;
    for (Agent* d : dealers[a.settlement]) {
      if (d == &a) continue;
      const float away = dist2({d->x, d->y}, {a.x, a.y});
      if (away >= best) continue;
      const float worth = worthTo(*d);
      if (worth <= 0.f || d->coin < worth + kKeeps || sim.grudges.refuses(d->person, a.person, Grudges::Goods)) continue;
      to = d, best = away;
    }
    if (!to) continue;
    const float worth = worthTo(*to);
    std::vector<Ware> rest;
    for (const Ware& w : a.bundle) {
      if (!takes(*to, w)) {
        rest.push_back(w);
        continue;
      }
      Sim::stow(*to, w.res, w.qty);
      town.supplyToday[(size_t)w.res] += w.qty;
      count(sim, tally, w);
    }
    to->coin -= worth, to->earned -= worth, a.coin += worth;
    tally.paid += worth, ++tally.bundles;
    a.bundle = std::move(rest);
  }
}

void Clothes::night(Sim& sim) {
  const int castOffs = sim.econ.castOffs, rags = sim.econ.rags;
  if (castOffs < 0 || rags < 0) return;
  for (Agent& a : sim.agents) {
    if (!a.alive) continue;
    Settlement& town = sim.world.settlements[a.settlement];
    // no dealer has come by, or the town has none: the stallkeepers send it where there is one
    if (!a.bundle.empty() && sim.day() - a.bundledOn >= rules.waits) {
      for (const Ware& w : a.bundle) {
        float& stock = town.marketStock[(size_t)w.res];
        if (stock > kMarketDays * town.demandAvg[(size_t)w.res] + 5.f) {  // more than anybody asks for
          tally.thrown += w.qty;
          continue;
        }
        const float worth = (float)std::min<double>(w.qty * sim.priceOf(a.settlement, w.res) * rules.dealerPays, std::max(0.0, town.marketCoin) * 0.05);
        stock += w.qty, town.supplyToday[(size_t)w.res] += w.qty;
        town.marketCoin -= worth, a.coin += worth, tally.paid += worth;
        count(sim, tally, w);
      }
      ++tally.bundles;
      a.bundle.clear();
    }
    // what a dealer will not get round to mending
    if (sim.jobs.occ(a.occ).oldClothes) {
      const float extra = std::floor(Sim::stored(a, castOffs) - rules.keepDays * mendsADay(sim, a));
      if (extra < 1.f) continue;
      const float made = extra * sim.econ.def(castOffs).rags;
      Sim::stow(a, castOffs, -extra), Sim::stow(a, rags, made);
      town.supplyToday[(size_t)rags] += made;
      for (auto& left : sim.econ.def(castOffs).scrap) Sim::stow(a, left.res, extra * left.qty), town.supplyToday[(size_t)left.res] += extra * left.qty;
      tally.torn += extra;
    }
  }
}
