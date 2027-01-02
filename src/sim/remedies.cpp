#include "sim/remedies.h"

#include <algorithm>
#include <cmath>

#include "sim/sim.h"

namespace {
constexpr float kShare = 0.4f;    // of what a day's work is worth: less, and the ware only comes along with the rest of it
constexpr float kIdle = 0.3f;     // part of its people without work for want of materials: more hands would not help a trade
constexpr int kSupplies = 3;      // days of materials there have to be for the new people
constexpr float kBarely = 1.1f;   // of its list price, under which a ware is no longer watched

bool open(const Sim& sim, const Occupation& o) {
  const JobDef& g = sim.jobs.at(o.guild);
  return !(g.closed || g.underworld || g.appointed || o.herd != SK_none || o.dairy || o.shop || o.begs || o.horse || o.imports || o.worksLand() || o.sails() || o.tavern != TR_none || o.loot > 0 || o.steals || o.hunts || o.digs);
}

// The kind of building the trade is carried on in, or the workshop of its guild for those who work at home.
const StructureDef* placeFor(const Sim& sim, const Occupation& o) {
  const JobDef& g = sim.jobs.at(o.guild);
  for (int k : o.sites)
    if (const Site& s = sim.jobs.sites[(size_t)k]; s.guild == o.guild && s.structure >= 0) {
      const StructureDef& d = g.structures[(size_t)s.structure];
      return d.lasts > 0 || d.publicBuilding || d.guildHall ? nullptr : &d;  // a pit is dug when the old one runs out (sim/mines.h)
    }
  if (!o.sites.empty() || o.at != AT_home || g.id == "farm") return nullptr;
  for (const StructureDef& d : g.structures)
    if (!d.guildHall && !d.publicBuilding && d.lasts <= 0 && sim.jobs.siteOf(d.id) >= 0) return &d;
  return nullptr;
}
}  // namespace

void Remedies::found(Sim& sim) {
  shops.clear();
  tally = {};
  dearFor_.assign(sim.world.settlements.size() * (size_t)sim.econ.count(), 0);
  last_.assign(sim.world.settlements.size(), -1000);
}

bool Remedies::keeps(int building) const {
  return std::any_of(shops.begin(), shops.end(), [&](const Shop& s) { return s.building == building; });
}

void Remedies::placesOf(int town, int occ, std::vector<int>* out) const {
  out->clear();
  for (const Shop& s : shops)
    if (s.town == town && s.occ == occ && s.opened >= 0 && s.building >= 0) out->push_back(s.building);
}

int Remedies::tradeFor(const Sim& sim, int town, int res, int* hands) const {
  const size_t R = (size_t)res;
  float asked = 0, made = 0;
  for (const Settlement& s : sim.world.settlements) asked += s.demandAvg[R], made += s.supplyAvg[R];
  std::vector<int> people((size_t)sim.jobs.occCount(), 0), idle(people);
  for (const Agent& a : sim.agents)
    if (a.alive) ++people[a.occ], idle[a.occ] += a.shortOf;
  int best = -1;
  float bestV = 0, rate = 0, able = 0;
  for (int o = 0; o < sim.jobs.occCount(); ++o) {
    const Occupation& oc = sim.jobs.occ(o);
    float all = 0, here = 0, qty = 0;
    for (auto& i : oc.meanOut) {
      if (i.resold || i.given) continue;
      const float worth = i.qty * sim.econ.def(i.res).price;
      all += worth;
      if (i.res == res) here += worth, qty += i.qty;
    }
    if (qty <= 0) continue;
    able += 0.8f * qty * (float)(people[(size_t)o] - idle[(size_t)o]);
    if (here < kShare * all || !open(sim, oc) || !placeFor(sim, oc)) continue;
    if ((float)idle[(size_t)o] > kIdle * (float)people[(size_t)o]) continue;
    bool supplied = true;
    for (auto& i : oc.inputs) {
      float days = 0;
      for (int c = 0; c <= (int)i.instead.size(); ++c) {
        const auto [r, q] = i.choice(c);
        float there = 0;
        for (const Settlement& s : sim.world.settlements) there += sim.onOffer(s.id, r);
        days += there / std::max(1e-3f, q);
      }
      supplied &= i.side || days >= (float)(kSupplies * rules.hands);
    }
    if (!supplied) continue;
    if (const float v = here / all * (1.f + (float)people[(size_t)o]); v > bestV) bestV = v, best = o, rate = qty;
  }
  if (best < 0) return -1;
  // what they really turn out, which is less than they could; and those who are to come count already
  float each = 0.8f * rate;
  if (able > 0 && made > 0) each *= std::clamp(made / able, 0.5f, 1.f);
  float missing = rules.enough * asked - made;
  for (const Shop& s : shops)
    if (s.res == res && (s.opened < 0 || sim.day() - s.opened < rules.patience)) missing -= each * (float)s.hands;
  *hands = std::min(rules.hands, (int)std::ceil(missing / each));
  (void)town;
  return *hands > 0 ? best : -1;
}

bool Remedies::mostlyEmpty(const Sim& sim, const Building& b) const {
  if (b.village >= 0 || b.kind != BK_workplace || b.playerBuilt || b.job < 0 || b.job >= sim.jobs.count()) return false;
  const JobDef& g = sim.jobs.at(b.job);
  const StructureDef* d = g.structure(b.structureId);
  if (!d || sim.jobs.siteOf(b.structureId) < 0 || d->guildHall || d->publicBuilding || d->ground != GR_street || g.appointed || g.closed || g.underworld) return false;
  if (b.structureId == "mint" || b.structureId == "building_site" || b.structureId == "farmhouse") return false;
  return (float)sim.postsAt(b.id) <= rules.empty * (float)std::max(1, b.capacity);
}

// Whoever works there has to find room in another of the kind, and a town keeps one as long as anybody has the trade.
bool Remedies::canSpare(const Sim& sim, const Building& b) const {
  if (keeps(b.id) || !sim.planning.mayTurnOver(b.id)) return false;
  int others = 0, room = 0, trade = 0;
  for (const Building& o : sim.world.buildings)
    if (o.settlement == b.settlement && o.id != b.id && o.structureId == b.structureId) ++others, room += std::max(0, o.capacity - sim.postsAt(o.id));
  const int site = sim.jobs.siteOf(b.structureId);
  for (int o = 0; o < sim.jobs.occCount(); ++o) {
    const auto& sites = sim.jobs.occ(o).sites;
    if (std::find(sites.begin(), sites.end(), site) != sites.end()) trade += sim.world.settlements[(size_t)b.settlement].occCounts[(size_t)o];
  }
  return room >= sim.postsAt(b.id) && (others || trade == 0);
}

int Remedies::standEmpty(const Sim& sim, int town, int* spare) const {
  int n = 0;
  for (const Building& b : sim.world.buildings)
    if (b.settlement == town && mostlyEmpty(sim, b)) ++n, *spare += canSpare(sim, b);
  return n;
}

int Remedies::toSpare(const Sim& sim, int town, const StructureDef& sd) const {
  if (sd.ground != GR_street) return -1;  // those need a place of their own, by the water or outside the town
  int best = -1, fewest = 0;
  for (const Building& b : sim.world.buildings) {
    if (b.settlement != town || b.structureId == sd.id || !mostlyEmpty(sim, b) || b.w * b.d < 0.6f * sd.width * sd.depth || dist(sim.player.pos, {b.x, b.y}) < 25.f) continue;
    const int there = sim.postsAt(b.id);
    if ((best < 0 || there < fewest) && canSpare(sim, b)) best = b.id, fewest = there;
  }
  return best;
}

int Remedies::roomFor(const Sim& sim, int town, int occ) const {
  const Occupation& oc = sim.jobs.occ(occ);
  std::vector<int> there;
  placesOf(town, occ, &there);
  for (const Building& b : sim.world.buildings)
    if (b.settlement == town && b.kind == BK_workplace)
      for (int k : oc.sites)
        if (sim.jobs.sites[(size_t)k].id == b.structureId) there.push_back(b.id);
  int room = 0;
  for (int b : there) room += std::max(0, sim.world.buildings[(size_t)b].capacity - sim.postsAt(b));
  return room;
}

// People who are badly paid for what they do, the worst first. Nobody is taken from the land, the herds or a craft of two.
void Remedies::staff(Sim& sim, Shop& shop) {
  Settlement& s = sim.world.settlements[(size_t)shop.town];
  std::vector<std::pair<float, Agent*>> free;
  for (Agent& a : sim.agents) {
    if (!a.alive || a.settlement != (size_t)shop.town || a.occ == shop.occ || a.spell || a.inCombat || a.travelPhase != 0 || a.rank > 1 || a.boat >= 0) continue;
    const Occupation& oc = sim.jobs.occ(a.occ);
    if (!open(sim, oc) || oc.steady || sim.isBuilder(a) || sim.villageOf(a) >= 0 || sim.day() - a.tradeSince < 12 || s.occCounts[a.occ] < 3) continue;
    if (sim.expeditions.out(a) || sim.gold.out(a) || sim.apprentices.of(a) || sim.apprentices.teaches(a.person) || sim.apprentices.bound(a.person, sim.day()) || sim.outfitters.hired(a) || sim.feuds.prisoner(a)) continue;
    if (sim.families.age(a.person) > 50.f || !sim.suits(sim.families.person(a.person), shop.occ)) continue;
    const float pays = sim.outputPrice(shop.town, oc);
    if (pays < 1.f) free.push_back({pays + 0.02f * a.income, &a});
  }
  const size_t most = std::min<size_t>(free.size(), (size_t)shop.hands);
  std::partial_sort(free.begin(), free.begin() + (std::ptrdiff_t)most, free.end(), [](const auto& l, const auto& r) { return l.first != r.first ? l.first < r.first : l.second->id < r.second->id; });
  for (size_t i = 0; i < most; ++i) {
    Agent& a = *free[i].second;
    if (!sim.heirlooms.toolToHand(sim, shop.town, shop.occ)) break;  // the rest when there are more looms
    if (!sim.changeTrade(a, shop.occ)) continue;
    ++tally.found;
    const int tool = sim.jobs.occ(shop.occ).tool;
    if (tool < 0 || !a.toolAsked) continue;
    const int kind = sim.kindFor(a, tool, a.coin);
    const double price = sim.priceOf(shop.town, kind);
    if (s.marketStock[(size_t)kind] < 1.f || s.treasury < price) continue;  // they have to buy it themselves, then
    s.marketStock[(size_t)kind] -= 1.f, s.treasury -= price, s.marketCoin += price;
    a.toolWear = 0, a.toolAsked = false, ++tally.tools;
  }
}

void Remedies::night(Sim& sim) {
  if (!rules.reuse && !rules.build) return;
  const int day = sim.day();
  // ---- what is finished gets its people
  for (size_t i = 0; i < shops.size();) {
    Shop& s = shops[i];
    if (s.opened >= 0) {
      if (s.building >= 0 && !sim.jobs.at(sim.jobs.occ(s.occ).guild).structure(sim.world.buildings[(size_t)s.building].structureId)) {
        shops.erase(shops.begin() + (std::ptrdiff_t)i);  // it has become something else
        continue;
      }
      ++i;
      continue;
    }
    const auto k = std::find_if(sim.planning.works.begin(), sim.planning.works.end(), [&](const Planning::Works& w) { return w.id == s.works; });
    if (k == sim.planning.works.end()) {  // there was no lot, or no money
      ++tally.refused;
      shops.erase(shops.begin() + (std::ptrdiff_t)i);
      continue;
    }
    if (k->stage == Planning::Standing) {
      s.building = k->building, s.opened = day;
      ++(s.reused ? tally.reused : tally.built);
      staff(sim, s);
    }
    ++i;
  }
  // ---- what is dear, the dearest first
  const size_t R = (size_t)sim.econ.count();
  for (Settlement& t : sim.world.settlements) {
    std::vector<std::pair<float, int>> dear;
    for (size_t r = 0; r < R; ++r) {
      uint16_t& n = dearFor_[(size_t)t.id * R + r];
      const ResourceDef& d = sim.econ.def((int)r);
      if (d.service || d.import || d.shopOnly || d.assize || t.priceMul[r] < kBarely) n = 0;
      else if (t.priceMul[r] >= rules.dear) n = (uint16_t)std::min(1000, n + 1);
      if (n >= rules.patience && t.priceMul[r] >= rules.dear) dear.push_back({t.priceMul[r], (int)r});
    }
    if (dear.empty() || day - last_[(size_t)t.id] < rules.rest) continue;
    if (std::count_if(shops.begin(), shops.end(), [&](const Shop& s) { return s.town == t.id && s.opened < 0; }) >= rules.atOnce) continue;
    std::sort(dear.begin(), dear.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    for (const auto& [price, res] : dear) {
      int hands = 0;
      const int occ = tradeFor(sim, t.id, res, &hands);
      if (occ < 0) continue;
      const Occupation& oc = sim.jobs.occ(occ);
      const StructureDef* sd = placeFor(sim, oc);
      Shop s;
      s.town = t.id, s.occ = occ, s.res = res, s.hands = hands, s.since = day;
      if (rules.reuse && roomFor(sim, t.id, occ) >= hands) {  // nobody has to build for them
        s.filled = true, s.opened = day, ++tally.filled;
        staff(sim, s);
        shops.push_back(s);
        last_[(size_t)t.id] = day;
        break;
      }
      if (const int b = rules.reuse ? toSpare(sim, t.id, *sd) : -1; b >= 0) s.works = sim.planning.turnOver(sim, b, oc.guild, sd->id), s.reused = true;
      if (!s.works && rules.build && hands >= rules.least) s.works = sim.planning.remedyAsks(sim, t.id, oc.guild, sd->id), s.reused = false;
      if (!s.works) continue;
      shops.push_back(s);
      last_[(size_t)t.id] = day;
      sim.logEvent(0, util::fmt("%s wants more %s and %s", t.name.c_str(), util::lower(sim.econ.def(res).name).c_str(), s.reused ? "turns an empty workshop over to those who make it" : "asks for a workshop for those who make it"));
      break;
    }
  }
}
