#include "sim/harbour.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "core/util.h"
#include "sim/sim.h"

namespace {
constexpr float kHalfPi = 1.57079633f;
constexpr int kSail = 150;             // minutes from where she comes into sight to her berth
constexpr int kTurn = 20;              // the last of them, to come alongside
constexpr int kSighted = 330;          // minute of the day: half past five
constexpr int kLastSighted = 9 * 60;   // she does not come in later than that
constexpr int kOpens = 8, kCloses = 15;  // o'clock; what the dealers have not fetched by then is sent to them
constexpr int kDark = 21, kLastRun = 23;   // when the smugglers come, and what they have not fetched by then is sent to them
constexpr int kStores = 9 * 60, kSails = 11 * 60;
constexpr float kShelves = 15.f;       // days of use at which a ware has its usual price (Sim::settlePrices)
constexpr float kKeep = 8.f;           // coins a dealer does not spend at the dock
constexpr double kAdvance = 0.35;      // of the coin in a town's tills, at most, for all its dealers together
constexpr double kRunAdvance = 0.03;   // and for its smugglers, if the dealers have left less than that
constexpr double kPerLoad = 25.0;      // coins' worth in a cart
constexpr float kCartPace = 50.f;      // metres a minute
constexpr double kMostOfShelf = 0.5;   // of a ware in the market that the ship may carry off
constexpr float kMendDays = 7.f;       // in which the mint makes up for what is missing
constexpr int kMugs = 5;               // each of the crew drinks in an evening
}  // namespace

void Harbour::found(Sim& sim) {
  const World& w = sim.world;
  *this = Harbour{};
  town = w.portIndex >= 0 ? w.portIndex : (w.settlements.empty() ? -1 : std::max(0, w.cityIndex));
  dueDay = sim.econ.ship.first;
  coinage = sim.coinOnIsland();
  stores_.assign((size_t)sim.econ.count(), 0.f);
  if (town < 0) return;
  const Settlement& s = w.settlements[(size_t)town];
  if (!s.isPort) return;  // she anchors out of sight, and boats bring everything in
  seaward = std::atan2(s.gateHint.y, s.gateHint.x);
  berth = s.dock;
  yaw = seaward + kHalfPi;
  float best = 1e30f;
  for (auto& b : w.buildings) {
    if (b.settlement != town) continue;
    if (const float d = dist2({b.x, b.y}, s.dock); b.structureId == "dock" && d < best) best = d, dock = b.id;
  }
  if (dock >= 0) {  // broadside on at the end of the pier
    const Building& b = w.buildings[(size_t)dock];
    if (const float pier = w.pierLength(b); pier > 0) berth = b.toWorld(0, b.d * 0.5f + pier + 4.2f), yaw = b.rot + kHalfPi;
  }
  // the clearest way out to sea
  float most = -1;
  for (int k = -6; k <= 6; ++k) {
    const float a = std::atan2(s.gateHint.y, s.gateHint.x) + 0.12f * (float)k;
    float d = 0;
    while (d < 1500.f && w.biomeAt(berth.x + std::cos(a) * (d + 25.f), berth.y + std::sin(a) * (d + 25.f)) == B_Sea) d += 25.f;
    if (d - 20.f * std::fabs((float)k) > most) most = d - 20.f * std::fabs((float)k), seaward = a, run = d;
  }
}

Harbour::Place Harbour::where(float minute) const {
  Place p{berth, yaw, stage != Away && run > 0, stage == Arriving || stage == Leaving};
  if (!p.here || stage == Moored) return p;
  const float gone = std::clamp(minute - (float)since, 0.f, (float)kSail);
  const float left = stage == Arriving ? (float)kSail - gone : gone;  // as if she sailed out, backwards or not
  const float ahead = std::max(0.f, left - (float)kTurn) / (float)(kSail - kTurn);
  const float way = stage == Arriving ? seaward + 2.f * kHalfPi : seaward;
  const float d = run * ahead * (0.35f + 0.65f * ahead);  // slower near the shore
  p.pos = {berth.x + std::cos(seaward) * d, berth.y + std::sin(seaward) * d};
  p.yaw = yaw + std::remainder(way - yaw, 4.f * kHalfPi) * std::clamp(left / (float)kTurn, 0.f, 1.f);
  return p;
}

bool Harbour::open(const Sim& sim) const {
  return stage == Moored && sim.minute() / Sim::kMinutesPerDay == since / Sim::kMinutesPerDay && sim.hour() >= kOpens && sim.hour() <= kCloses;
}

float Harbour::neededOf(const Sim& sim, int res) const {
  const size_t r = (size_t)res;
  double have = 0, use = 0;
  for (auto& s : sim.world.settlements) have += s.marketStock[r], use += s.demandAvg[r];
  for (auto& a : sim.agents)
    if (a.alive) have += Sim::stored(a, res);
  for (auto& l : loads)
    if (l.res == res) have += l.qty;
  return (float)std::max(0.0, use * (kShelves + 0.5f * (float)sim.econ.ship.every) - have);
}

std::string Harbour::news(const Sim& sim) const {
  if (town < 0 || (stage != Moored && stage != Arriving)) return {};
  return util::fmt("The spice ship is in at %s", sim.world.settlements[(size_t)town].name.c_str());
}

void Harbour::tell(Sim& sim, const std::string& text) {
  sim.logEvent(0, text);
  sim.tidings.push_back(text);
  if (sim.tidings.size() > 24) sim.tidings.erase(sim.tidings.begin());
}

void Harbour::minute(Sim& sim) {
  if (town < 0 || sim.econ.imports.empty()) return;
  const int32_t m = sim.minute();
  const int day = m / Sim::kMinutesPerDay, at = m % Sim::kMinutesPerDay, hour = at / 60;
  for (size_t k = 0; k < loads.size();) {
    if (m < loads[k].due && loads[k].due - m < 5 * Sim::kMinutesPerDay) {  // more: the clock was set back
      ++k;
      continue;
    }
    unload(sim, loads[k]);
    loads.erase(loads.begin() + (std::ptrdiff_t)k);
  }
  since = std::min(since, m);
  switch (stage) {
    case Away:
      if (day < dueDay || at < kSighted || at >= kLastSighted || sim.roughSea(day)) break;
      stage = Arriving, since = m;
      break;
    case Arriving:
      if (m - since >= kSail) moor(sim);
      break;
    case Moored: {
      const int nights = day - since / Sim::kMinutesPerDay;
      if (at % 60 == 0 && nights == 0 && hour >= kOpens && hour <= kCloses) sell(sim, hour == kCloses);
      if (at % 60 == 0 && nights == 0 && hour >= kDark && hour <= kLastRun) sell(sim, hour == kLastRun, true);
      if (at % 60 == 0 && hour >= 19 && hour <= 22) ashore(sim, hour);
      if (nights >= 1 && !wants.empty()) sell(sim, true), sell(sim, true, true);  // time has jumped
      if (nights >= 1 && at >= kStores && !provisioned_) provision(sim);
      if (nights >= 1 && at >= kSails && at < 17 * 60 && !sim.roughSea(day)) sail(sim);
    } break;
    case Leaving:
      if (m - since >= kSail) stage = Away, since = m;
      break;
  }
}

// She has come alongside: what the island needs is in the hold, and every dealer reckons what to take of it.
void Harbour::moor(Sim& sim) {
  stage = Moored, since = sim.minute();
  takings = undeclared = 0, provisioned_ = false, share_ = sim.econ.ship.profit;
  hold.clear(), wants.clear();
  credit_.clear();
  for (auto& s : sim.world.settlements) credit_.push_back(kAdvance * std::max(0.0, s.marketCoin));
  ++tally.visits;
  std::string cargo;
  for (int r : sim.econ.imports) {
    Hold h;
    double use = 0;
    for (auto& t : sim.world.settlements) use += t.demandAvg[(size_t)r];
    const float least = (float)use * 0.4f * (float)sim.econ.ship.every;  // she never comes empty, even to full shelves
    h.res = r, h.brought = h.left = std::floor(std::max(least, neededOf(sim, r)));
    if (h.brought < 1.f) continue;
    double mul = 0, people = 0;
    for (auto& s : sim.world.settlements) mul += (double)s.priceMul[(size_t)r] * s.population, people += s.population;
    h.price = sim.econ.def(r).price * (float)(mul / std::max(1.0, people)) * sim.econ.landed(r);
    // those who have least left take most, so that all have the same to sell in the days to come
    std::vector<int> dealers;
    float all = h.left;
    for (auto& a : sim.agents)
      if (a.alive && sim.dealsIn(a, r)) dealers.push_back((int)a.id), all += Sim::stored(a, r);
    if (!dealers.empty()) {
      const float even = all / (float)dealers.size();
      float lacking = 0;
      for (int i : dealers) lacking += std::max(0.f, even - Sim::stored(sim.agents[(size_t)i], r));
      for (int i : dealers)
        if (const float q = std::max(0.f, even - Sim::stored(sim.agents[(size_t)i], r)) * h.left / std::max(1e-3f, lacking); q > 0.05f)
          wants.push_back({i, sim.agents[(size_t)i].person, r, q});
    }
    if (!sim.econ.def(r).untaxed) cargo += (cargo.empty() ? "" : ", ") + util::fmt("%.0f %s", h.brought, util::lower(sim.econ.def(r).name).c_str());
    hold.push_back(h);
  }
  tell(sim, "The spice ship has come in at " + sim.world.settlements[(size_t)town].name + (cargo.empty() ? "." : " with " + cargo + "."));
}

float Harbour::pay(Sim& sim, Agent& a, float cost) {
  const float own = std::clamp(a.coin - kKeep, 0.f, cost);
  double& credit = credit_[a.settlement];
  double& tills = sim.world.settlements[a.settlement].marketCoin;
  const float lent = (float)std::max(0.0, std::min({(double)(cost - own), credit, tills}));
  credit -= lent, tills -= lent;
  a.slate += lent;
  a.coin -= own;
  return own + lent;
}

// Every hour: dealers of the port who can get away walk down to the dock. In the end the rest is carted to whoever wants it.
// By night the same with what is untaxed, and the smugglers.
void Harbour::sell(Sim& sim, bool last, bool untaxed) {
  const int32_t m = sim.minute();
  if (untaxed)
    for (size_t t = 0; t < credit_.size(); ++t) credit_[t] = std::max(credit_[t], kRunAdvance * std::max(0.0, sim.world.settlements[t].marketCoin));
  const Settlement& port = sim.world.settlements[(size_t)town];
  double carted = 0;
  for (size_t k = 0; k < wants.size();) {
    const Want w = wants[k];
    if (sim.econ.def(w.res).untaxed != untaxed) {
      ++k;
      continue;
    }
    Agent& a = sim.agents[(size_t)w.who];
    const bool there = a.alive && a.person == w.was && sim.dealsIn(a, w.res);
    const bool comes = !last && there && dock >= 0 && a.settlement == town && a.storeB >= 0 && sim.freeToFetch(a, m);
    if (there && !last && !comes) {
      ++k;
      continue;
    }
    wants.erase(wants.begin() + (std::ptrdiff_t)k);
    if (!there) continue;
    Hold& h = *std::find_if(hold.begin(), hold.end(), [&](const Hold& x) { return x.res == w.res; });
    const float cost = std::min(w.qty, h.left) * h.price;
    if (cost <= 0.f) continue;
    const float paid = pay(sim, a, cost), qty = paid / h.price;
    h.left = std::max(0.f, h.left - qty);
    if (paid <= 0.f) continue;
    if (comes) {
      Order o;
      o.town = town, o.buyer = o.runner = w.who, o.buyerWas = w.was, o.res = w.res, o.qty = qty, o.coin = paid;
      o.from = dock, o.to = a.storeB, o.placed = m, o.ship = true;
      a.fetching = true;
      sim.orders.push_back(o);
      continue;
    }
    earn(paid, untaxed);
    if (a.settlement != town) carted += paid;
    const float way = dist(port.center, sim.world.settlements[a.settlement].center);
    loads.push_back({w.who, w.was, (int)a.settlement, w.res, qty, m + 60 + (int32_t)(way / kCartPace)});
  }
  if (last && !untaxed) {
    // what no dealer could take the stallkeepers of the port buy
    Settlement& s = sim.world.settlements[(size_t)town];
    for (Hold& h : hold) {
      if (sim.econ.def(h.res).untaxed) continue;
      const float paid = (float)std::min({(double)h.left * h.price, credit_[(size_t)town], std::max(0.0, s.marketCoin)});
      if (paid <= 0.f) continue;
      s.marketCoin -= paid, credit_[(size_t)town] -= paid, h.left = std::max(0.f, h.left - paid / h.price);
      earn(paid);
      loads.push_back({-1, kNoPerson, town, h.res, paid / h.price, m + 60});
    }
    if (sim.econ.haulage >= 0) sim.world.settlements[(size_t)town].demandToday[(size_t)sim.econ.haulage] += (float)(carted / kPerLoad);
  }
}

void Harbour::unload(Sim& sim, const Load& l) {
  if (l.who >= 0)
    if (Agent& a = sim.agents[(size_t)l.who]; a.alive && a.person == l.was && sim.dealsIn(a, l.res)) return Sim::stow(a, l.res, l.qty);
  sim.world.settlements[(size_t)l.town].marketStock[(size_t)l.res] += l.qty;
}

bool Harbour::carting(int to) const {
  return std::any_of(loads.begin(), loads.end(), [&](const Load& l) { return l.town == to && l.qty > 0.1f; });
}

Ware Harbour::pilfer(const Sim& sim, int to, float worth, int* owner) {
  Load* best = nullptr;  // the dearest load
  auto value = [&](const Load& l) { return l.qty * sim.priceOf(to, l.res); };
  for (Load& l : loads)
    if (l.town == to && l.qty > 0.1f && (!best || value(l) > value(*best))) best = &l;
  if (!best) return {};
  const float q = std::min(best->qty / 3.f, worth / sim.priceOf(to, best->res));
  best->qty -= q;
  if (owner) *owner = best->who >= 0 && sim.personOf(best->who) == best->was ? best->who : -1;
  return {best->res, q};
}

double Harbour::left() const { return std::max(0.0, purse - takings * (double)share_); }

// An evening in the taverns: ale by the mug, a hot meal and a bed.
void Harbour::ashore(Sim& sim, int hour) {
  Settlement& s = sim.world.settlements[(size_t)town];
  const int crew = sim.econ.ship.crew;
  std::vector<Taverns::House*> open;
  for (auto& h : sim.taverns.houses)
    if (h.town == town && h.village < 0 && h.keeper >= 0 && !h.drinks.empty()) open.push_back(&h);
  for (int k = 0; k < crew * kMugs / 4 && !open.empty(); ++k) {
    Taverns::House& h = *open[(size_t)(hash64((uint64_t)sim.day() * 977u + (uint64_t)(k % crew)) % open.size())];  // each has a favourite
    const size_t d = (size_t)(hash64((uint64_t)sim.minute() * 31u + (uint64_t)k) % h.drinks.size());
    Agent& keeper = sim.agents[(size_t)h.keeper];
    const float mug = sim.econ.def(h.drinks[d]).mug, price = Taverns::mugPrice(sim, town, h.drinks[d]);
    if (price > left()) break;
    if (Sim::stored(keeper, h.drinks[d]) < mug) continue;
    Sim::stow(keeper, h.drinks[d], -mug);
    s.demandToday[(size_t)h.drinks[d]] += mug;
    h.poured[d] += mug, h.takings += price;
    keeper.coin += price, keeper.earned += price;
    sim.sales.sold(sim, h.keeper, h.building, h.drinks[d], mug, price, Sales::Guests);
    spend(price);
  }
  if (hour != 19) return;
  for (const char* id : {"hot_meals", "lodging"})
    if (const int r = sim.econ.index(id); r >= 0) serve(sim, (size_t)r, std::min(left(), (double)crew * sim.priceOf(town, r)));
}

// A service somebody of the port does for the ship: paid into the tills now, and shared out at night.
void Harbour::serve(Sim& sim, size_t res, double coin) {
  if (coin <= 0) return;
  Settlement& s = sim.world.settlements[(size_t)town];
  s.demandToday[res] += (float)(coin / sim.priceOf(town, (int)res));
  s.marketCoin += coin;
  sim.serviceCoin_[(size_t)town * (size_t)sim.econ.count() + res] += coin;
  spend(coin);
}

void Harbour::provision(Sim& sim) {
  provisioned_ = true;
  Settlement& s = sim.world.settlements[(size_t)town];
  const ShipDef& ship = sim.econ.ship;
  double cargo = 0;
  for (auto& h : hold)
    if (!sim.econ.def(h.res).untaxed) cargo += (double)(h.brought - h.left) * h.price;
  const double dues = std::min(left(), (takings - undeclared) * ship.dues);
  s.treasury += dues, spend(dues);
  if (sim.econ.haulage >= 0) serve(sim, (size_t)sim.econ.haulage, std::min(left(), cargo / kPerLoad * sim.priceOf(town, sim.econ.haulage)));
  if (const int r = sim.econ.index("labour"); r >= 0) serve(sim, (size_t)r, std::min(left(), takings * ship.repairs));
  // stores, and what mends the ship: by the shares of the list, and what one ware falls short of goes to the others
  std::fill(stores_.begin(), stores_.end(), 0.f);
  std::vector<float> shelf(s.marketStock);
  for (int round = 0; round < 6 && left() > 1.0; ++round) {
    double weights = 0;
    auto room = [&](int r) {
      double n = std::max(0.0, shelf[(size_t)r] * kMostOfShelf - stores_[(size_t)r]);
      if (sim.econ.def(r).food && sim.foodDays(town) < sim.world.params.initialFoodDays * 0.5f) n = 0;  // the town eats first
      return n;
    };
    for (auto& i : ship.stores)
      if (room(i.res) > 0.01) weights += i.qty;
    if (weights <= 0) break;
    const double budget = left();
    for (auto& i : ship.stores) {
      const double price = sim.priceOf(town, i.res), q = std::min(room(i.res), budget * i.qty / weights / price);
      if (q <= 0.01) continue;
      stores_[(size_t)i.res] += (float)q;
      s.marketStock[(size_t)i.res] = std::max(0.f, s.marketStock[(size_t)i.res] - (float)q);
      s.marketCoin += q * price, spend(q * price);
      sim.daySold_ += q * price;
    }
  }
}

void Harbour::sail(Sim& sim) {
  if (!provisioned_) provision(sim);
  stage = Leaving, since = sim.minute();
  const double kept = std::min(purse, takings * (double)share_);
  purse -= kept, tally.kept += kept;  // what she could not spend she brings back next time
  hold.clear(), wants.clear();
  const int every = std::max(3, sim.econ.ship.every), today = sim.day();
  while (dueDay <= today + 1) dueDay += every;
  tell(sim, "The spice ship has sailed from " + sim.world.settlements[(size_t)town].name + " and is looked for again in a week.");
}

void Harbour::night(Sim& sim) {
  // the chandlers of the port know what she will ask for, and lay it in day by day
  if (town >= 0 && tally.visits > 0)
    for (size_t r = 0; r < stores_.size(); ++r) sim.world.settlements[(size_t)town].demandToday[r] += stores_[r] / (float)std::max(1, sim.econ.ship.every);
  // The mint: as much coin as has left the island is struck anew within a week or so, by all who are there to do it.
  quota = 0;
  const int coin = sim.econ.coinage;
  if (coin < 0) return;
  std::vector<int> minters(sim.world.settlements.size(), 0);
  int all = 0;
  for (auto& a : sim.agents)
    if (a.alive && sim.mints(sim.jobs.occ(a.occ))) ++minters[a.settlement], ++all;
  const float wanted = (float)std::max(0.0, coinage - sim.coinOnIsland()) / kMendDays;
  if (all > 0) quota = wanted / (float)all;
  for (size_t t = 0; t < minters.size(); ++t) sim.world.settlements[t].demandToday[(size_t)coin] += all > 0 ? quota * (float)minters[t] : ((int)t == std::max(0, sim.world.cityIndex) ? wanted : 0.f);
}
