#include "sim/heirlooms.h"

#include <algorithm>
#include <cmath>

#include "sim/sim.h"

namespace {
constexpr float kFull = 250.f;       // Agent::wear and Agent::kit of something new
constexpr float kFood = 3.f;         // coins that nobody spends on a tool
constexpr float kTill = 0.05f;       // of the market's coin, the most that a dealer pays at a time
constexpr float kAdvance = 0.1f;     // and the most that is advanced for one tool

// A thing that one has or has not. Food and drink in the larder, and services, only leave a mark in Agent::wear of when they are wanted again.
bool isThing(const ResourceDef& d) { return !d.service && d.larder <= 0; }

int toolOf(const Sim& sim, const Agent& a) {  // horses have an owner of their own (sim/stables.h)
  const int tool = sim.jobs.occ(a.occ).tool;
  return tool == sim.econ.horses ? -1 : tool;
}

bool uses(const Sim& sim, PersonId id, int res) { return hashFloat((int)id, res, sim.world.params.seed + 77u) < sim.econ.def(res).want; }

// What is left of it when it is taken apart goes to the stalls.
void scrap(Sim& sim, int town, int res) {
  std::vector<float>& stock = sim.world.settlements[(size_t)town].marketStock;
  const ResourceDef& d = sim.econ.def(res);
  for (auto& left : d.scrap) stock[(size_t)left.res] += left.qty;
  if (sim.econ.rags >= 0) stock[(size_t)sim.econ.rags] += d.rags;
}
}  // namespace

void Heirlooms::found(Sim& sim) {
  dealers.assign(sim.world.settlements.size(), {});
  kept.clear(), strangers_.clear();
  tally = {};
}

// ============================================================ what somebody has

std::vector<Heirlooms::Thing> Heirlooms::strip(Sim& sim, Agent& a) const {
  std::vector<Thing> all;
  auto add = [&](int res, float left, bool mended) { all.push_back({res, left, mended}); };
  // the tool first, as take() does: a taverner has barrels for the trade and barrels at home
  if (const int tool = toolOf(sim, a); tool >= 0 && a.toolWear < 1.f) add(tool, 1.f - a.toolWear, a.toolMended), a.toolWear = 1.f;
  const std::vector<int>& wants = sim.econ.wants();
  for (size_t k = 0; k < wants.size() && k < a.wear.size(); ++k) {
    if (!Sim::owns(a, (int)k) || !isThing(sim.econ.def(wants[k])) || Arms::duty(sim, a, (int)k)) continue;
    add(sim.ownKind(a, k), (float)a.wear[k] / kFull, (k < a.mended.size() && a.mended[k]) || (sim.econ.def(wants[k]).second >= 0 && a.secondHand));
    a.wear[k] = 0;
  }
  const std::vector<int>& gear = sim.econ.gear();
  for (size_t g = 0; g < gear.size() && g < a.kit.size(); ++g) {
    if (Outfitters::carries(a, (int)g) && isThing(sim.econ.def(gear[g]))) add(gear[g], (float)a.kit[g] / kFull, false);
    a.kit[g] = 0;
  }
  return all;
}

bool Heirlooms::take(Sim& sim, Agent& a, const Thing& t) const {
  if (const int tool = toolOf(sim, a); sim.econ.sameItem(tool, t.res) && a.toolWear >= 1.f) {
    if (a.toolAsked) {
      float& asked = sim.world.settlements[a.settlement].demandToday[(size_t)tool];
      asked = std::max(0.f, asked - 1.f);
    }
    a.toolWear = 1.f - t.left, a.toolAsked = false, a.toolMended = t.mended;
    return true;
  }
  const int want = sim.econ.wantIndex(sim.econ.base(t.res));
  if (want < 0 || (size_t)want >= a.wear.size() || a.wear[(size_t)want] != 0 || Arms::duty(sim, a, want)) return false;
  const size_t k = (size_t)want;
  a.wear[k] = (uint8_t)std::clamp((int)std::lround(t.left * kFull), 1, (int)kFull);
  sim.giveKind(a, k, t.res);
  if (sim.econ.def(t.res).second >= 0) a.secondHand = true, a.looksForSecond = false;
  if (t.mended && a.mended.size() != a.wear.size()) a.mended.resize(a.wear.size(), 0);
  if (k < a.mended.size()) a.mended[k] = t.mended;
  if (const auto it = std::find(a.hopes.begin(), a.hopes.end(), (int16_t)want); it != a.hopes.end()) {
    a.hopes.erase(it);  // the market never heard of it
  } else {
    float& asked = sim.world.settlements[a.settlement].demandToday[(size_t)t.res];
    asked = std::max(0.f, asked - 1.f);
  }
  return true;
}

// ============================================================ the dealers

float Heirlooms::sell(Sim& sim, int town, const Thing& t) {
  if (dealers.size() != sim.world.settlements.size()) dealers.resize(sim.world.settlements.size());
  Settlement& s = sim.world.settlements[(size_t)town];
  const float worth = (float)std::min<double>(rules.pays * t.left * sim.priceOf(town, t.res), std::max(0.0, s.marketCoin) * kTill);
  s.marketCoin -= worth, tally.paid += worth;
  dealers[(size_t)town].push_back({t, sim.day()});
  return worth;
}

void Heirlooms::sellTool(Sim& sim, Agent& a) {
  const int tool = toolOf(sim, a);
  if (tool < 0 || a.toolWear >= 1.f) return;
  const Thing t{tool, 1.f - a.toolWear, a.toolMended};
  a.toolWear = 1.f;
  if (t.left < rules.leastLeft) return sim.clothes.leave(sim, a, tool);
  a.coin += sell(sim, a.settlement, t), ++tally.tools;
}

bool Heirlooms::toolToHand(const Sim& sim, int town, int occ) const {
  const int tool = sim.jobs.occ(occ).tool;
  if (tool < 0 || !sim.econ.def(tool).needed) return true;
  if ((size_t)town < dealers.size())
    for (const Used& u : dealers[(size_t)town])
      if (sim.econ.sameItem(tool, u.thing.res)) return true;
  return sim.world.settlements[(size_t)town].marketStock[(size_t)tool] >= 1.f;
}

// ============================================================ the dead, and those who move

// The widow or widower first, then the children in turn, and of each thing whoever lacks it. Then the young.
void Heirlooms::pass(Sim& sim, PersonId from, std::vector<Thing>& things) {
  const Families& f = sim.families;
  std::vector<PersonId> family, young;
  if (const PersonId s = f.spouseOf(from)) family.push_back(s);
  for (PersonId c : f.childrenOf(from)) family.push_back(c);
  if (family.empty())
    if (const PersonId h = f.heirOf(from)) family.push_back(h);
  for (size_t i = 0, n = family.size(); i < n; ++i)
    for (PersonId c : f.childrenOf(family[i]))  // grandchildren; those of husband or wife are in the list already
      if (f.person(c).agent < 0 && std::find(family.begin(), family.end(), c) == family.end() && std::find(young.begin(), young.end(), c) == young.end()) young.push_back(c);
  std::vector<PersonId> grown, waiting;  // waiting: a child, or grown and without a place yet
  for (PersonId p : family) {
    if (p == sim.player.person) continue;  // has the coin instead
    const int i = f.person(p).agent;
    if (i >= 0 && sim.agents[(size_t)i].alive) grown.push_back(p);
    else if (i < 0 && f.person(p).alive()) waiting.push_back(p);
  }
  young.insert(young.begin(), waiting.begin(), waiting.end());
  auto worth = [&](const Thing& t) { return t.left * sim.econ.def(t.res).price; };
  std::stable_sort(things.begin(), things.end(), [&](const Thing& a, const Thing& b) { return worth(a) > worth(b); });
  size_t turn = 0;
  std::vector<Thing> rest;
  for (const Thing& t : things) {
    bool found = false;
    for (size_t k = 0; k < grown.size() && !found; ++k)
      if (take(sim, sim.agents[(size_t)f.person(grown[(turn + k) % grown.size()]).agent], t)) found = true, ++tally.inherited, turn = (turn + k + 1) % grown.size();
    const int base = sim.econ.base(t.res);
    for (size_t k = 0; k < young.size() && !found; ++k) {
      if (sim.econ.wantIndex(base) < 0 || !uses(sim, young[k], base)) continue;
      if (sim.econ.def(base).lifeDays < rules.lasting && f.age(young[k]) < f.rules.grown - rules.soon) continue;  // a coat would only go to the moths
      std::vector<Thing>& box = kept[young[k]];
      if (std::any_of(box.begin(), box.end(), [&](const Thing& o) { return sim.econ.sameItem(o.res, t.res); })) continue;
      box.push_back(t), found = true, ++tally.putBy;
    }
    if (!found) rest.push_back(t);
  }
  things = std::move(rest);
}

void Heirlooms::leave(Sim& sim, Agent& a) {
  std::vector<Thing> things = strip(sim, a);
  ++tally.estates;
  std::vector<float>& stock = sim.world.settlements[a.settlement].marketStock;
  for (const Ware& w : a.bundle) stock[(size_t)w.res] += w.qty;  // the old clothes they had for the dealer
  a.bundle.clear();
  pass(sim, a.person, things);
  for (const Thing& t : things) {
    if (t.left < rules.leastLeft) scrap(sim, a.settlement, t.res);
    else a.coin += sell(sim, a.settlement, t), ++tally.sold;
  }
}

void Heirlooms::leave(Sim& sim, PersonId id) {
  strangers_.erase(id);
  const auto it = kept.find(id);
  if (it == kept.end()) return;
  std::vector<Thing> things = std::move(it->second);
  kept.erase(it);
  pass(sim, id, things);
  Person& p = sim.families.person(id);
  for (const Thing& t : things) p.purse += sell(sim, p.town, t), ++tally.sold;
}

void Heirlooms::pack(Sim& sim, Agent& a) {
  std::vector<Thing> things = strip(sim, a);
  std::vector<Thing>& box = kept[a.person];
  box.insert(box.end(), things.begin(), things.end());
  std::vector<float>& stock = sim.world.settlements[a.settlement].marketStock;
  for (const Ware& w : a.bundle) stock[(size_t)w.res] += w.qty;
  a.bundle.clear();
}

void Heirlooms::landed(Sim& sim, PersonId id) {
  strangers_.insert(id);
  Rng r = Rng::fromSeed(sim.world.params.seed + id, 9801);
  for (int res : sim.econ.wants()) {
    const ResourceDef& d = sim.econ.def(res);
    if (isThing(d) && !d.shopOnly && d.weight <= rules.carries && uses(sim, id, res)) kept[id].push_back({res, (float)(1 + r.next() % 250u) / kFull, false}), ++tally.landed;
  }
}

void Heirlooms::gone(PersonId id) { kept.erase(id), strangers_.erase(id); }

// ============================================================ setting up for themselves

void Heirlooms::settle(Sim& sim, Agent& a) {
  const std::vector<int>& wants = sim.econ.wants();
  const PersonId id = a.person;
  std::vector<Thing> mine;
  if (const auto it = kept.find(id); it != kept.end()) mine = std::move(it->second), kept.erase(it);
  const bool stranger = strangers_.erase(id) > 0;
  const int tool = toolOf(sim, a);
  a.wear.assign(wants.size(), Agent::kNoUse);
  a.hopes.clear();
  a.toolWear = tool >= 0 ? 1.f : 0.f, a.toolAsked = a.toolMended = false;
  for (size_t k = 0; k < wants.size(); ++k) {
    const bool has = std::any_of(mine.begin(), mine.end(), [&](const Thing& t) { return sim.econ.sameItem(t.res, wants[k]); });
    if (!has && !uses(sim, id, wants[k])) continue;
    if (!isThing(sim.econ.def(wants[k]))) a.wear[k] = (uint8_t)(1 + a.rng.next() % 250u);  // some day they will want it
    else a.wear[k] = 0, a.hopes.push_back((int16_t)k);
  }
  for (const Thing& t : mine) {
    if (take(sim, a, t)) ++tally.given;
    else if (t.left >= rules.leastLeft) a.coin += sell(sim, a.settlement, t);
    else scrap(sim, a.settlement, t.res);
  }
  if (stranger && tool >= 0 && a.toolWear >= 1.f && !sim.econ.def(tool).needed && sim.econ.def(tool).weight <= rules.carriesTool) a.toolWear = a.rng.f() * 0.95f, ++tally.landed;
  // half of what there is most of at home
  for (size_t k = 0; k < wants.size(); ++k) {
    if (a.wear[k] != 0 || !sim.econ.def(wants[k]).shared) continue;
    Agent* from = nullptr;
    for (PersonId h : sim.families.atHome(a.homeB))
      if (const int i = sim.families.person(h).agent; i >= 0 && h != id && sim.agents[(size_t)i].alive && Sim::owns(sim.agents[(size_t)i], (int)k) && (!from || sim.agents[(size_t)i].wear[k] > from->wear[k])) from = &sim.agents[(size_t)i];
    if (!from) continue;
    const int part = (int)((float)from->wear[k] * rules.shared);
    if (part < 1) continue;
    Thing t{sim.ownKind(*from, k), (float)part / kFull, k < from->mended.size() && from->mended[k] != 0};
    if (take(sim, a, t)) from->wear[k] = (uint8_t)(from->wear[k] - part), ++tally.shared;
  }
}

// ============================================================ every night

void Heirlooms::buyTool(Sim& sim, Agent& a) {
  const Occupation& oc = sim.jobs.occ(a.occ);
  Settlement& s = sim.world.settlements[a.settlement];
  const int tool = oc.tool;
  float& shelf = s.marketStock[(size_t)tool];
  if (shelf < 1.f) return;
  const float price = sim.priceOf(a.settlement, tool), spend = std::min(price, std::max(0.f, a.coin - kFood - sim.materialsCost(a))), lack = price - spend;
  if (lack > 0.f && (oc.loot > 0 || sim.salaried(oc) || a.slate > 0.3f * price || lack > s.marketCoin * kAdvance)) return;
  a.coin -= spend, a.slate += lack, s.marketCoin += spend;
  shelf -= 1.f;
  sim.daySold_ += price, sim.retail_[(size_t)a.settlement * (size_t)sim.econ.count() + (size_t)tool] += 1.f;
  a.toolWear = 0, a.toolAsked = a.toolMended = false;
  tally.onSlate += lack > 0.f;
}

void Heirlooms::night(Sim& sim) {
  const size_t T = sim.world.settlements.size(), R = (size_t)sim.econ.count();
  if (dealers.size() != T) dealers.resize(T);
  const int day = sim.day();
  // what they have, by town and the first kind of a thing, the best first
  std::vector<std::vector<int>> lies(T * R);
  for (size_t t = 0; t < T; ++t) {
    std::vector<Used>& all = dealers[t];
    for (size_t i = 0; i < all.size();) {
      const Used u = all[i];
      const bool known = u.thing.res >= 0 && (size_t)u.thing.res < R;  // the list of wares may have been loaded anew
      if (known && day - u.since < (sim.econ.def(u.thing.res).needed ? rules.keepsNeeded : rules.keeps)) {
        ++i;
        continue;
      }
      if (known) scrap(sim, (int)t, u.thing.res);
      ++tally.apart;
      all.erase(all.begin() + (std::ptrdiff_t)i);
    }
    for (size_t i = 0; i < all.size(); ++i) lies[t * R + (size_t)sim.econ.base(all[i].thing.res)].push_back((int)i);
    for (size_t r = 0; r < R; ++r)
      std::stable_sort(lies[t * R + r].begin(), lies[t * R + r].end(), [&](int x, int y) { return all[(size_t)x].thing.left > all[(size_t)y].thing.left; });
  }
  std::vector<std::vector<char>> sold(T);
  for (size_t t = 0; t < T; ++t) sold[t].assign(dealers[t].size(), 0);
  auto buy = [&](Agent& a, int base, float budget, bool mayBuyNew) {
    std::vector<int>& here = lies[(size_t)a.settlement * R + (size_t)base];
    for (size_t i = 0; i < here.size(); ++i) {
      const Used& u = dealers[a.settlement][(size_t)here[i]];
      const float price = rules.asks * u.thing.left * sim.priceOf(a.settlement, u.thing.res);
      if (mayBuyNew && day - u.since < rules.choosy) continue;
      const float lack = std::max(0.f, price - budget);
      Settlement& s = sim.world.settlements[a.settlement];
      if (lack > 0.f) {  // on the slate, if they cannot work without it
        const Occupation& oc = sim.jobs.occ(a.occ);
        if (!sim.econ.def(base).needed || oc.tool != base || a.toolWear < 1.f || oc.loot > 0 || sim.salaried(oc) || lack > s.marketCoin * kAdvance) continue;
      }
      if (!take(sim, a, u.thing)) return;
      a.coin -= price - lack, a.slate += lack, s.marketCoin += price - lack;
      tally.taken += price, ++tally.bought, tally.onSlate += lack > 0.f;
      sold[a.settlement][(size_t)here[i]] = 1;
      here.erase(here.begin() + (std::ptrdiff_t)i);
      return;
    }
  };
  const std::vector<int>& wants = sim.econ.wants();
  const size_t n = sim.agents.size(), start = n ? (size_t)(hash64((uint64_t)day * 41u + 13u) % n) : 0;  // nobody is always the first in line
  for (size_t i = 0; i < n; ++i) {
    Agent& a = sim.agents[(start + i) % n];
    if (!a.alive || a.spell || a.travelPhase != 0) continue;
    if (const int tool = toolOf(sim, a); tool >= 0 && a.toolWear >= 1.f) {
      const float budget = std::max(0.f, a.coin - kFood);
      buy(a, sim.econ.base(tool), budget, budget >= sim.priceOf(a.settlement, tool) && !sim.econ.def(tool).needed);
      if (a.toolWear >= 1.f && sim.econ.def(tool).needed) buyTool(sim, a);
      if (a.toolWear >= 1.f && !a.toolAsked) a.toolAsked = true, sim.world.settlements[a.settlement].demandToday[(size_t)sim.kindFor(a, tool, a.coin)] += 1.f;
    }
    for (size_t k = 0; k < wants.size() && k < a.wear.size(); ++k) {
      if (a.wear[k] != 0 || lies[(size_t)a.settlement * R + (size_t)wants[k]].empty()) continue;
      float budget = sim.toSpare(a);
      if (sim.econ.def(wants[k]).second >= 0 && std::find(a.hopes.begin(), a.hopes.end(), (int16_t)k) != a.hopes.end()) budget = std::max(budget, a.coin - kFood);  // nobody is sent out into the world in rags
      if (budget > 0.f) buy(a, wants[k], budget, budget >= sim.priceOf(a.settlement, wants[k]));
    }
    // the market hears of what somebody lacks who has just set up for themselves when they can pay for it
    for (size_t h = 0; h < a.hopes.size();) {
      const size_t k = (size_t)a.hopes[h];
      bool done = k >= wants.size() || k >= a.wear.size() || a.wear[k] != 0;
      if (!done) {
        const int second = sim.econ.def(wants[k]).second, kind = sim.kindFor(a, wants[k]);
        const float budget = sim.toSpare(a);
        const int asks = budget >= sim.priceOf(a.settlement, kind) ? kind : second >= 0 && budget >= sim.priceOf(a.settlement, second) ? second : -1;
        if (asks >= 0) sim.world.settlements[a.settlement].demandToday[(size_t)asks] += 1.f, a.looksForSecond = second >= 0 ? asks == second : a.looksForSecond, done = true;
      }
      if (done) a.hopes.erase(a.hopes.begin() + (std::ptrdiff_t)h);
      else ++h;
    }
  }
  for (size_t t = 0; t < T; ++t) {
    size_t w = 0;
    for (size_t i = 0; i < dealers[t].size(); ++i)
      if (!sold[t][i]) dealers[t][w++] = dealers[t][i];
    dealers[t].resize(w);
  }
}
