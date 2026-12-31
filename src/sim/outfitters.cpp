#include "sim/outfitters.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kFoodCoin = 3.f;       // never spent on gear
constexpr float kMakerPrice = 0.95f;   // as between other makers (goods.cpp)
constexpr float kFull = 250.f;         // Agent::kit of something new
constexpr uint8_t kAsked = 1;          // worn out, and the market knows
constexpr int kServing = 6;            // minutes at the counter
constexpr int kLongest = 240;          // minutes for a visit, with the way there
constexpr int kFirstOrder = 8, kLastOrder = 16;  // o'clock
constexpr int kAgain = 3;              // days before somebody comes back for what was not there

bool free(const Sim& sim, const Agent& a) {
  return a.alive && !a.fetching && !a.moving && !a.inCombat && !a.spell && !a.aboard && a.boat < 0 && !a.patrolDuty && !a.onStage && !a.seated && a.listening < 0 && a.travelPhase == 0 &&
         a.busyUntil <= sim.minute() && a.calledOn <= sim.minute() && a.activity != ACT_sleep && a.health > 40.f && a.hunger < 80.f && !sim.feuds.prisoner(a);
}
}  // namespace

// ============================================================ the pack

bool Outfitters::carries(const Agent& a, int gear) { return gear >= 0 && (size_t)gear < a.kit.size() && a.kit[(size_t)gear] > kAsked; }

void Outfitters::use(Agent& a, int gear, float days) {
  if (!carries(a, gear)) return;
  uint8_t& k = a.kit[(size_t)gear];
  const float left = (float)k - days;
  k = left <= (float)kAsked + 0.5f ? 0 : (uint8_t)(left + 0.5f);
}

bool Outfitters::hired(const Agent& a) const {
  return std::any_of(commissions.begin(), commissions.end(), [&](const Commission& c) { return c.maker == (int)a.id && c.makerWas == a.person; });
}

int Outfitters::gearOf(const Sim& sim, const char* res) { return sim.econ.gearIndex(sim.econ.index(res)); }

float Outfitters::tripFactor(const Sim& sim, const Agent& a) const {
  float f = rules.bare;
  for (int g : sim.jobs.occ(a.occ).kit)
    if (carries(a, g)) f += sim.econ.def(sim.econ.gear()[(size_t)g]).tripFinds;
  return f;
}

bool Outfitters::staysLate(const Sim& sim, const Agent& a) const {
  const Task* t = sim.taskOf(a);
  return t && t->trip && carries(a, lanterns_);
}

bool Outfitters::eatsFromPack(const Sim& sim, Agent& a) const {
  if (!carries(a, pack_)) return false;
  use(a, pack_, kFull / sim.econ.def(sim.econ.gear()[(size_t)pack_]).tripDays);  // one of its five meals
  return true;
}

std::string Outfitters::kitText(const Sim& sim, const Agent& a) const {
  std::string s;
  for (int g : sim.jobs.occ(a.occ).kit)
    if (carries(a, g)) s += (s.empty() ? "" : ", ") + util::lower(sim.econ.def(sim.econ.gear()[(size_t)g]).name);
  return s;
}

// ============================================================ the shop

double Outfitters::held() const { return shop.till; }

float Outfitters::price(const Sim& sim, int gear) const { return std::max(sim.priceOf(shop.town, sim.econ.gear()[(size_t)gear]), shop.shelves[(size_t)gear].cost * rules.over); }

void Outfitters::costs(int gear, float each) {
  float& c = shop.shelves[(size_t)gear].cost;
  c = c > 0.f ? c + 0.3f * (each - c) : each;
}

int Outfitters::target(const Sim& sim, int gear) const {
  (void)sim;
  return std::max(1, (int)std::ceil(shop.shelves[(size_t)gear].asked * rules.stockDays));
}

bool Outfitters::open(const Sim& sim) const {
  if (shop.keeper < 0) return false;
  const Agent& k = sim.agents[(size_t)shop.keeper];
  return k.alive && k.person == shop.keeperWas && k.loc == LOC_work && !k.moving && k.locBuilding == shop.building;
}

const Outfitters::Visit* Outfitters::visitOf(int agent) const {
  for (auto& v : visits)
    if (v.who == agent) return &v;
  return nullptr;
}

std::string Outfitters::text(const Sim& sim, const Agent& a) const {
  const Visit* v = a.fetching ? visitOf((int)a.id) : nullptr;
  if (!v) return {};
  return v->until ? "buying gear at the adventurers' shop" : sim.jobs.occ(a.occ).kit.empty() ? "on the way to the adventurers' shop" : "off to buy gear for the next trip";
}

std::string Outfitters::makingText(const Sim& sim, const Agent& a) const {
  for (auto& c : commissions)
    if (c.maker == (int)a.id && c.makerWas == a.person && c.stage != Commission::Ready)
      return util::fmt("%d %s for the adventurers' shop", c.qty, util::lower(sim.econ.def(sim.econ.gear()[(size_t)c.gear]).name).c_str());
  return {};
}

void Outfitters::found(Sim& sim) {
  shop = Shop{}, tally = Tally{};
  commissions.clear(), visits.clear(), cameOn_.clear();
  const std::vector<int>& gear = sim.econ.gear();
  lanterns_ = gearOf(sim, "lanterns"), pack_ = gearOf(sim, "food_pack");
  // those who go out have most of what they need, and none of it is new
  for (Agent& a : sim.agents) {
    a.kit.assign(gear.size(), 0);
    for (int g : sim.jobs.occ(a.occ).kit)
      if (hashFloat((int)a.id, g, 9501) < 0.6f) a.kit[(size_t)g] = (uint8_t)(10.f + 240.f * hashFloat((int)a.id, g, 9502));
  }
  int trade = -1;
  for (int o = 0; o < sim.jobs.occCount(); ++o)
    if (sim.jobs.occ(o).shop) trade = o;
  if (trade < 0 || gear.empty()) return;
  const int guild = sim.jobs.occ(trade).guild;
  for (auto& s : sim.world.settlements)
    if (s.isCity && (size_t)guild < s.guildHall.size() && s.guildHall[(size_t)guild] >= 0) shop.town = s.id, shop.building = s.guildHall[(size_t)guild];
  if (shop.building < 0) return;
  shop.till = rules.till;
  shop.shelves.assign(gear.size(), {});
  // GUESS: how often each is asked for, before anybody has come: what people wear out
  for (size_t g = 0; g < gear.size(); ++g) {
    const ResourceDef& rd = sim.econ.def(gear[g]);
    Shelf& s = shop.shelves[g];
    for (const Agent& a : sim.agents) {
      const std::vector<int>& kit = sim.jobs.occ(a.occ).kit;
      if (std::find(kit.begin(), kit.end(), (int)g) != kit.end() && a.settlement == shop.town) s.asked += 0.4f / rd.tripDays;
    }
    if (rd.shopOnly && rd.lifeDays > 0) s.asked += (float)sim.agents.size() * rd.want / rd.lifeDays;
    s.have = (float)target(sim, (int)g);
  }
  assign(sim);
}

void Outfitters::refit(Sim& sim) {
  const size_t n = sim.econ.gear().size();
  lanterns_ = gearOf(sim, "lanterns"), pack_ = gearOf(sim, "food_pack");
  for (Agent& a : sim.agents)
    if (a.kit.size() != n) a.kit.resize(n, 0);
  auto lost = [&](const Commission& c) {
    const Agent& a = sim.agents[(size_t)c.maker];
    return (size_t)c.gear >= n || (c.stage == Commission::Gathering && !sim.jobs.occ(a.occ).bespoke(sim.econ.gear()[(size_t)c.gear]));
  };
  for (auto& c : commissions)
    if (lost(c)) sim.agents[(size_t)c.maker].bespoke = 0;
  commissions.erase(std::remove_if(commissions.begin(), commissions.end(), lost), commissions.end());
  if (shop.building >= 0) shop.shelves.resize(n);
}

// The shop is never without a keeper for long: one of the guild takes over, the oldest hand first.
void Outfitters::assign(Sim& sim) {
  if (shop.building < 0) return;
  shop.keeper = -1;
  Agent* next = nullptr;
  int trade = -1;
  for (int o = 0; o < sim.jobs.occCount(); ++o)
    if (sim.jobs.occ(o).shop) trade = o;
  for (Agent& a : sim.agents) {
    if (!a.alive || a.settlement != shop.town) continue;
    if (sim.jobs.occ(a.occ).shop) {
      if (shop.keeper < 0) shop.keeper = (int)a.id, shop.keeperWas = a.person;
      continue;
    }
    if (a.job == sim.jobs.occ(trade).guild && a.travelPhase == 0 && !a.fetching && !a.spell && !sim.feuds.prisoner(a) && (!next || a.rank > next->rank)) next = &a;
  }
  if (shop.keeper < 0 && next && sim.changeTrade(*next, trade)) shop.keeper = (int)next->id, shop.keeperWas = next->person;
}

void Outfitters::receive(Sim& sim, const Order& o) {
  const int g = sim.econ.gearIndex(o.res);
  if (g >= 0 && (size_t)g < shop.shelves.size()) shop.shelves[(size_t)g].have += o.qty;
}

float Outfitters::coming(const Sim& sim, int gear) const {
  float n = 0;
  for (auto& c : commissions)
    if (c.gear == gear) n += (float)c.qty;
  for (auto& o : sim.orders)
    if (o.forShop && o.res == sim.econ.gear()[(size_t)gear]) n += o.qty;
  return n;
}

// The keeper stays behind the counter if a porter can go; the shop pays for it.
bool Outfitters::send(Sim& sim, Order o) {
  if (shop.keeper < 0) return false;
  Agent& keeper = sim.agents[(size_t)shop.keeper];
  o.town = shop.town, o.buyer = shop.keeper, o.buyerWas = keeper.person, o.to = shop.building, o.placed = sim.minute(), o.forShop = true;
  if (o.seller >= 0) {
    const Agent& s = sim.agents[(size_t)o.seller];
    o.sellerWas = s.person;
    if (o.from < 0) o.from = s.storeB;
  }
  if (o.from < 0) return false;
  const Building& b = sim.world.buildings[(size_t)o.from];
  const float fee = std::min(1.f, 0.2f + 0.05f * o.coin);
  float best = 1e30f;
  if (shop.till >= o.coin + fee)
    for (const Agent& a : sim.agents) {
      if (a.settlement != shop.town || !sim.freeToFetch(a, sim.minute())) continue;
      const auto& out = sim.jobs.occ(a.occ).outputs;
      if (std::none_of(out.begin(), out.end(), [&](auto& i) { return i.res == sim.econ.haulage; })) continue;
      if (const float d = dist2({a.x, a.y}, {b.x, b.y}); d < best) best = d, o.runner = (int)a.id, o.fee = fee;
    }
  if (o.runner < 0 && sim.freeToFetch(keeper, sim.minute())) o.runner = shop.keeper;
  if (o.runner < 0 || shop.till < o.coin + o.fee) return false;
  shop.till -= o.coin + o.fee;
  tally.paid += o.coin;
  sim.agents[(size_t)o.runner].fetching = true;
  sim.orders.push_back(o);
  return true;
}

// From a maker who has one to sell, or else from the market.
bool Outfitters::buyReady(Sim& sim, int gear, int qty) {
  const int res = sim.econ.gear()[(size_t)gear];
  Settlement& town = sim.world.settlements[(size_t)shop.town];
  const float price = sim.priceOf(shop.town, res);
  qty = std::min(qty, (int)(shop.till / price));
  if (qty < 1) return false;
  Order o;
  o.res = res;
  Agent* from = nullptr;
  for (Agent& a : sim.agents) {
    if (!a.alive || a.settlement != shop.town || a.storeB < 0 || Sim::stored(a, res) < 1.f) continue;
    const std::vector<int>& wares = sim.jobs.occ(a.occ).wares;
    if (std::find(wares.begin(), wares.end(), res) != wares.end() && (!from || Sim::stored(a, res) > Sim::stored(*from, res))) from = &a;
  }
  float& shelf = town.marketStock[(size_t)res];
  if (from) {
    o.seller = (int)from->id;
    o.qty = std::min((float)qty, std::floor(Sim::stored(*from, res)));
    o.coin = o.qty * price * kMakerPrice;
    if (!send(sim, o)) return false;
    Sim::stow(*from, res, -o.qty);
    costs(gear, price * kMakerPrice);
    return true;
  }
  if (shelf < 1.f || town.marketStalls.empty()) return false;
  o.from = town.marketStalls[(size_t)res % town.marketStalls.size()];
  o.qty = std::min((float)qty, std::floor(shelf)), o.coin = o.qty * price;
  if (!send(sim, o)) return false;
  shelf -= o.qty;
  costs(gear, price);
  return true;
}

void Outfitters::commission(Sim& sim, int gear, int qty) {
  const int res = sim.econ.gear()[(size_t)gear];
  const PersonId keeper = sim.agents[(size_t)shop.keeper].person;
  Agent* maker = nullptr;
  float best = -1e30f;
  std::vector<int> said;  // no, for a grudge: the shop asks the next
  while (true) {
    maker = nullptr, best = -1e30f;
    for (Agent& a : sim.agents) {
      if (!a.alive || a.settlement != shop.town || a.storeB < 0 || a.hallDay || a.spell || a.bespoke > 0 || !sim.jobs.occ(a.occ).bespoke(res) || !sim.onShift(a)) continue;
      if (std::any_of(commissions.begin(), commissions.end(), [&](auto& c) { return c.maker == (int)a.id; }) || std::find(said.begin(), said.end(), (int)a.id) != said.end()) continue;
      const float worth = 0.02f * a.skill - 0.1f * a.coin + hashFloat((int)a.id, sim.day(), 9503);  // whoever needs the work most, if they know it well
      if (worth > best) best = worth, maker = &a;
    }
    if (!maker || !sim.grudges.refuses(maker->person, keeper, Grudges::Goods)) break;
    said.push_back((int)maker->id);
  }
  if (!maker) return;
  const Occupation::Bespoke& b = *sim.jobs.occ(maker->occ).bespoke(res);
  float stuff = 0;
  for (auto& i : b.inputs) stuff += i.qty * sim.priceOf(shop.town, i.res);
  stuff *= 1.05f;
  // where materials are dear so is the thing, or nobody could live from making it
  const float each = std::max(sim.priceOf(shop.town, res) * rules.pays, stuff + 4.f * b.days);
  qty = std::min({qty, std::max(1, (int)(rules.mostWork / b.days)), (int)(shop.till / each)});
  if (qty < 1) return;
  Commission c;
  c.gear = gear, c.qty = qty, c.maker = (int)maker->id, c.makerWas = maker->person, c.placed = sim.minute();
  c.ahead = stuff * (float)qty, c.rest = (each - stuff) * (float)qty;
  shop.till -= c.ahead, maker->coin += c.ahead;
  tally.paid += c.ahead;
  ++tally.ordered;
  costs(gear, each + std::min(1.f, 0.2f + 0.05f * each * (float)qty) / (float)qty);
  commissions.push_back(c);
}

// The maker looks what is in their own store, and sends for the rest.
void Outfitters::gather(Sim& sim, Commission& c) {
  Agent& a = sim.agents[(size_t)c.maker];
  const Occupation::Bespoke& b = *sim.jobs.occ(a.occ).bespoke(sim.econ.gear()[(size_t)c.gear]);
  std::vector<Ware> takes;
  bool all = true;
  for (auto& i : b.inputs) {
    const float parts = Sim::daysIn(a, i);  // enough for so many of them
    if (parts + 1e-3f >= (float)c.qty) {
      float left = (float)c.qty;
      auto take = [&](int res, float q) {
        const float n = std::min(left, Sim::stored(a, res) / q);
        if (n > 0) takes.push_back({res, n * q}), left -= n;
      };
      take(i.res, i.qty);
      for (auto& [res, q] : i.instead) take(res, q);
      continue;
    }
    all = false;
    if (std::any_of(sim.orders.begin(), sim.orders.end(), [&](const Order& o) { return o.buyer == c.maker && !o.forShop; })) continue;  // one errand at a time
    float own = 0;  // their own trade goes on meanwhile, and a day of it must not eat into what is kept for the order
    for (auto& x : sim.jobs.occ(a.occ).inputs)
      if (x.res == i.res) own = x.qty / i.qty;
    sim.sendFor(a, i, (float)c.qty - parts + own);
  }
  if (!all) return;
  for (auto& w : takes) Sim::stow(a, w.res, -w.qty);
  a.bespoke = b.days * (float)c.qty;
  c.stage = Commission::Making;
}

// Every hour: what runs short is bought or ordered.
void Outfitters::restock(Sim& sim) {
  for (size_t i = 0; i < commissions.size();) {
    Commission& c = commissions[i];
    Agent& a = sim.agents[(size_t)c.maker];
    const bool there = a.alive && a.person == c.makerWas;
    if (!there || !sim.jobs.occ(a.occ).bespoke(sim.econ.gear()[(size_t)c.gear]) || (c.stage == Commission::Gathering && sim.minute() - c.placed > rules.patience * Sim::kMinutesPerDay)) {
      if (there) {  // gives back what was paid ahead, as far as it goes
        const float back = std::clamp(a.coin, 0.f, c.ahead);
        a.coin -= back, shop.till += back, tally.paid -= back;
        a.bespoke = 0;
      }
      ++tally.givenUp, ++shop.shelves[(size_t)c.gear].unmade;
      commissions.erase(commissions.begin() + (std::ptrdiff_t)i);
      continue;
    }
    if (c.stage == Commission::Gathering) gather(sim, c);
    if (c.stage == Commission::Making && a.bespoke <= 0.f) c.stage = Commission::Ready, tally.made += c.qty;
    if (c.stage == Commission::Ready) {
      Order o;
      o.res = sim.econ.gear()[(size_t)c.gear], o.qty = (float)c.qty, o.coin = c.rest, o.seller = c.maker;
      if (send(sim, o)) {
        sim.world.settlements[(size_t)shop.town].supplyToday[(size_t)o.res] += o.qty;
        commissions.erase(commissions.begin() + (std::ptrdiff_t)i);
        continue;
      }
    }
    ++i;
  }
  if (shop.keeper < 0) return;
  const std::vector<int>& gear = sim.econ.gear();
  for (size_t k = 0; k < gear.size(); ++k) {
    const size_t g = (k + (size_t)(sim.minute() / 60)) % gear.size();  // nothing is always last in line for the coin
    const int lack = target(sim, (int)g) - (int)std::floor(shop.shelves[g].have + coming(sim, (int)g) + 0.01f);
    if (lack <= 0) continue;
    if (sim.econ.def(gear[g]).shopOnly) commission(sim, (int)g, lack);
    else if (!buyReady(sim, (int)g, lack) && sim.hour() == kFirstOrder) sim.world.settlements[(size_t)shop.town].demandToday[(size_t)gear[g]] += 1.f;
  }
}

// ============================================================ customers

// Who needs something from the shop, and has the time and the coin for it. Those who go out into the wilds come before they set off.
void Outfitters::invite(Sim& sim) {
  const std::vector<int>& wants = sim.econ.wants();
  const int h = sim.hour(), day = sim.day();
  std::vector<std::pair<size_t, float>> sold;  // index into Agent::wear, price
  for (size_t k = 0; k < wants.size(); ++k)
    if (sim.econ.def(wants[k]).shopOnly && sim.econ.gearIndex(wants[k]) >= 0) sold.push_back({k, price(sim, sim.econ.gearIndex(wants[k]))});
  for (Agent& a : sim.agents) {
    if (a.settlement != shop.town || (int)a.id == shop.keeper || !free(sim, a)) continue;
    const std::vector<int>& kit = sim.jobs.occ(a.occ).kit;
    const auto came = cameOn_.find(a.person);
    if (came != cameOn_.end() && day - came->second < kAgain) continue;
    bool lacks = false;
    for (int g : kit) lacks |= !carries(a, g) && a.coin - kFoodCoin >= price(sim, g);
    const bool working = sim.onDuty(a, h);
    if (lacks) {
      const Task* t = sim.taskOf(a);
      if (working && !(t && t->trip && h < 10)) continue;
    } else {
      if (working || h < 9) continue;
      for (auto& [k, price] : sold) lacks |= k < a.wear.size() && a.wear[k] == 0 && (a.coin - 5.f - 2.f * sim.materialsCost(a)) * 0.7f >= price;
      if (!lacks || hashFloat((int)a.id, day * 24 + h, 9504) > 0.3f) continue;
    }
    if (!sim.startMove(a, LOC_errand, shop.building)) continue;
    a.fetching = true;
    cameOn_[a.person] = day;
    visits.push_back({(int)a.id, a.person, sim.minute(), 0});
    ++tally.visits;
  }
}

void Outfitters::serve(Sim& sim, Agent& a) {
  const std::vector<int>&gear = sim.econ.gear(), &wants = sim.econ.wants();
  Settlement& town = sim.world.settlements[(size_t)shop.town];
  auto buy = [&](int g, float budget) {
    const int res = gear[(size_t)g];
    Shelf& s = shop.shelves[(size_t)g];
    const float price = this->price(sim, g);
    if (price > budget) return false;
    s.today += 1.f, town.demandToday[(size_t)res] += 1.f;
    if (s.have < 1.f) return ++s.missed, false;
    s.have -= 1.f, ++s.sold, ++tally.sold;
    a.coin -= price, shop.till += price, tally.takings += price;
    sim.sales.sold(sim, shop.keeper, shop.building, res, 1.f, price, Sales::Someone, a.person);
    return true;
  };
  if (a.kit.size() != gear.size()) a.kit.resize(gear.size(), 0);  // grown up or moved here since last night
  for (int g : sim.jobs.occ(a.occ).kit)
    if (!carries(a, g) && buy(g, a.coin - kFoodCoin)) a.kit[(size_t)g] = (uint8_t)kFull;
  for (size_t k = 0; k < wants.size() && k < a.wear.size(); ++k) {
    const ResourceDef& rd = sim.econ.def(wants[k]);
    const int g = sim.econ.gearIndex(wants[k]);
    if (!rd.shopOnly || g < 0 || a.wear[k] != 0 || (rd.larder > 0 && a.larder + rd.larder > sim.econ.larderCap)) continue;
    if (buy(g, (a.coin - 5.f - 2.f * sim.materialsCost(a)) * 0.7f)) a.wear[k] = 250, a.larder += rd.larder;
  }
}

void Outfitters::finish(Sim& sim, const Visit& v) {
  Agent& a = sim.agents[(size_t)v.who];
  if (a.person != v.was) return;
  if (a.moving && a.moveTo == LOC_errand) a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_none, a.activity = ACT_idle;
  if (a.loc == LOC_errand) a.loc = LOC_none, a.activity = ACT_idle;
  a.fetching = false;
}

void Outfitters::minute(Sim& sim) {
  if (shop.building < 0) return;
  const int32_t m = sim.minute();
  const int h = sim.hour();
  if (m % 60 == 30 && h >= kFirstOrder && h <= kLastOrder) restock(sim);
  if (m % 15 == 0 && open(sim)) invite(sim);
  for (size_t i = 0; i < visits.size();) {
    Visit& v = visits[i];
    Agent& a = sim.agents[(size_t)v.who];
    bool done = !a.alive || a.person != v.was || m < v.began || m - v.began > kLongest || a.inCombat || a.spell;  // or the clock was set
    if (!done && !a.moving) {
      if (a.loc != LOC_errand) sim.startMove(a, LOC_errand, shop.building);
      else if (!v.until) v.until = m + kServing;
      else if (m >= v.until) done = true, serve(sim, a);
    }
    if (!done) {
      ++i;
      continue;
    }
    finish(sim, v);
    visits.erase(visits.begin() + (std::ptrdiff_t)i);
  }
}

void Outfitters::settle(Sim& sim) {
  for (auto& v : visits) finish(sim, v);
  visits.clear();
}

// ============================================================ the night

void Outfitters::night(Sim& sim) {
  const std::vector<int>& gear = sim.econ.gear();
  for (Agent& a : sim.agents) {
    const std::vector<int>& kit = sim.jobs.occ(a.occ).kit;
    if (!a.alive || kit.empty()) continue;
    if (a.kit.size() != gear.size()) a.kit.resize(gear.size(), 0);
    if (const Task* t = sim.taskOf(a); t && t->trip && a.labour > 0.05f) {
      ++tally.trips;
      for (int g : kit)
        if (g != pack_) {  // the food goes meal by meal
          const float wear = kFull * std::min(1.f, a.labour) / sim.econ.def(gear[(size_t)g]).tripDays;
          use(a, g, wear + a.rng.f() - 0.5f);
        }
    }
    if (a.settlement == shop.town) continue;
    // in the other towns they buy what their market has
    Settlement& s = sim.world.settlements[a.settlement];
    for (int g : kit) {
      if (carries(a, g)) continue;
      const int res = gear[(size_t)g];
      const float price = sim.priceOf(a.settlement, res);
      if (a.kit[(size_t)g] != kAsked) a.kit[(size_t)g] = kAsked, s.demandToday[(size_t)res] += 1.f;
      if (a.coin - kFoodCoin < price || s.marketStock[(size_t)res] < 1.f) continue;
      s.marketStock[(size_t)res] -= 1.f, s.marketCoin += price, a.coin -= price;
      sim.sales.sold(sim, -1, Sales::stallFor(sim, a.settlement, res), res, 1.f, price, Sales::Someone, a.person);
      a.kit[(size_t)g] = (uint8_t)kFull;
    }
  }
  if (shop.building < 0) return;
  assign(sim);
  // a carter takes to the other towns what is asked for there
  for (auto& s : sim.world.settlements) {
    if (s.id == shop.town) continue;
    for (size_t g = 0; g < gear.size(); ++g) {
      const int res = gear[g];
      const ResourceDef& rd = sim.econ.def(res);
      if (!rd.shopOnly) continue;
      const float price = sim.priceOf(s.id, res);
      Shelf& shelf = shop.shelves[g];
      shelf.today += s.demandAvg[(size_t)res];  // whether any goes there today or not
      const int asks = (int)std::floor(15.f * s.demandAvg[(size_t)res] + 0.5f - s.marketStock[(size_t)res]);
      if (asks < 1 || price * 0.9f < shelf.cost) continue;  // not at a loss: the price there rises while they wait
      const int n = std::min({asks, (int)shelf.have, (int)(std::max(0.0, s.marketCoin) * 0.05 / price)});
      if (n < 1) continue;
      shelf.have -= (float)n, shelf.sold += n, tally.shipped += n;
      s.marketStock[(size_t)res] += (float)n;
      const float coin = (float)n * price * 0.9f;  // the stallkeeper lives from the rest
      s.marketCoin -= coin, shop.till += coin, tally.takings += coin;
      sim.sales.sold(sim, shop.keeper, shop.building, res, (float)n, coin, Sales::OtherTowns);
    }
  }
  float need = 20.f;  // coin for the next orders
  for (size_t g = 0; g < gear.size(); ++g) {
    Shelf& s = shop.shelves[g];
    s.asked += (s.today - s.asked) * 0.08f, s.today = 0;
    need += (float)target(sim, (int)g) * sim.econ.def(gear[g]).price * 0.5f;
  }
  if (shop.keeper >= 0) {
    Agent& k = sim.agents[(size_t)shop.keeper];
    const float pay = (float)std::max(0.0, std::min(shop.till * 0.2, (double)rules.wage + (double)rules.share * std::max(0.0, shop.till - need)));
    shop.till -= pay, k.coin += pay, k.earned += pay;
    const double rest = std::max(0.0, shop.till - need) * rules.guild;
    shop.till -= rest, sim.planning.purses[(size_t)shop.town * (size_t)sim.jobs.count() + k.job] += rest;
  }
}
