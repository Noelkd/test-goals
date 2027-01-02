#include "sim/taverns.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"
#include "world/town.h"

namespace {
constexpr float kStep = 2.4f;     // metres a server's body covers in a minute, see Crowd::pace
constexpr float kReach = 0.85f;   // how close they come to a guest
constexpr float kTable = 2.2f;     // whoever sits within this of the guest who is served gets theirs in the same round
constexpr float kPurse = 6.f;      // coins nobody drinks away

bool spotNear(const World& w, const Building& b, Vec2 at, float from, uint32_t salt, Vec2* out) {
  for (float r = from; r < from + 1.6f; r += 0.35f)
    for (int k = 0; k < 10; ++k) {
      const float a = 0.6283f * (float)(k + (int)(salt % 10u));
      const Vec2 p{at.x + std::cos(a) * r, at.y + std::sin(a) * r};
      int room = -1;
      if (w.insideOf(p.x, p.y, &room) != b.id || room != 0 || w.onStairs(p.x, p.y) || w.blocked(p.x, p.y, 0.25f)) continue;
      *out = p;
      return true;
    }
  return false;
}
}  // namespace

const Taverns::House* Taverns::houseOf(const Agent& a) const { return a.tavern < 0 ? nullptr : &houses[(size_t)a.tavern]; }

bool Taverns::runs(const Agent& a) const { return a.tavern >= 0 && houses[(size_t)a.tavern].keeper == (int)a.id; }

const Taverns::House* Taverns::at(int building) const {
  const int i = building >= 0 && building < (int)of_.size() ? of_[(size_t)building] : -1;
  return i >= 0 ? &houses[(size_t)i] : nullptr;
}

float Taverns::mugPrice(const Sim& sim, int town, int res) { return sim.priceOf(town, res) * sim.econ.def(res).mug * sim.taverns.rules.markup; }

std::string Taverns::titleOf(const Sim& sim, const Agent& a) const {
  const House* h = houseOf(a);
  if (!h) return {};
  if (h->keeper != (int)a.id) return "Bartender";
  return sim.world.buildings[(size_t)h->building].id % 2 ? "Ale Master" : "Innkeeper";
}

// ============================================================ the houses and those who run them

void Taverns::found(Sim& sim) {
  houses.clear(), onTheWay.clear();
  mugs = 0;
  of_.assign(sim.world.buildings.size(), -1);
  std::vector<int> all;
  for (int r = 0; r < sim.econ.count(); ++r)
    if (sim.econ.def(r).mug > 0) all.push_back(r);
  std::stable_sort(all.begin(), all.end(), [&](int x, int y) { return sim.econ.def(x).price < sim.econ.def(y).price; });
  for (Agent& a : sim.agents) a.tavern = -1;
  if (all.empty()) return;
  for (const Settlement* s : sim.world.places())
    for (size_t k = 0; k < s->taverns.size(); ++k) {
      House h;
      h.building = s->taverns[k];
      const Building& b = sim.world.buildings[(size_t)h.building];
      if (b.rooms.empty()) continue;
      h.town = b.settlement, h.village = b.village;
      // everybody pours the cheapest; the first house of a town has them all, the others one of the dearer ones
      const uint64_t luck = hash64((uint64_t)h.building * 7919u + sim.world.params.seed);
      for (size_t d = 0; d < all.size(); ++d)
        if (d == 0 || (h.village < 0 && (k == 0 || d == 1 + luck % (all.size() - 1))) || (h.village >= 0 && d == 1 && luck % 2)) h.drinks.push_back(all[d]);
      const float room = (float)Sim::visitorLimit(b);
      for (int r : h.drinks) h.daily.push_back(Recipe::Item{r, 0.7f * room * sim.econ.def(r).mug * (r == h.drinks[0] ? 1.5f : 0.5f), {}, false, false});
      h.poured.assign(h.drinks.size(), 0.f);
      Vec2 bar{b.x, b.y};
      for (uint8_t kind : {FU_barrel, FU_counter})
        for (auto& f : b.furniture)
          if (f.room == 0 && f.type == kind) bar = b.toWorld(f.u, f.v);
      if (!spotNear(sim.world, b, bar, 0.6f, 0, &h.bar)) h.bar = sim.world.roomSpot(b, 0, 1u);
      of_[(size_t)h.building] = (int)houses.size();
      houses.push_back(std::move(h));
    }
  staff(sim, true);
  moveIn(sim, true);
  for (House& h : houses)
    if (h.keeper >= 0)
      for (auto& i : h.daily) Sim::stow(sim.agents[(size_t)h.keeper], i.res, i.qty * (1.5f + 2.f * hashFloat(h.building, i.res, 8103)));
}

// Every tavern gets a keeper before any gets a bartender. Whoever keeps one goes on doing so; a free place goes to a
// bartender of the house, to anybody in the trade, or to somebody of the place who is glad of it.
void Taverns::staff(Sim& sim, bool founding) {
  auto fit = [&](const Agent& a) {
    return a.alive && !a.spell && !a.inCombat && a.travelPhase == 0 && !a.fetching && !sim.feuds.prisoner(a) && sim.families.person(a.person).house < 0;
  };
  auto role = [&](const Agent& a) { return sim.jobs.occ(a.occ).tavern; };
  for (House& h : houses)  // the slot of a keeper who died may be somebody else's by now
    if (h.keeper >= 0 && sim.agents[(size_t)h.keeper].tavern != (int)(&h - houses.data())) h.keeper = -1;
  std::vector<int> before(sim.agents.size(), -1);
  for (Agent& a : sim.agents) {
    if (a.tavern < 0) continue;
    const bool stays = a.alive && role(a) != TR_none && houses[(size_t)a.tavern].town == a.settlement;
    before[a.id] = stays ? a.tavern : -1;
    if (!stays) {
      if (houses[(size_t)a.tavern].keeper == (int)a.id) houses[(size_t)a.tavern].keeper = -1;
      a.tavern = -1;
    }
  }
  std::vector<std::vector<int>> trade(sim.world.settlements.size()), people(sim.world.settlements.size());
  for (Agent& a : sim.agents) {
    if (!a.alive) continue;
    people[a.settlement].push_back((int)a.id);
    if (role(a) != TR_none && fit(a)) trade[a.settlement].push_back((int)a.id);
  }
  int keeperOcc = -1, serverOcc = -1;
  for (int o = 0; o < sim.jobs.occCount(); ++o) {
    if (sim.jobs.occ(o).tavern == TR_keeper && keeperOcc < 0) keeperOcc = o;
    if (sim.jobs.occ(o).tavern == TR_server && serverOcc < 0) serverOcc = o;
  }
  auto isKeeper = [&](int i) { const int t = sim.agents[(size_t)i].tavern; return t >= 0 && houses[(size_t)t].keeper == i; };
  // somebody of the place, whose trade can spare them: the more there are who do it, the better
  auto recruit = [&](const House& h, int occ) {
    int best = -1;
    float most = -1e9f;
    const Settlement& s = sim.world.settlements[(size_t)h.town];
    const uint64_t salt = hash64((uint64_t)h.building * 131u + (uint64_t)sim.day());
    for (int i : people[(size_t)h.town]) {
      const Agent& a = sim.agents[(size_t)i];
      const Occupation& o = sim.jobs.occ(a.occ);
      const JobDef& g = sim.jobs.at(a.job);
      if (o.tavern != TR_none || !fit(a) || g.appointed || g.closed || g.underworld || o.begs || o.celibate || o.herd != SK_none || a.boat >= 0 || a.hallDay || s.occCounts[a.occ] < 3) continue;
      const float age = sim.families.age(a.person);
      if (age < 18.f || age > 50.f || !sim.suits(sim.families.person(a.person), occ)) continue;
      float v = 0.02f * (float)std::min(200, s.occCounts[a.occ]) + 2.f * hashFloat(i, (int)(salt & 0xFFFF), 8104);
      if (sim.villageOf(a) == h.village) v += 20.f;
      if (v > most) most = v, best = i;
    }
    if (best >= 0 && !sim.changeTrade(sim.agents[(size_t)best], occ)) best = -1;
    return best;
  };
  auto takeOver = [&](House& h, int i) {
    Agent& a = sim.agents[(size_t)i];
    if (role(a) != TR_keeper) sim.changeTrade(a, keeperOcc);
    a.tavern = (int16_t)(&h - houses.data());
    h.keeper = i;
  };
  if (keeperOcc < 0) return;
  for (House& h : houses) {
    if (h.keeper >= 0) continue;
    int best = -1;
    float most = -1e9f;
    for (int i : trade[(size_t)h.town]) {
      if (isKeeper(i)) continue;
      const Agent& a = sim.agents[(size_t)i];
      const float v = (before[(size_t)i] >= 0 && &houses[(size_t)before[(size_t)i]] == &h ? 40.f : 0.f) + (role(a) == TR_keeper ? 20.f : 0.f) + (sim.villageOf(a) == h.village ? 30.f : 0.f) + 0.1f * a.skill;
      if (v > most) most = v, best = i;
    }
    if (best < 0) best = recruit(h, keeperOcc);
    if (best >= 0) takeOver(h, best);
  }
  // the bartenders: where there are the most guests for each, those of the house first
  for (House& h : houses) h.servers = 0;
  auto lacks = [&](const House& h) {
    const int limit = Sim::visitorLimit(sim.world.buildings[(size_t)h.building]);
    return (float)limit / (float)(1 + h.servers);
  };
  auto hire = [&](House& h, int i) { sim.agents[(size_t)i].tavern = (int16_t)(&h - houses.data()), ++h.servers; };
  for (size_t t = 0; t < trade.size(); ++t) {
    std::vector<int> free;
    for (int i : trade[t]) {
      if (isKeeper(i)) continue;
      const int was = before[(size_t)i];
      // two to a house and no more, unless it is a big one: the rest look for another
      if (was >= 0 && houses[(size_t)was].servers < 1 + Sim::visitorLimit(sim.world.buildings[(size_t)houses[(size_t)was].building]) / rules.guestsPerServer) hire(houses[(size_t)was], i);
      else free.push_back(i);
    }
    int hired = 0;
    while (true) {
      House* best = nullptr;
      for (House& h : houses)
        if (h.town == (int)t && (!best || lacks(h) > lacks(*best))) best = &h;
      if (!best) break;
      if (!free.empty()) {
        hire(*best, free.back());
        free.pop_back();
        continue;
      }
      // one more a night, where a house in town has nobody to carry the trays
      const bool shorthanded = best->village < 0 && lacks(*best) > (float)rules.guestsPerServer;
      if (!shorthanded || serverOcc < 0 || (!founding && hired > 0)) break;
      const int i = recruit(*best, serverOcc);
      if (i < 0) break;
      hire(*best, i), ++hired;
    }
  }
  for (Agent& a : sim.agents)
    if (a.alive && role(a) != TR_none && (a.tavern < 0 || a.workB != houses[(size_t)a.tavern].building)) {
      sim.setWorkplace(a);
      sim.placeStore(a);
      if (a.loc == LOC_work) a.loc = LOC_none;
    }
}

void Taverns::leaves(Agent& a) {
  if (a.tavern >= 0 && houses[(size_t)a.tavern].keeper == (int)a.id) houses[(size_t)a.tavern].keeper = -1;
  a.tavern = -1, a.tray = 0, a.trayOf = -1, a.serves = -1;
}

// The keeper sleeps over the taproom, with husband or wife and the children. Whoever kept it before looks for a house.
void Taverns::moveIn(Sim& sim, bool founding) {
  for (size_t k = 0; k < houses.size(); ++k) {
    const House& h = houses[k];
    if (h.keeper < 0) continue;
    const PersonId who = sim.agents[(size_t)h.keeper].person, with = sim.families.spouseOf(who);
    const std::vector<PersonId> there = sim.families.atHome(h.building);
    for (PersonId id : there) {
      const Person& p = sim.families.person(id);
      if (id == who || id == with || p.father == who || p.mother == who || (with && (p.father == with || p.mother == with)) || !sim.families.grown(id)) continue;
      const int home = sim.roomiestHome(h.town, h.village) >= 0 ? sim.roomiestHome(h.town, h.village) : sim.roomiestHome(h.town);
      if (home >= 0) sim.setHome(id, home);
    }
    const bool elsewhere = with && sim.families.person(with).agent >= 0 && [&] {  // who has a tavern of their own to live in
      const Agent& s = sim.agents[(size_t)sim.families.person(with).agent];
      return (s.tavern >= 0 && s.tavern != (int)k && houses[(size_t)s.tavern].keeper == (int)s.id) || sim.feuds.prisoner(s) || s.fetching;
    }();
    if (sim.families.person(who).home != h.building) sim.setHome(who, h.building);
    if (with && !elsewhere && with != sim.player.person && sim.families.person(with).town == h.town && sim.families.person(with).home != h.building) sim.setHome(with, h.building);
    if (founding)  // the world begins with everybody at home
      for (PersonId id : sim.families.atHome(h.building))
        if (const int i = sim.families.person(id).agent; i >= 0) {
          Agent& a = sim.agents[(size_t)i];
          const Building& b = sim.world.buildings[(size_t)h.building];
          a.loc = LOC_home, a.locBuilding = h.building, a.x = b.doorX, a.y = b.doorY;
          sim.placeIndoors(a);
        }
  }
}

void Taverns::night(Sim& sim) {
  for (Agent& a : sim.agents) putBack(sim, a);
  for (House& h : houses) {
    for (size_t i = 0; i < h.daily.size(); ++i) {
      const float least = 2.f * sim.econ.def(h.daily[i].res).mug * (float)rules.tray;
      h.daily[i].qty += (std::max(least, 1.15f * h.poured[i]) - h.daily[i].qty) * 0.3f;
      h.poured[i] = 0;
    }
    h.takings = 0;
  }
  if (houses.empty()) return;
  staff(sim, false);
  moveIn(sim, false);
}

// ============================================================ an evening

void Taverns::minute(Sim& sim) {
  if (houses.empty()) return;
  const int32_t m = sim.minute();
  std::vector<std::vector<Agent*>> asking(houses.size()), serving(houses.size());
  std::vector<std::pair<int, Agent*>> flasks;
  // Everybody outside a tavern puts the mug down. Those within, the staff, and those with a flask in hand come one after the other.
  static thread_local std::vector<int> someKept;
  auto& some = someKept;
  sim.sift(some, [&](Agent& a) {
    if ((a.alive && !a.moving && a.loc == LOC_tavern && a.locBuilding >= 0) || a.tavern >= 0) return true;
    if (!a.alive || !a.nips || m >= a.drinkUntil || a.drinkUntil > m + 60) a.drink = -1, a.nips = false;
    a.asks = -1, a.served = false, a.wantsFlask = false;
    return false;
  });
  for (const int i : some) {
    Agent& a = sim.agents[(size_t)i];
    const bool in = a.alive && !a.moving && a.loc == LOC_tavern && a.locBuilding >= 0;
    if (!in) {
      if (!a.alive || !a.nips || m >= a.drinkUntil || a.drinkUntil > m + 60) a.drink = -1, a.nips = false;  // a mug stays in the tavern, a flask does not
      a.asks = -1, a.served = false, a.wantsFlask = false;
      if (a.tavern >= 0) {
        const bool works = a.alive && a.loc == LOC_work && !a.moving && a.workB == houses[(size_t)a.tavern].building && a.locBuilding == a.workB && sim.onShift(a) && !a.fetching && !a.inCombat && !a.spell && a.busyUntil <= m;
        if (works && a.alcoholic && a.flask == 0 && houses[(size_t)a.tavern].keeper >= 0) fillFlask(sim, houses[(size_t)a.tavern], a);  // nobody is closer to the barrel
        if (works && a.chatUntil <= m) serving[(size_t)a.tavern].push_back(&a);
        else if (!works) putBack(sim, a);
      }
      continue;
    }
    const int k = a.locBuilding < (int)of_.size() ? of_[(size_t)a.locBuilding] : -1;
    if (k < 0 || a.inCombat || a.spell) continue;
    House& h = houses[(size_t)k];
    if (a.wantsFlask) flasks.push_back({k, &a}), a.wantsFlask = false;
    if (a.drink >= 0 && m >= a.drinkUntil) {
      a.drink = -1, a.nips = false;
      a.nextDrink = m + 2 + (int32_t)(a.rng.next() % 12u);
    }
    if (a.nextDrink > m + 60) a.nextDrink = m;  // the clock was set back
    if (a.asks >= 0 && (m - a.askedAt > rules.patience || m < a.askedAt)) a.asks = -1, a.nextDrink = m + 20;
    if (a.drink >= 0 || onTheWay.count((int)a.id)) continue;
    if (a.asks < 0 && m >= a.nextDrink && a.drunk < 92.f && h.keeper >= 0 && !(a.leaveAt > 0 && a.leaveAt - m < 5)) {
      // what they feel like and can afford, of what the house has left
      const Agent& keeper = sim.agents[(size_t)h.keeper];
      float best = 0;
      for (int r : h.drinks) {
        const float price = mugPrice(sim, h.town, r);
        if (Sim::stored(keeper, r) < sim.econ.def(r).mug || a.coin < (a.alcoholic ? sim.drunks.purse + price : kPurse + 3.f * price)) continue;
        const float v = hashFloat((int)a.id, r, 8105u + (uint32_t)sim.day() / 2u) * std::min(1.f, a.coin / (30.f * price)) + 0.05f;
        if (v > best) best = v, a.asks = (int16_t)r, a.askedAt = m, a.served = false;
      }
      if (a.asks < 0) a.nextDrink = m + 30;
    }
    if (a.asks >= 0) asking[(size_t)k].push_back(&a);
  }
  for (auto& [k, a] : flasks)
    if (houses[(size_t)k].keeper >= 0 && !serving[(size_t)k].empty()) fillFlask(sim, houses[(size_t)k], *a);
  for (size_t k = 0; k < houses.size(); ++k) {
    House& h = houses[k];
    const size_t hands = serving[k].size();
    for (Agent* s : serving[k]) {
      const bool keeper = h.keeper == (int)s->id;
      // with somebody to carry the trays the keeper minds the bar, unless they cannot keep up
      const bool helps = !keeper || hands == 1 || asking[k].size() > 4 * (hands - 1) || s->tray > 0;
      serve(sim, h, *s, asking[k], helps, m);
    }
  }
}

void Taverns::putBack(Sim& sim, Agent& s) {
  if (s.tray > 0 && s.tavern >= 0)
    if (const House& h = houses[(size_t)s.tavern]; h.keeper >= 0) Sim::stow(sim.agents[(size_t)h.keeper], s.trayOf, (float)s.tray * sim.econ.def(s.trayOf).mug);
  if (s.serves >= 0) sim.agents[(size_t)s.serves].served = false;
  s.tray = 0;
  s.trayOf = -1;
  s.serves = -1;
  s.serveAt = 0;
}

void Taverns::goesDown(const ResourceDef& drink, Agent& a) {
  a.drunk = std::min(100.f, a.drunk + drink.strength * (0.7f + 0.6f * hashFloat((int)a.person, 1, 8106)));
  a.thirst = std::max(0.f, a.thirst - 25.f);
}

// As many mugs as fit, are left in the barrel and can be paid for, of whatever does most for the money.
void Taverns::fillFlask(Sim& sim, House& h, Agent& a) {
  Agent& keeper = sim.agents[(size_t)h.keeper];
  int best = -1;
  float most = 0;
  for (int r : h.drinks) {
    const ResourceDef& rd = sim.econ.def(r);
    if (Sim::stored(keeper, r) < rd.mug || (a.flask > 0 && a.flaskOf != r)) continue;
    if (const float v = rd.strength / mugPrice(sim, h.town, r); v > most) most = v, best = r;
  }
  if (best < 0) return;
  const float mug = sim.econ.def(best).mug, price = mugPrice(sim, h.town, best);
  const int n = std::min({sim.drunks.flask - (int)a.flask, (int)(Sim::stored(keeper, best) / mug + 1e-3f), (int)((a.coin - sim.drunks.purse) / price)});
  if (n <= 0) return;
  const float cost = (float)n * price;
  Sim::stow(keeper, best, -(float)n * mug);
  a.flask = (uint8_t)(a.flask + n), a.flaskOf = (int16_t)best;
  a.coin -= cost;
  keeper.coin += cost;
  if (&a != &keeper) {
    keeper.earned += cost, h.takings += cost;
    sim.sales.sold(sim, (int)keeper.id, h.building, best, (float)n * mug, cost, Sales::Guests);
    sim.paySlate(keeper, cost * 0.4f);
  }
  for (size_t i = 0; i < h.drinks.size(); ++i)
    if (h.drinks[i] == best) h.poured[i] += (float)n * mug;
  sim.world.settlements[(size_t)h.town].demandToday[(size_t)best] += (float)n * mug;
  sim.world.settlements[(size_t)h.town].empties += (float)n * mug * sim.econ.def(best).cask;
}

// A mug goes from the tray to the guest, and the price of it to the keeper, less what the bartender keeps.
void Taverns::pour(Sim& sim, House& h, Agent& s, Agent& g, int32_t m) {
  Agent& keeper = sim.agents[(size_t)h.keeper];
  const ResourceDef& rd = sim.econ.def(s.trayOf);
  const float price = std::min(g.coin, mugPrice(sim, h.town, s.trayOf));
  const float mine = &s == &keeper ? 0.f : price * rules.share;
  g.coin -= price;
  s.coin += mine, s.earned += mine;
  keeper.coin += price - mine, keeper.earned += price - mine;
  sim.paySlate(keeper, (price - mine) * 0.4f);
  h.takings += price;
  sim.sales.sold(sim, (int)keeper.id, h.building, s.trayOf, rd.mug, price, Sales::Guests);
  for (size_t i = 0; i < h.drinks.size(); ++i)
    if (h.drinks[i] == s.trayOf) h.poured[i] += rd.mug;
  sim.world.settlements[(size_t)h.town].demandToday[(size_t)s.trayOf] += rd.mug;
  sim.world.settlements[(size_t)h.town].empties += rd.mug * rd.cask;
  g.drink = s.trayOf, g.asks = -1;
  g.drinkUntil = m + rules.least + (int32_t)(g.rng.next() % (uint64_t)(rules.most - rules.least + 1));
  g.nips = false;
  goesDown(rd, g);
  --s.tray, ++mugs;
  if (s.tray == 0) s.trayOf = -1;
}

// One server, one step at a time: to the barrel, to the guest, hand over the mug, on to the next.
void Taverns::serve(Sim& sim, House& h, Agent& s, std::vector<Agent*>& asking, bool helps, int32_t m) {
  const Building& b = sim.world.buildings[(size_t)h.building];
  if (s.room != 0 || h.keeper < 0) return;
  if (s.serveAt > m + 60) s.serveAt = 0;  // the clock was set back
  if (m < s.serveAt) return;
  Agent& keeper = sim.agents[(size_t)h.keeper];
  auto walk = [&](Vec2 to, Vec2 face, int stay) {
    const float d = dist(to, {s.x, s.y});
    s.x = to.x, s.y = to.y;
    s.yaw = std::atan2(face.y - to.y, face.x - to.x);
    s.serveAt = m + stay + (int32_t)std::ceil(d / kStep);
  };
  if (s.serves >= 0) {  // they stand before the guest now
    Agent& g = sim.agents[(size_t)s.serves];
    s.serves = -1;
    g.served = false;
    if (g.asks == s.trayOf && s.tray > 0 && !g.moving && g.loc == LOC_tavern && g.locBuilding == h.building) {
      const int res = s.trayOf;
      pour(sim, h, s, g, m);
      for (Agent* o : asking)
        if (s.tray > 0 && o->asks == res && !o->served && dist2({o->x, o->y}, {g.x, g.y}) < kTable * kTable) pour(sim, h, s, *o, m);
      s.serveAt = m + 1;
      return;
    }
  }
  if (!helps) {  // behind the bar
    if (dist2({s.x, s.y}, h.bar) > 0.04f) walk(h.bar, {b.x, b.y}, 2);
    return;
  }
  Agent* next = nullptr;
  int other = -1;  // something asked for that is not on the tray
  float near = 1e30f;
  for (Agent* g : asking) {
    if (g->served || g->asks < 0) continue;
    if (g->asks != s.trayOf || s.tray == 0) {
      if (other < 0 && Sim::stored(keeper, g->asks) >= sim.econ.def(g->asks).mug) other = g->asks;
      continue;
    }
    const float d = dist({g->x, g->y}, {s.x, s.y}) - 0.3f * (float)(m - g->askedAt);  // whoever has waited longest is not forgotten
    if (d < near) near = d, next = g;
  }
  if (next) {
    Vec2 to{next->x, next->y};
    spotNear(sim.world, b, to, kReach, s.id + (uint32_t)m, &to);
    next->served = true;
    s.serves = (int32_t)next->id;
    walk(to, {next->x, next->y}, 1);
    return;
  }
  if (other >= 0 || s.tray == 0) {  // to the barrel
    if (dist2({s.x, s.y}, h.bar) > 0.04f) return walk(h.bar, {b.x, b.y}, 1);
    if (s.tray > 0) putBack(sim, s);
    int fill = other;
    for (int r : h.drinks)
      if (fill < 0 && Sim::stored(keeper, r) >= sim.econ.def(r).mug) fill = r;  // nobody asked yet, but somebody will
    if (fill < 0) {
      s.serveAt = m + 10;
      return;
    }
    const float mug = sim.econ.def(fill).mug;
    const int n = std::min(rules.tray, (int)(Sim::stored(keeper, fill) / mug + 1e-3f));
    Sim::stow(keeper, fill, -(float)n * mug);
    s.tray = (uint8_t)n, s.trayOf = (int16_t)fill;
    s.serveAt = m + 2;
    return;
  }
  // round the tables with the tray, to see whether anybody is dry
  const Vec2 to = sim.world.roomSpot(b, 0, (uint32_t)hash64((uint64_t)s.id * 77u + (uint64_t)m));
  walk(to, {b.x, b.y}, 2);
}

// ============================================================ going home

// Agents ask this for themselves, each only touching their own state. True: they stay where they are for now.
bool Sim::lingers(Agent& a, int32_t m) const {
  if (a.loc != LOC_tavern || a.moving) return false;
  const TavernRules& r = taverns.rules;
  const int clock = m % kMinutesPerDay;
  auto off = [&] { a.leaveAt = 0; return false; };
  if (clock >= r.closes || clock < 6 * 60 || busySoon(a) || a.fatigue >= 97.f || a.hunger >= 88.f || a.thirst >= 95.f || a.warmth >= 85.f || a.health < 50.f) return off();
  if (a.leaveAt == 0 || a.leaveAt > m + kMinutesPerDay / 2) {
    a.leaveAt = m + (int32_t)((float)r.jitter * hashFloat((int)a.id, m / 20, 8107));
    if (a.drink >= 0) a.leaveAt = std::max(a.leaveAt, a.drinkUntil);
  }
  if (m < a.leaveAt) return true;
  if (a.alcoholic) {  // always one more, while there is something to pay with
    if (a.drunk >= 92.f || a.coin < drunks.purse + 0.3f) return off();
    a.leaveAt = m + 20;
    a.nextDrink = std::min(a.nextDrink, m + 1);
    return true;
  }
  // one more? Some never say no, and those with work before dawn do
  const float head = 0.5f + 0.7f * hashFloat((int)a.person, 2, 8106);
  if (a.drunk < 15.f || a.coin < 3.f || inShift(a, 5) || inShift(a, 6) || hashFloat((int)a.id, m, 8108) > std::min(0.9f, head * (a.drunk - 5.f) / 60.f)) return off();
  a.leaveAt = m + 18 + (int32_t)(hash64((uint64_t)a.id * 31u + (uint64_t)m) % 18u);
  a.nextDrink = std::min(a.nextDrink, m + 1);
  return true;
}

std::string Sim::drinkText(const Agent& a) const {
  std::string s;
  if (a.drink >= 0 && a.nips) s = "drinking " + util::lower(econ.def(a.drink).name) + " from a flask";
  else if (a.drink >= 0) s = std::string(econ.def(a.drink).name == "Wine" ? "with a cup of " : "with a mug of ") + util::lower(econ.def(a.drink).name);
  else if (a.asks >= 0) s = "waiting for " + util::lower(econ.def(a.asks).name);
  if (const char* how = a.drunk >= 70.f ? "very drunk" : (a.drunk >= 40.f ? "drunk" : (a.drunk >= 20.f ? "merry" : nullptr)); how) s += (s.empty() ? "" : ", ") + std::string(how);
  return s;
}

std::string Sim::flaskText(const Agent& a) const {
  if (!a.alcoholic) return {};
  return a.flask > 0 ? util::fmt("Drinks too much, and has %d %s of %s left in the flask", (int)a.flask, a.flask == 1 ? "mug" : "mugs", util::lower(econ.def(a.flaskOf).name).c_str())
                     : "Drinks too much, and the flask is empty";
}

const std::vector<Recipe::Item>& Sim::materialsOf(const Agent& a) const { return taverns.runs(a) ? taverns.houseOf(a)->daily : inputsOf(a); }

std::string Sim::tradeOf(const Agent& a) const {
  const std::string t = taverns.titleOf(*this, a);
  return t.empty() ? jobs.occ(a.occ).name : t;
}
