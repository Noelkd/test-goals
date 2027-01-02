// What makers make, keep, order, fetch and sell. Work itself is in Sim::doWork, shopping in Sim::doShop.
#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_set>

#include "sim/sim.h"

namespace {
constexpr float kMakerPrice = 0.95f;   // what one maker pays another, of the price in the market
constexpr float kBulkPrice = 0.75f;    // what a dealer pays a maker, who is rid of the whole lot at once
constexpr float kMarketPrice = 0.88f;   // what the market pays makers; the rest keeps the stalls, the porters and the town's tax
constexpr float kReorderDays = 1.f;    // days of materials left when more is ordered
constexpr float kOrderDays = 4.f;      // days of materials to have after that
constexpr float kUpkeepDays = 1.3f;     // the same for work that is not done every day, such as tarring a boat
constexpr float kDealerDays = 2.f;     // of trade that a dealer keeps in store
constexpr float kMarketDays = 20.f;    // days of demand the market keeps in stock
constexpr float kFreshDays = 0.6f;     // and of what goes off, for this part of the time that it keeps
constexpr float kAdvanceDays = 1.25f;  // of corn or flour, each evening, for the millers and the bakers
constexpr float kShortDays = 0.3f;     // of it left when they look for more themselves
constexpr float kSlateFirst = 0.1f;    // of a sale, beyond what the corn in it cost, that goes to what is left on their slate
constexpr float kOldStock = 0.5f;      // of what is too old, that is found and thrown away in a night
constexpr float kSoundCasks = 0.92f;   // of the barrels that come back, those that will hold another brew
constexpr float kFoodPlenty = 1.1f;    // of the granary target, up to which the market buys food
constexpr float kFoodCoin = 3.f;       // never spent on materials
constexpr float kSlateDays = 3.f;      // days of materials the market advances to somebody without coin; more for what has to soak
constexpr float kSideLeft = 0.25f;     // part of a day of finer work that is not worth a walk for more
constexpr float kFairPrice = 0.8f;     // of the usual price, below which nobody takes on finer work
constexpr float kSlateShare = 0.4f;    // of every sale, until that is paid off
constexpr double kIncomeMemory = 0.15;  // weight of the latest day in what a town expects to come in
constexpr double kSpendDays = 30;      // days over which it spends what it has beyond that
constexpr float kAlms = 3.f;           // coins at most, a night, for whoever has less
constexpr int kFirstOrder = 6, kLastOrder = 16;  // o'clock
constexpr int kLate = 180;             // minutes after which an order is taken as delivered

float dayWorth(const std::vector<Recipe::Item>& items, const Sim& sim, int town, int choice = 0) {
  float v = 0;
  for (auto& i : items) {
    const auto [res, qty] = i.choice(i.picks ? choice : 0);
    v += i.resold ? 0.f : qty * sim.priceOf(town, res);
  }
  return v;
}

// Of a material that decides what is made of it: the one that leaves them the most, of those that can be had.
int bestToMake(const Sim& sim, const Agent& a, const Recipe::Item& in, const std::function<float(int)>& toBeHad, float* qty) {
  int best = 0;
  float most = -1e30f;
  const Occupation& oc = sim.jobs.occ(a.occ);
  for (int k = 0; k < oc.choices; ++k) {
    const auto [res, q] = in.choice(k);
    if (toBeHad(res) < q * 0.5f) continue;
    float comes = 0;
    for (auto& o : oc.outputs) {
      const auto [made, n] = o.choice(o.picks ? k : 0);
      comes += n * sim.priceOf(a.settlement, made) / (1.f + 0.25f * Sim::stored(a, made) / n);  // what lies unsold is no use making more of
    }
    const float taste = 0.75f + 0.5f * hashFloat((int)a.id, res, 8103u + (uint32_t)(sim.day() / 5));
    if (const float left = comes * taste - q * sim.priceOf(a.settlement, res); left > most) most = left, best = k;
  }
  *qty = in.choice(best).second;
  return in.choice(best).first;
}

float marketDays(const ResourceDef& d) { return d.keeps > 0 ? std::min(kMarketDays, kFreshDays * d.keeps) : kMarketDays; }

// Whichever does for this material and is cheapest today, of those that can be had. Everybody has their own taste.
int cheapest(const Sim& sim, const Agent& a, const Recipe::Item& i, const std::function<float(int)>& toBeHad, float* qty) {
  if (i.picks) return bestToMake(sim, a, i, toBeHad, qty);
  *qty = i.qty;
  int best = i.res;
  float least = 1e30f;
  auto look = [&](int res, float q) {
    const float taste = 0.75f + 0.5f * hashFloat((int)a.id, res, 8103u + (uint32_t)(sim.day() / 5));
    if (const float c = q * sim.priceOf(a.settlement, res) * taste; c < least && toBeHad(res) >= q * 0.5f) least = c, best = res, *qty = q;
  };
  if (i.instead.empty()) return best;
  look(i.res, i.qty);
  for (auto& [res, q] : i.instead) look(res, q);
  return best;
}
}  // namespace

bool Sim::salaried(const Occupation& o) const {
  if (o.begs) return false;
  if (o.onCall > 0 || o.later == AT_patients) return true;  // paid to be there when they are wanted
  return jobs.at(o.guild).appointed || (o.outputs.empty() && !o.robs());
}

float Sim::fullWage(const Agent& a) const {
  return econ.postPay * jobs.at(a.job).baseWage * (0.7f + 0.3f * a.skill / 100.f) * (1.f + 0.12f * (float)a.rank) / 60.f;
}

float Sim::postWage(const Agent& a) const {
  const Settlement& s = world.settlements[a.settlement];
  return s.treasury > 0 ? fullWage(a) * s.payPart : 0.f;  // an empty chest pays nobody
}

void Sim::payWage(Agent& a) {
  Settlement& s = world.settlements[a.settlement];
  const float wage = postWage(a);
  a.coin += wage, s.treasury -= wage;
  s.wagesPaid += wage, s.wagesDue += fullWage(a);
}

// A town spends on wages what usually comes in, and a little of what it has beyond that. The taxes of a day arrive at
// night, so a day's income has to lie in the chest in the morning, and never more is promised than is there.
void Sim::budget(Settlement& s) const {
  if (s.incomeAvg < 0) s.incomeAvg = s.wagesDue;  // the first night, there is nothing to go by yet
  else s.incomeAvg = std::max(0.0, s.incomeAvg + kIncomeMemory * (s.treasury - s.treasuryWas + s.wagesPaid - s.incomeAvg));
  s.treasuryWas = s.treasury;
  const double can = std::clamp(s.incomeAvg + (s.treasury - s.incomeAvg) / kSpendDays, 0.0, std::max(0.0, s.treasury));
  s.payPart = s.wagesDue > 1e-6 ? (float)std::min(1.0, can / s.wagesDue) : 1.f;
  s.wagesDue = s.wagesPaid = 0;
}

float Sim::heldIn(const std::vector<Ware>& wares, int res) {
  for (auto& w : wares)
    if (w.res == res) return w.qty;
  return 0;
}

void Sim::stow(Agent& a, int res, float qty) {
  for (auto& w : a.store)
    if (w.res == res) {
      w.qty = std::max(0.f, w.qty + qty);
      return;
    }
  if (qty > 0) a.store.push_back({res, qty});
}

// Wizards bring home the herbs they work with, and sell only what is over.
float Sim::spare(const Agent& a, int res) const {
  const float have = stored(a, res);
  float keep = 0;
  for (auto& i : jobs.occ(a.occ).inputs) {
    if (i.resold || i.side) continue;
    if (i.res == res) keep += i.qty * kOrderDays;
    for (auto& [other, qty] : i.instead)
      if (other == res) keep += qty * kOrderDays;
  }
  return std::max(0.f, have - keep);
}

bool Sim::dealsIn(const Agent& a, int res) const {
  const Occupation& oc = jobs.occ(a.occ);
  return oc.imports && econ.def(res).import && std::any_of(oc.inputs.begin(), oc.inputs.end(), [&](const Recipe::Item& i) { return i.res == res && i.resold; });
}

std::vector<int> Sim::waresOf(const Agent& a) const {
  const Occupation& oc = jobs.occ(a.occ);
  std::vector<int> wares = oc.wares;
  if (oc.fences)  // whatever thieves have brought them
    for (auto& w : a.store)
      if (w.qty > 0.f && std::find(wares.begin(), wares.end(), w.res) == wares.end()) wares.push_back(w.res);
  return wares;
}

double Sim::coinOnIsland() const {
  double c = 0;
  for (auto& a : agents)
    c += a.coin;
  for (auto& s : world.settlements) c += s.marketCoin + s.treasury;
  for (auto& s : nobility.seats) c += s.coffer;
  for (auto& b : planning.banks) c += b.coin;
  for (double p : planning.purses) c += p;
  for (auto& k : planning.works) c += k.purse;
  for (auto& o : orders) c += o.fee + (o.picked ? 0.f : o.coin);
  for (auto& d : livestock.drives) c += d.fee + (d.picked ? 0.f : d.coin);
  for (PersonId p = 1; p <= families.count(); ++p) c += families.person(p).purse;
  for (auto& r : debts.rounds) c += r.coin;
  return c + outfitters.held() + gold.held() + elders.held() + fishery.held();
}

float Sim::materialsCost(const Agent& a) const {
  const Occupation& oc = jobs.occ(a.occ);
  if (salaried(oc)) return 0.f;
  float cost = dayWorth(materialsOf(a), *this, a.settlement);
  if (oc.assize)
    for (auto& i : oc.inputs)
      if (advances(oc, i.res)) cost -= i.qty * priceOf(a.settlement, i.res);
  return std::max(0.f, cost) * kMakerPrice;
}

float Sim::daysIn(const Agent& a, const Recipe::Item& i) {
  float d = stored(a, i.res) / i.qty;
  for (auto& [res, qty] : i.instead) d += stored(a, res) / qty;
  return d;
}

std::vector<Ware> Sim::storeOf(int building) const {
  std::vector<Ware> all;
  if (building >= 0 && building == outfitters.shop.building)
    for (size_t g = 0; g < outfitters.shop.shelves.size(); ++g)
      if (const float q = outfitters.shop.shelves[g].have; q > 0) all.push_back({econ.gear()[g], q});
  for (auto& a : agents) {
    if (!a.alive || a.storeB != building) continue;
    for (auto& w : a.store) {
      if (w.qty <= 0) continue;
      auto it = std::find_if(all.begin(), all.end(), [&](const Ware& x) { return x.res == w.res; });
      if (it == all.end()) all.push_back(w);
      else it->qty += w.qty;
    }
  }
  std::sort(all.begin(), all.end(), [](const Ware& x, const Ware& y) { return x.qty != y.qty ? x.qty > y.qty : x.res < y.res; });
  return all;
}

std::vector<Ware> Sim::pitsOf(int building) const {
  std::vector<Ware> all;
  for (auto& a : agents) {
    if (!a.alive || a.storeB != building) continue;
    for (auto& p : a.pits) {
      auto it = std::find_if(all.begin(), all.end(), [&](const Ware& x) { return x.res == p.res; });
      if (it == all.end()) all.push_back({p.res, p.qty});
      else it->qty += p.qty;
    }
  }
  return all;
}

void Sim::liftPits() {
  for (auto& a : agents) {
    if (a.pits.empty()) continue;
    for (auto& p : a.pits)
      if (p.ready <= day()) {
        stow(a, p.res, p.qty), world.settlements[a.settlement].supplyToday[(size_t)p.res] += p.qty;
        dayFoodProd_ += (double)p.qty * econ.def(p.res).foodValue();
      }
    a.pits.erase(std::remove_if(a.pits.begin(), a.pits.end(), [&](const Soaking& p) { return p.ready <= day(); }), a.pits.end());
  }
}

std::string Sim::storeText(const std::vector<Ware>& wares, size_t most) const {
  std::string s;
  size_t n = 0;
  for (auto& w : wares) {
    if (w.qty < 0.5f) continue;
    if (n++ == most) return s + "...";
    s += (s.empty() ? "" : ", ") + util::fmt("%.0f %s", w.qty, util::lower(econ.def(w.res).name).c_str());
  }
  return s;
}

std::vector<uint8_t> Sim::storeLevels() const {
  constexpr float kFull = 60.f;  // coins' worth for each who works there
  std::vector<float> worth(world.buildings.size(), 0.f);
  std::vector<int> keepers(world.buildings.size(), 0);
  for (auto& a : agents) {
    if (!a.alive || a.storeB < 0 || a.storeB >= (int)worth.size() || salaried(jobs.occ(a.occ))) continue;
    bool keeps = !materialsOf(a).empty();
    for (auto& o : jobs.occ(a.occ).outputs) keeps |= !econ.def(o.res).service;
    if (!keeps) continue;
    ++keepers[(size_t)a.storeB];
    for (auto& w : a.store) worth[(size_t)a.storeB] += w.qty * econ.def(w.res).price;
  }
  std::vector<uint8_t> level(worth.size(), 255);
  for (size_t i = 0; i < level.size(); ++i)
    if (keepers[i]) level[i] = (uint8_t)std::clamp((int)std::ceil(8.f * worth[i] / (kFull * (float)keepers[i]) - 0.2f), 0, 8);
  return level;
}

float Sim::onOffer(int town, int res) const {
  const size_t at = (size_t)town * (size_t)econ.count() + (size_t)res;
  return world.settlements[(size_t)town].marketStock[(size_t)res] + (at < shelves_.size() ? shelves_[at] : 0.f);
}

int Sim::townHall(int settlement) const {
  const int gov = jobs.index("government");
  const std::vector<int>& halls = world.settlements[(size_t)settlement].guildHall;
  return gov >= 0 && (size_t)gov < halls.size() ? halls[(size_t)gov] : -1;
}

const Order* Sim::orderFetchedBy(const Agent& a) const {
  if (a.fetching)
    for (auto& o : orders)
      if (o.runner == (int)a.id) return &o;
  return nullptr;
}

std::string Sim::lacks(const Agent& a) const {
  if (!a.shortOf) return {};
  for (auto& i : materialsOf(a))
    if (!i.resold && !i.side && daysIn(a, i) < 0.05f) return util::lower(econ.def(i.res).name);
  return {};
}

std::string Sim::fetchText(const Agent& a) const {
  if (const Drive* d = livestock.driveOf(a)) {
    const std::string beasts = describe(d->kind, d->beasts, d->placed / kMinutesPerDay);
    if (d->kind == SK_horses) return (d->picked ? "leading " + beasts + " to the stables" : "fetching " + beasts + " from " + agents[(size_t)d->keeper].name);
    return d->stolen ? "driving off " + beasts + " that are not theirs" + (d->tags.ownedBy.empty() ? "" : ", but of " + d->tags.ownedBy) : d->picked ? "driving " + beasts + " to the butcher" : "fetching " + beasts + " from " + agents[(size_t)d->keeper].name;
  }
  if (const std::string s = dairy.workText(*this, a); !s.empty()) return s;
  if (const std::string s = rustlers.text(*this, a); !s.empty()) return s;
  if (const std::string s = thefts.text(*this, a); !s.empty()) return s;
  if (const std::string s = expeditions.text(*this, a); !s.empty()) return s;
  if (const std::string s = gold.text(*this, a); !s.empty()) return s;
  if (const std::string s = apprentices.text(*this, a); !s.empty()) return s;
  if (const std::string s = elders.text(*this, a); !s.empty()) return s;
  if (const std::string s = outfitters.text(*this, a); !s.empty()) return s;
  const Order* o = orderFetchedBy(a);
  if (!o) {
    const std::string wild = foraging.text(*this, a);
    if (!wild.empty()) return wild;
    const std::string round = debts.roundText(*this, a);
    return round.empty() ? contracts.visitText(*this, a) : round;
  }
  const std::string ware = util::lower(econ.def(o->res).name);
  if (o->horse) return o->picked ? "leading a new horse home" : "off to buy a horse" + (o->seller >= 0 ? " from " + agents[(size_t)o->seller].name : std::string());
  if (o->forShop && o->picked) return "carrying " + ware + (o->buyer == o->runner ? " back to the shop" : " to the adventurers' shop");
  if (!o->picked) return "fetching " + ware + (o->seller >= 0 ? " from " + agents[(size_t)o->seller].name : std::string(o->ship ? " from the ship" : " from the market"));
  return "carrying " + ware + (o->buyer == o->runner ? std::string(" back to work") : " to " + agents[(size_t)o->buyer].name);
}

// Goods are kept where the trade is carried on, or at home by those who work out of doors.
void Sim::placeStore(Agent& a) {
  if (a.hallDay) return;  // the workshop is still theirs
  const bool guest = a.workAt == AT_patients || a.workAt == AT_household || a.workAt == AT_hall;
  a.storeB = a.workB >= 0 && !guest ? a.workB : a.homeB;
}

// Everybody starts part-way through their work: some materials in, some wares not yet sold.
void Sim::stockWorkshops() {
  orders.clear();
  serviceCoin_.assign(world.settlements.size() * (size_t)econ.count(), 0.0);
  shelves_.assign(serviceCoin_.size(), 0.f);
  for (auto& a : agents) {
    placeStore(a);
    const Occupation& oc = jobs.occ(a.occ);
    if (salaried(oc)) continue;
    const int choice = (int)(hash2((int)a.id, 0, 8104) % (uint32_t)oc.choices);
    for (auto& i : inputsOf(a))
      if (const auto [res, qty] = i.choice(i.picks ? choice : 0); true) stow(a, res, qty * (1.f + 3.f * hashFloat((int)a.id, i.res, 8101)));
    for (auto& o : oc.outputs)
      if (!econ.def(o.res).service && o.res != econ.livestock && o.res != econ.coinage && !o.resold && econ.def(o.res).inSeason(month())) {
        const auto [res, qty] = o.choice(o.picks ? choice : 0);
        stow(a, res, qty * 2.f * hashFloat((int)a.id, res, 8102));
        for (int d = 1; d <= oc.soakDays && o.soaks; ++d) a.pits.push_back({o.res, o.qty * 0.8f, day() + d});
      }
  }
}

// ============================================================ orders

bool Sim::freeToFetch(const Agent& a, int32_t m) const {
  return a.alive && !a.fetching && !a.onStage && a.listening < 0 && !a.moving && !a.inCombat && !a.spell && !a.aboard && a.boat < 0 && !a.patrolDuty && a.travelPhase == 0 && a.busyUntil <= m && a.loc == LOC_work &&
         inShift(a, (m / 60) % 24) && !feuds.prisoner(a);
}

void Sim::placeOrders(int32_t m) {
  const int h = (m / 60) % 24;
  const size_t S = world.settlements.size(), R = (size_t)econ.count();
  for (auto& a : agents) placeStore(a);
  if (h < kFirstOrder || h > kLastOrder) return;
  std::vector<std::vector<int>> sellers(S * R), porters(S);
  const int milk = econ.index("milk");
  auto free = [&](const Agent& a) { return freeToFetch(a, m); };
  for (auto& a : agents) {
    if (!a.alive) continue;
    const Occupation& oc = jobs.occ(a.occ);
    if (salaried(oc) || oc.dairy == DW_delivers) continue;  // the milkman's can is for his customers
    bool carries = false;
    for (auto& o : oc.outputs) carries |= o.res == econ.haulage;
    for (int r : oc.wares)
      if (!econ.def(r).service && spare(a, r) > 0.05f) sellers[a.settlement * R + (size_t)r].push_back((int)a.id);
    if (carries && free(a)) porters[a.settlement].push_back((int)a.id);
  }
  std::unordered_set<uint64_t> open;
  auto key = [&](const Agent& a, int res) { return (uint64_t)a.id * R + (uint64_t)res; };
  for (auto& o : orders) open.insert(key(agents[(size_t)o.buyer], o.res));

  const size_t n = agents.size(), start = n ? (size_t)(hash64((uint64_t)m) % n) : 0;  // nobody is always first in line
  for (size_t k = 0; k < n; ++k) {
    Agent& a = agents[(start + k) % n];
    const Occupation& oc = jobs.occ(a.occ);
    const std::vector<Recipe::Item>&inputs = materialsOf(a), &outputs = outputsOf(a);
    const bool pours = taverns.runs(a);  // and sells them by the mug
    if (!a.alive || a.spell || inputs.empty() || salaried(oc) || a.storeB < 0 || !inShift(a, h)) continue;
    const int sid = a.settlement;
    Settlement& s = world.settlements[(size_t)sid];
    const bool upkeep = outputs.empty() && !oc.outputs.empty();  // today's work earns nothing: it is paid for out of what they make on other days
    // nobody buys materials only to lose coin on them
    auto pays = [&](int choice) { return dayWorth(upkeep ? oc.outputs : outputs, *this, sid, choice) * kMarketPrice >= dayWorth(inputs, *this, sid, choice) * kMakerPrice; };
    bool worthIt = oc.loot > 0 || pours || oc.assize;
    for (int k = 0; k < oc.choices && !worthIt; ++k) worthIt = pays(k);
    if (!worthIt) continue;
    float day = materialsCost(a);
    for (auto& i : inputs)
      if (i.resold && !econ.def(i.res).import) day += i.qty * priceOf(sid, i.res) * kBulkPrice;
    if (a.coin < kFoodCoin + day) {  // the guild sees to it that nobody is idle for want of a few coins
      double& purse = planning.purses[(size_t)sid * (size_t)jobs.count() + a.job];
      const float gift = (float)std::min<double>(kFoodCoin + day - a.coin, purse);
      if (gift > 0) purse -= gift, a.coin += gift;
      // or the stallkeepers advance the materials, and take it back out of what is made of them
      const float slate = (float)std::min<double>({(double)(kFoodCoin + day - a.coin), (double)((kSlateDays + (float)oc.soakDays) * day - a.slate), std::max(0.0, s.marketCoin) * 0.05});
      if (slate > 0) s.marketCoin -= slate, a.coin += slate, a.slate += slate;
    }
    int lacking = 0;
    auto coming = [&](const Recipe::Item& i) { return open.count(key(a, i.res)) || std::any_of(i.instead.begin(), i.instead.end(), [&](auto& o) { return open.count(key(a, o.first)); }); };
    // of the materials for finer work there is enough for a day, and no more is bought before that is sold, at a fair price
    bool sold = true;
    for (auto& o : oc.sideOut) sold &= stored(a, o.res) < o.qty * 0.5f && priceOf(sid, o.res) >= econ.def(o.res).price * kFairPrice;
    auto perDay = [&](const Recipe::Item& i) {
      for (auto& x : oc.sideIn)
        if (i.side && x.res == i.res) return x.qty;
      return i.qty;
    };
    auto enough = [&](const Recipe::Item& i) { return i.side ? !sold || stored(a, i.res) >= perDay(i) * kSideLeft : daysIn(a, i) >= (advances(oc, i.res) ? kShortDays : kReorderDays); };
    auto elsewhere = [&](const Recipe::Item& i) { return i.res == econ.livestock || i.res == econ.horses || (i.resold && econ.def(i.res).import); };  // see placeDrives, Stables, and Harbour
    for (auto& i : inputs) lacking += !elsewhere(i) && !enough(i) && !coming(i);
    for (auto& wanted : inputs) {
      if (elsewhere(wanted)) continue;
      if (enough(wanted) || coming(wanted)) continue;
      Recipe::Item i = wanted;  // or what does as well
      i.res = cheapest(*this, a, wanted, [&](int r) {
        float most = s.marketStock[(size_t)r];
        for (int c : sellers[(size_t)sid * R + (size_t)r])
          if (c != (int)a.id) most = std::max(most, spare(agents[(size_t)c], r));
        return most;
      }, &i.qty);
      if (i.side) i.qty = perDay(wanted);
      const float have = i.side ? stored(a, i.res) : daysIn(a, wanted) * i.qty;
      const float budget = (a.coin - kFoodCoin) / (float)std::max(1, lacking--);
      const float list = priceOf(sid, i.res);
      const float want = std::min(i.qty * (i.side ? 1.f : i.resold ? kDealerDays : upkeep ? kUpkeepDays : advances(oc, i.res) ? 2.f * kShortDays : kOrderDays) - have, budget / (i.resold ? list * kBulkPrice : list));
      if (want < i.qty * 0.2f) continue;
      const ResourceDef& rd = econ.def(i.res);
      float& shelf = s.marketStock[(size_t)i.res];
      if (rd.food && !oc.assize && foodDays(sid) < world.params.initialFoodDays * 0.3f) continue;  // the town eats before it brews
      if (rd.service) {  // done on the spot
        const float q = std::min(want, shelf);
        shelf -= q, a.coin -= q * list, a.earned -= q * list, s.marketCoin += q * list;
        serviceCoin_[(size_t)sid * R + (size_t)i.res] += q * list;
        stow(a, i.res, q);
        continue;
      }
      // the nearest maker who can fill at least half of it, else whoever has most; milk does not keep, so it comes from the fullest pails
      const Building& home = world.buildings[(size_t)a.storeB];
      int from = -1;
      std::vector<int> said;  // who bears them a grudge and has said no: they ask the next
      while (true) {
        float bestD = 1e30f, most = 0;
        bool half = false;
        from = -1;
        for (int c : sellers[(size_t)sid * R + (size_t)i.res]) {
          const Agent& o = agents[(size_t)c];
          const float q = spare(o, i.res);
          if (c == (int)a.id || o.storeB < 0 || q <= 0.05f || std::find(said.begin(), said.end(), c) != said.end()) continue;
          if (i.resold && std::any_of(jobs.occ(o.occ).inputs.begin(), jobs.occ(o.occ).inputs.end(), [&](auto& x) { return x.resold && x.res == i.res; })) continue;  // not from another dealer
          const Building& b = world.buildings[(size_t)o.storeB];
          const float d = dist2({b.x, b.y}, {home.x, home.y});
          if (i.res == milk ? q > most : q >= want * 0.5f ? (!half || d < bestD) : (!half && q > most)) from = c, half = q >= want * 0.5f, bestD = d, most = q;
        }
        if (!half && shelf > most) from = -1;
        if (from < 0 || !grudges.refuses(agents[(size_t)from].person, a.person, Grudges::Goods)) break;
        said.push_back(from);
      }
      if (i.resold && from < 0) {  // there is nothing to be made on what is on the stalls already
        grudges.tally.without += !said.empty();
        continue;
      }
      Order o;
      o.town = sid, o.buyer = (int)a.id, o.buyerWas = a.person, o.res = i.res, o.placed = m, o.to = a.storeB;
      if (from >= 0) {
        const Agent& b = agents[(size_t)from];
        o.seller = from, o.sellerWas = b.person, o.from = b.storeB;
        o.qty = std::min(want, spare(b, i.res)), o.coin = o.qty * list * (i.resold ? kBulkPrice : kMakerPrice);
      } else {
        o.qty = std::min(want, shelf), o.coin = o.qty * list;
        if (!s.marketStalls.empty()) {
          o.from = s.marketStalls[(size_t)i.res % s.marketStalls.size()];
          for (int b : s.marketStalls)
            if (world.buildings[(size_t)b].stallRes == i.res) o.from = b;
        }
      }
      if (o.qty < i.qty * (i.side ? kSideLeft : 0.1f)) {
        grudges.tally.without += !said.empty();
        continue;
      }
      if (o.from >= 0 && o.from != o.to) {
        std::vector<int>& idle = porters[(size_t)sid];
        const float fee = std::min(1.f, 0.2f + 0.05f * o.coin);
        size_t best = idle.size();
        if (a.coin >= o.coin + fee + kFoodCoin) {
          const Building& b = world.buildings[(size_t)o.from];
          std::vector<size_t> no;
          do {  // the nearest porter who will do it for them
            best = idle.size();
            for (size_t q = 0; q < idle.size(); ++q) {
              if (std::find(no.begin(), no.end(), q) != no.end()) continue;
              const Agent& x = agents[(size_t)idle[q]];
              if (best == idle.size() || dist2({x.x, x.y}, {b.x, b.y}) < dist2({agents[(size_t)idle[best]].x, agents[(size_t)idle[best]].y}, {b.x, b.y})) best = q;
            }
            if (best < idle.size()) no.push_back(best);
          } while (best < idle.size() && grudges.refuses(agents[(size_t)idle[best]].person, a.person, Grudges::Carrying));
        }
        if (best < idle.size()) {
          o.runner = idle[best], o.fee = fee;
          idle.erase(idle.begin() + (std::ptrdiff_t)best);
        } else if (free(a)) {
          o.runner = (int)a.id;
        } else {
          continue;  // nobody to send; again in an hour
        }
      }
      a.coin -= o.coin + o.fee, a.earned -= (advances(oc, i.res) ? 0.f : o.coin) + o.fee;  // that comes off when the bread is sold
      if (o.seller >= 0) stow(agents[(size_t)o.seller], o.res, -o.qty);
      else shelf -= o.qty;
      open.insert(key(a, i.res));
      ++dayOrders_;
      if (o.runner < 0) {  // from the next bench
        if (o.seller >= 0) haggle(a, agents[(size_t)o.seller], m + 3);
        pickUp(o);
        deliver(o);
        continue;
      }
      agents[(size_t)o.runner].fetching = true;
      orders.push_back(o);
    }
  }
}

// Somebody walks over for so many days' worth of a material they need for an order (sim/outfitters.h): to the nearest maker
// who has it, else to whoever has most, or to the market.
bool Sim::sendFor(Agent& a, const Recipe::Item& wanted, float days) {
  if (!freeToFetch(a, minute_) || a.storeB < 0) return false;
  Recipe::Item i = wanted;
  const size_t sid = a.settlement;
  Settlement& s = world.settlements[sid];
  auto sells = [&](const Agent& o, int res) {
    const Occupation& oc = jobs.occ(o.occ);
    return o.alive && o.settlement == sid && o.id != a.id && o.storeB >= 0 && !salaried(oc) && spare(o, res) > 0.05f && std::find(oc.wares.begin(), oc.wares.end(), res) != oc.wares.end();
  };
  i.res = cheapest(*this, a, wanted, [&](int r) {
    float most = s.marketStock[(size_t)r];
    for (const Agent& o : agents)
      if (sells(o, r)) most = std::max(most, spare(o, r));
    return most;
  }, &i.qty);
  const float price = priceOf((int)sid, i.res), want = std::min(i.qty * days, (a.coin - 1.f) / price);
  if (want < 0.02f) return false;
  const Building& home = world.buildings[(size_t)a.storeB];
  Agent* from = nullptr;
  float bestD = 1e30f, most = 0;
  bool enough = false;
  for (Agent& o : agents) {
    if (!sells(o, i.res) || grudges.bears(o.person, a.person)) continue;
    const float q = spare(o, i.res);
    const Building& b = world.buildings[(size_t)o.storeB];
    const float d = dist2({b.x, b.y}, {home.x, home.y});
    if (q >= want ? !enough || d < bestD : !enough && q > most) from = &o, enough = q >= want, bestD = d, most = q;
  }
  float& shelf = s.marketStock[(size_t)i.res];
  if (!enough && shelf > most) from = nullptr;
  Order o;
  o.town = (int)sid, o.buyer = o.runner = (int)a.id, o.buyerWas = a.person, o.res = i.res, o.placed = minute_, o.to = a.storeB;
  if (from) {
    o.seller = (int)from->id, o.sellerWas = from->person, o.from = from->storeB;
    o.qty = std::min(want, spare(*from, i.res)), o.coin = o.qty * price * kMakerPrice;
  } else {
    o.qty = std::min(want, shelf), o.coin = o.qty * price;
    if (!s.marketStalls.empty()) o.from = s.marketStalls[(size_t)i.res % s.marketStalls.size()];
  }
  if (o.qty < std::min(want, 0.02f) * 0.5f || o.from < 0) {
    if (hour() == 12) s.demandToday[(size_t)i.res] += want;  // so that somebody brings it to the market
    return false;
  }
  a.coin -= o.coin, a.earned -= o.coin;
  if (from) stow(*from, o.res, -o.qty);
  else shelf -= o.qty;
  ++dayOrders_;
  if (o.from == o.to) {  // from the next bench
    pickUp(o), deliver(o);
    return true;
  }
  a.fetching = true;
  orders.push_back(o);
  return true;
}

void Sim::paySlate(Agent& a, float coin) {
  const float pay = std::clamp(coin, 0.f, a.slate);
  a.coin -= pay, a.slate -= pay;
  world.settlements[a.settlement].marketCoin += pay;
}

// Whoever sells what came by ship has mostly the coin of others in the till: what it cost at the dock comes off the slate first.
void Sim::takeFor(Agent& a, int res, float coin) {
  const bool import = dealsIn(a, res);
  const float cost = econ.landed(res) / kMarketPrice;
  a.coin += coin, a.earned += import ? coin * (1.f - cost) : coin;
  paySlate(a, coin * (import ? cost : kSlateShare));
}

void Sim::pickUp(Order& o) {
  o.picked = true;
  if (o.ship) return harbour.earn(o.coin, econ.def(o.res).untaxed);
  if (o.seller < 0) {
    world.settlements[(size_t)o.town].marketCoin += o.coin;
    sales.sold(*this, -1, o.from, o.res, o.qty, o.coin, Sales::Someone, o.buyerWas);
    return;
  }
  Agent& s = agents[(size_t)o.seller];
  dayMakerSales_ += o.coin;
  sales.sold(*this, (int)s.id, o.from, o.res, o.qty, o.coin, Sales::Someone, o.buyerWas);
  if (s.person == o.sellerWas) takeFor(s, o.res, o.coin);
  else world.settlements[(size_t)o.town].treasury += o.coin;  // the seller is gone and the estate settled
}

void Sim::deliver(Order& o) {
  Agent& b = agents[(size_t)o.buyer];
  if (o.forShop) outfitters.receive(*this, o);
  const std::vector<Recipe::Item>& needs = materialsOf(b);
  const bool uses = jobs.occ(b.occ).uses(o.res) || std::any_of(needs.begin(), needs.end(), [&](auto& i) { return i.res == o.res; });
  if (o.horse) stables.handOver(*this, o);
  else if (o.forShop) {}
  else if (b.alive && b.person == o.buyerWas && uses) stow(b, o.res, o.qty);
  else world.settlements[(size_t)o.town].marketStock[(size_t)o.res] += o.qty;
  if (o.runner >= 0) {
    Agent& r = agents[(size_t)o.runner];
    r.coin += o.fee, r.earned += o.fee;
    if (r.fetching && r.loc == LOC_errand) r.loc = LOC_none, r.activity = ACT_idle;  // back to work from here
    r.fetching = false;
  }
}

void Sim::haggle(const Agent& a, const Agent& b, int32_t until) {
  if (a.id == b.id || !a.alive || !b.alive || a.moving || b.moving || a.locBuilding < 0 || a.locBuilding != b.locBuilding || b.activity == ACT_sleep || a.chatUntil > minute_ || b.chatUntil > minute_) return;
  if (!grudges.between(a.person, b.person)) grudges.talk(*this, a, b, until, true);
}

// Every minute: whoever is out for materials walks to the shop, picks them up, and brings them home.
void Sim::runOrders(int32_t m) {
  for (size_t k = 0; k < orders.size();) {
    Order& o = orders[k];
    Agent& r = agents[(size_t)o.runner];
    bool done = !r.alive || m - o.placed > kLate || m < o.placed;  // or the clock was set back
    if (!done && !r.inCombat && !r.spell && !r.moving) {
      const int at = o.picked ? o.to : o.from;
      if (r.loc == LOC_errand && r.locBuilding == at) {
        if (o.waitUntil == 0) {
          o.waitUntil = m + (o.picked ? 2 : 5);  // a word at the counter, and the loading
          if (o.picked) haggle(r, agents[(size_t)o.buyer], o.waitUntil);  // about the porter's fee
          else if (o.seller >= 0 && o.buyer == o.runner) haggle(r, agents[(size_t)o.seller], o.waitUntil);
        }
        if (m >= o.waitUntil) {
          if (o.picked) done = true;
          else pickUp(o), o.waitUntil = 0;
        }
      } else {
        if (r.loc == LOC_errand) r.loc = LOC_none;
        r.busyUntil = m;
        startMove(r, LOC_errand, at);
      }
    }
    if (done) {
      if (!o.picked) pickUp(o);
      if (r.moving && r.moveTo == LOC_errand) r.moving = false, r.path.clear(), r.pathIdx = 0, r.loc = LOC_none, r.activity = ACT_idle;
      deliver(o);
      orders.erase(orders.begin() + (std::ptrdiff_t)k);
    } else {
      ++k;
    }
  }
}

void Sim::settleOrders() {
  for (auto& o : orders) {
    if (!o.picked) pickUp(o);
    Agent& r = agents[(size_t)o.runner];
    if (r.moving && r.moveTo == LOC_errand) r.moving = false, r.path.clear(), r.pathIdx = 0, r.loc = LOC_none, r.activity = ACT_idle;
    deliver(o);
  }
  orders.clear();
}

// ============================================================ the night

// Whoever gives up a trade, moves away or dies leaves nothing behind: the market takes it, for what it can pay.
void Sim::sellUp(Agent& a) {
  Settlement& s = world.settlements[a.settlement];
  for (auto& p : a.pits) stow(a, p.res, p.qty);  // somebody else sees to what is still in the pits
  a.pits.clear();
  for (auto& w : a.store) {
    const double worth = std::min((double)w.qty * priceOf(a.settlement, w.res) * kMarketPrice, std::max(0.0, s.marketCoin) * 0.05);
    s.marketStock[(size_t)w.res] += w.qty;
    s.marketCoin -= worth, a.coin += (float)worth;
    paySlate(a, (float)worth);
  }
  paySlate(a, std::max(0.f, a.coin - kFoodCoin));
  a.slate = 0;  // the rest is the stallkeepers' loss
  a.store.clear();
}

// Before the makers come, the stallkeepers go through what is there. What came first is sold first, so what has been lying there
// longer than it keeps is what is more than the customers of so many days; makers, too, are left with what nobody buys in time.
void Sim::spoil() {
  larderTally.spoiltToday = 0;
  larderTally.spoiltOf.resize((size_t)econ.count(), 0.0);
  auto lose = [&](int res, float have, float aDay) {
    const ResourceDef& d = econ.def(res);
    const float q = std::max(0.f, have - aDay * d.keeps) * kOldStock;
    larderTally.spoiltOf[(size_t)res] += q, larderTally.spoiltToday += q * d.foodValue();
    return q;
  };
  for (auto& s : world.settlements)
    for (int r = 0; r < econ.count(); ++r)
      if (const ResourceDef& d = econ.def(r); d.keeps > 0) {
        // of food, by what the town eats in an ordinary week: otherwise a dear one is bought less, rots for it and gets dearer still
        const float usual = d.food ? econ.dietShare(r) * (float)s.population / d.nutrition : 0.f;
        s.marketStock[(size_t)r] -= lose(r, s.marketStock[(size_t)r], std::max(usual, s.demandAvg[(size_t)r]));
      }
  for (auto& a : agents) {
    if (!a.alive) continue;
    const Occupation& oc = jobs.occ(a.occ);
    for (auto& w : a.store) {
      if (econ.def(w.res).keeps <= 0 || w.qty <= 0.01f) continue;
      float aDay = 0;
      auto look = [&](const std::vector<Recipe::Item>& items) {
        for (auto& i : items) {
          if (i.res == w.res) aDay = std::max(aDay, i.qty);
          for (auto& [res, qty] : i.instead)
            if (res == w.res) aDay = std::max(aDay, qty);
        }
      };
      look(oc.inputs), look(oc.outputs);
      for (auto& t : oc.tasks) look(t.inputs), look(t.outputs);
      if (taverns.runs(a)) look(materialsOf(a));
      if (aDay > 0) w.qty -= lose(w.res, w.qty, aDay);  // others have it for an order
    }
  }
  larderTally.spoilt += larderTally.spoiltToday;
}

// A miller has no coin for a whole day's corn of a town, nor a baker for the flour. The stallkeepers bring it round in the
// evening, and it comes off the price of the flour and the bread the next.
void Sim::advanceCorn() {
  const size_t R = (size_t)econ.count();
  struct Need { Agent* a; int res; float qty; };
  std::vector<std::vector<Need>> needs(world.settlements.size());
  std::vector<float> asked(world.settlements.size() * R, 0.f);
  for (auto& a : agents) {
    const Occupation& oc = jobs.occ(a.occ);
    if (!a.alive || !oc.assize || a.storeB < 0 || a.travelPhase != 0 || feuds.prisoner(a)) continue;
    const float unsold = stored(a, oc.outputs[0].res) / oc.outputs[0].qty;  // days of work
    for (auto& i : oc.inputs) {
      if (!advances(oc, i.res)) continue;
      const float q = (kAdvanceDays - std::max(0.f, unsold - 1.f)) * i.qty - stored(a, i.res);
      if (q > 0.05f) needs[a.settlement].push_back({&a, i.res, q}), asked[a.settlement * R + (size_t)i.res] += q;
    }
  }
  for (auto& s : world.settlements) {
    const std::vector<float> shelf(s.marketStock);
    for (auto& n : needs[(size_t)s.id]) {
      const float q = n.qty * std::min(1.f, shelf[(size_t)n.res] / asked[(size_t)s.id * R + (size_t)n.res]);
      if (q <= 0.f) continue;
      s.marketStock[(size_t)n.res] = std::max(0.f, s.marketStock[(size_t)n.res] - q);
      stow(*n.a, n.res, q);
      n.a->slate += q * priceOf(s.id, n.res);
    }
  }
}

// The carters take the empty barrels along from the taverns and the houses. They belong to the brewers and the fish salters;
// what those have no room for is sold.
void Sim::returnBarrels() {
  if (econ.barrels < 0) return;
  const size_t S = world.settlements.size();
  std::vector<std::vector<std::pair<Agent*, float>>> makers(S);
  std::vector<float> room(S, 0.f);
  for (auto& a : agents) {
    const Occupation& oc = jobs.occ(a.occ);
    if (!a.alive || salaried(oc) || a.storeB < 0) continue;
    for (auto& i : oc.inputs)
      if (i.res == econ.barrels)
        if (const float q = i.qty * kOrderDays - stored(a, i.res); q > 0.f) makers[a.settlement].push_back({&a, q}), room[a.settlement] += q;
  }
  for (size_t t = 0; t < S; ++t) {
    Settlement& s = world.settlements[t];
    const float back = s.empties * kSoundCasks;
    larderTally.barrelsBack += back, larderTally.barrelsWorn += s.empties - back;
    const float part = room[t] > 0 ? std::min(1.f, back / room[t]) : 0.f;
    for (auto& [a, q] : makers[t]) stow(*a, econ.barrels, q * part);
    s.marketStock[(size_t)econ.barrels] += std::max(0.f, back - part * room[t]);
    s.empties = 0;
  }
}

// The evening after the market: the stallkeepers buy from the makers what they need to fill the shelves again, and
// those who sold their services share what was paid for them.
void Sim::sellToMarket() {
  const size_t S = world.settlements.size(), R = (size_t)econ.count();
  std::vector<std::vector<Agent*>> makers(S);
  std::unordered_map<int, std::vector<Agent*>> farms;
  for (auto& a : agents) {
    if (!a.alive || salaried(jobs.occ(a.occ))) continue;
    makers[a.settlement].push_back(&a);
    if (jobs.occ(a.occ).worksLand() && a.storeB >= 0) farms[a.storeB * 4096 + a.occ].push_back(&a);
  }
  // one threshes while another ploughs: the corn of a farm belongs to all its hands
  for (auto& [id, hands] : farms)
    for (auto& out : jobs.occ(hands[0]->occ).outputs) {
      float sum = 0;
      for (Agent* a : hands) sum += stored(*a, out.res);
      for (Agent* a : hands) stow(*a, out.res, sum / (float)hands.size() - stored(*a, out.res));
    }
  // a dealer takes to the stalls what a day's trade comes to; a maker everything
  auto item = [&](const Agent& a, int res) -> const Recipe::Item* {
    for (auto& o : outputsOf(a))
      if (o.res == res) return &o;
    return nullptr;
  };
  auto servedBy = [&](const Agent& a, int res) {
    const Recipe::Item* o = item(a, res);
    return o ? o->qty * a.offered : 0.f;
  };
  auto forTheStalls = [&](const Agent& a, int res) {
    const Recipe::Item* o = item(a, res);
    return o && o->resold ? std::min(stored(a, res), o->qty * a.offered) : spare(a, res);
  };
  std::vector<float> offered(S * R, 0.f), served(S * R, 0.f);
  for (size_t t = 0; t < S; ++t)
    for (Agent* a : makers[t])
      for (int r : waresOf(*a))
        if (econ.def(r).service) served[t * R + (size_t)r] += servedBy(*a, r);
        else offered[t * R + (size_t)r] += forTheStalls(*a, r);
  // what the island as a whole is short of, a town with more than it needs sends abroad
  std::vector<float> abroad(R, 0.f), offeredAll(R, 0.f);
  for (size_t r = 0; r < R; ++r) {
    if (econ.def((int)r).service) continue;
    for (size_t t = 0; t < S; ++t) {
      const Settlement& s = world.settlements[t];
      const float target = econ.def((int)r).food ? kFoodPlenty * foodTarget(s, (int)r) : marketDays(econ.def((int)r)) * s.demandAvg[r];
      abroad[r] += std::max(-target * 0.2f, target - s.marketStock[r] - offered[t * R + r]);
      offeredAll[r] += offered[t * R + r];
    }
  }
  // of what the town's bread is worth, the part that the corn in it has cost: for that the stallkeepers ask nothing
  auto cornIn = [&](const Occupation& oc, size_t town) {
    float in = 0, out = 0;
    for (auto& i : oc.inputs)
      if (advances(oc, i.res)) in += i.qty * priceOf((int)town, i.res);
    for (auto& o : oc.outputs)
      if (econ.def(o.res).assize) out += o.qty * priceOf((int)town, o.res);
    return out > 0 ? std::min(0.95f, in / out) : 0.f;
  };
  for (size_t t = 0; t < S; ++t) {
    Settlement& s = world.settlements[t];
    // services first: they were paid for over the counter today
    std::vector<double> perUnit(R, 0.0);
    for (size_t r = 0; r < R; ++r) {
      double& due = serviceCoin_[t * R + r];
      if (due <= 0) continue;
      const double pay = std::min(due, std::max(0.0, s.marketCoin));
      s.marketCoin -= pay, due = 0;
      if (served[t * R + r] > 1e-4f) perUnit[r] = pay / served[t * R + r];
      else s.treasury += pay;  // done by people in the town's own pay
    }
    std::vector<float> part(R, 0.f);
    double cost = 0, foodCost = 0;
    for (size_t r = 0; r < R; ++r) {
      const float have = offered[t * R + r];
      if (have <= 1e-4f) continue;
      const float target = econ.def((int)r).food ? kFoodPlenty * foodTarget(s, (int)r) : marketDays(econ.def((int)r)) * s.demandAvg[r] + 1.f;
      const float out = abroad[r] > 0 ? abroad[r] * have / offeredAll[r] : 0.f;
      part[r] = std::clamp((target + out - s.marketStock[r]) / have, 0.f, 1.f);
      if (!econ.def((int)r).assize) (econ.def((int)r).food ? foodCost : cost) += (double)part[r] * have * priceOf((int)t, (int)r) * kMarketPrice;
    }
    // a market short of coin buys what people eat before anything else
    const double purse = std::max(0.0, s.marketCoin) * 0.9;
    const float canFood = foodCost > 0 ? (float)std::min(1.0, purse / foodCost) : 0.f;
    const float canRest = cost > 0 ? (float)std::min(1.0, std::max(0.0, purse - foodCost) / cost) : 0.f;
    for (Agent* a : makers[t]) {
      for (const int res : waresOf(*a)) {
        const size_t r = (size_t)res;
        float coin, q;
        if (const Occupation& oc = jobs.occ(a->occ); oc.assize && econ.def(res).assize) {  // what was advanced comes off at once, so it takes little coin
          const float corn = cornIn(oc, t);
          q = stored(*a, res) * part[r];
          coin = q * priceOf((int)t, res) * (corn + (1.f - corn) * kMarketPrice);
          const float owed = std::min(a->slate, coin * std::min(1.f, corn + kSlateFirst));
          coin = owed + std::min(coin - owed, (float)std::max(0.0, s.marketCoin));
          stow(*a, res, -q);
          s.marketStock[r] += q, s.marketCoin -= coin;
          a->coin += coin, a->earned += coin - q * priceOf((int)t, res) * corn;
          paySlate(*a, owed);
          sales.sold(*this, *a, res, q, coin, Sales::Stalls);
          dayMakerSales_ += coin;
          continue;
        }
        if (econ.def(res).service) {
          q = servedBy(*a, res), coin = (float)(perUnit[r] * q);
        } else {
          q = forTheStalls(*a, res) * part[r] * (econ.def(res).food ? canFood : canRest);
          coin = q * priceOf((int)t, res) * kMarketPrice;
          stow(*a, res, -q);
          s.marketStock[r] += q, s.marketCoin -= coin;
        }
        takeFor(*a, res, coin);
        sales.sold(*this, *a, res, q, coin, econ.def(res).service ? Sales::Townsfolk : Sales::Stalls);
        dayMakerSales_ += coin;
      }
    }
  }
  std::fill(shelves_.begin(), shelves_.end(), 0.f);
  for (size_t t = 0; t < S; ++t)
    for (Agent* a : makers[t])
      for (auto& w : a->store) shelves_[t * R + (size_t)w.res] += w.qty;
  if (outfitters.shop.town >= 0)
    for (size_t g = 0; g < outfitters.shop.shelves.size(); ++g)
      if (const int r = econ.gear()[g]; econ.def(r).shopOnly) shelves_[(size_t)outfitters.shop.town * R + (size_t)r] += outfitters.shop.shelves[g].have;
  if (econ.livestock >= 0)  // of the herds, what may be sold in the next fortnight or so
    for (auto& h : livestock.herds)
      shelves_[(size_t)h.town * R + (size_t)econ.livestock] += (float)livestock.forSale(h, day()) * stock(h.kind).units * 15.f / (float)Livestock::daysToSpread(dayOfYear());
  stables.onOffer(*this, shelves_);
  // the guild keeps its poorest members in bread
  for (size_t t = 0; t < S; ++t)
    for (Agent* a : makers[t]) {
      double& purse = planning.purses[t * (size_t)jobs.count() + a->job];
      if (a->coin >= 2.f || a->larder > 1.5f || purse <= 0) continue;
      const float gift = (float)std::min(purse, 2.5);
      purse -= gift, a->coin += gift;
    }
  // and a town with more in its chest than it needs gives alms
  for (size_t t = 0; t < S; ++t) {
    Settlement& s = world.settlements[t];
    std::vector<Agent*> poor;
    for (Agent* a : makers[t])
      if (a->coin < kAlms) poor.push_back(a);
    const double spare = (s.treasury - 1.5 * s.population) * 0.15;
    if (poor.empty() || spare <= 0) continue;
    const float each = (float)std::min<double>(kAlms, spare / (double)poor.size());
    for (Agent* a : poor) a->coin += each;
    s.treasury -= (double)each * (double)poor.size();
  }
  for (auto& a : agents) {
    a.income += (a.earned - a.income) * 0.12f;
    a.earned = a.offered = 0;
  }
}
