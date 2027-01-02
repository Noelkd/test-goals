#include "sim/dairy.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kMakerPrice = 0.95f;     // what the milkman pays the maid, as between other makers
constexpr float kSlateShare = 0.4f;
constexpr float kFarmNear = 600.f;      // metres; twice as much milk is worth as much further to a milkman
constexpr int kFarmKeeps = 4;             // farmers; a smaller farm sends nobody to the dairy
constexpr float kFoodCoin = 3.f;         // never spent on milk
constexpr int kMilkMinutes = 5;          // for each beast
constexpr int kLastMilking = 12;         // o'clock, after which nobody sets out to milk
constexpr int kLoadMinutes = 6, kDoorMinutes = 2, kKnockMinutes = 4;
constexpr int kMostFarms = 3;            // in one morning
constexpr int kDoorsToAsk = 12;          // for which he carries something beyond what his regulars need
constexpr float kPerDoor = 0.5f;
constexpr float kWorthAVisit = 0.12f;    // milk, below which a household is left for tomorrow
constexpr int kEvening = 16;             // o'clock, when people come home
constexpr int kLongest = 11 * 60;        // minutes
constexpr float kFullJug = 250.f;        // Agent::wear, as new

int milkOf(const Sim& sim) { return sim.econ.index("milk"); }
int milkWant(const Sim& sim) {
  const std::vector<int>& w = sim.econ.wants();
  const auto it = std::find(w.begin(), w.end(), milkOf(sim));
  return it == w.end() ? -1 : (int)(it - w.begin());
}

bool canGo(const Sim& sim, const Agent& a) {
  return a.alive && !a.fetching && !a.moving && !a.hallDay && !a.inCombat && !a.spell && !a.onStage && a.listening < 0 && a.travelPhase == 0 && a.loc == LOC_work && a.busyUntil <= sim.minute() &&
         sim.onShift(a) && !sim.feuds.prisoner(a);
}

void release(Agent& a) {
  if (a.moving && a.moveTo == LOC_errand) a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_none, a.activity = ACT_idle;
  if (a.loc == LOC_errand) a.loc = LOC_none, a.activity = ACT_idle;
  a.fetching = false;
}

// A minute of work away from the usual place: the pail wears and the hand gets surer, as in Sim::doWork.
void work(Sim& sim, Agent& a) {
  a.activity = ACT_work;
  a.skill = std::min(100.f, a.skill + (a.skill < 85.f ? 0.006f : 0.001f));
  const int tool = sim.jobs.occ(a.occ).tool;
  if (tool < 0) return;
  if (a.toolWear < 1.f) {
    a.toolWear += 1.f / (sim.econ.def(tool).toolDays * 480.f);
    if (a.toolWear >= 1.f) sim.clothes.leave(sim, a, tool);
  }
  if (a.toolWear >= 1.f && !a.toolAsked) a.toolAsked = true, sim.world.settlements[a.settlement].demandToday[(size_t)sim.kindFor(a, tool, a.coin)] += 1.f;
}

Vec2 doorstep(const Building& b) { return {b.doorX - std::sin(b.rot) * 0.6f, b.doorY + std::cos(b.rot) * 0.6f}; }

bool isIn(const Sim& sim, const Agent& a, int home) {
  return a.alive && a.homeB == home && !a.moving && a.activity != ACT_sleep && !a.spell && (a.loc == LOC_home || (a.loc == LOC_work && a.workB == home)) && !sim.feuds.prisoner(a);
}

int milkers(const Herd& h) {
  return stock(h.kind).milk > 0 ? (int)std::count_if(h.beasts.begin(), h.beasts.end(), [](const Beast& b) { return b.keep && !b.male; }) : 0;
}
}  // namespace

void Dairy::walk(Sim& sim, Agent& a, int building, Vec2 at) {
  a.errandAt = at;
  a.busyUntil = sim.minute();
  if (a.loc == LOC_errand) a.loc = LOC_none;
  sim.startMove(a, LOC_errand, building);
}

// ============================================================ who, and how many

const Dairy::Milking* Dairy::milkingOf(int agent) const {
  for (const Milking& k : milkings)
    if (k.maid == agent && k.out) return &k;
  return nullptr;
}

const Dairy::Round* Dairy::roundOf(int agent) const {
  for (const Round& r : rounds)
    if (r.milkman == agent) return &r;
  return nullptr;
}

bool Dairy::milkingNow(int agent) const {
  const Milking* k = milkingOf(agent);
  return k && k->until > 0;
}

bool Dairy::atDoor(int agent) const {
  const Round* r = roundOf(agent);
  return r && (r->stage == Round::Deliver || r->stage == Round::Ask) && r->until > 0;
}

int Dairy::maidsWanted(const Sim& sim, int town) const {
  int n = 0;
  for (const Herd& h : sim.livestock.herds)
    if (h.town == town) n += milkers(h);
  return (int)std::ceil((float)n / (float)kAnimals - 0.2f);
}

void Dairy::countHomes(const Sim& sim) {
  livesAt_.assign(sim.world.buildings.size(), {});
  askAgain_.resize(sim.world.buildings.size(), 0);
  for (const Agent& a : sim.agents)
    if (a.alive && a.homeB >= 0) livesAt_[(size_t)a.homeB].push_back((int)a.id);
}

float Dairy::wanted(const Sim& sim, int home) const {
  const int k = milkWant(sim);
  float q = 0;
  if (k >= 0 && home >= 0 && home < (int)livesAt_.size())
    for (int i : livesAt_[(size_t)home])
      if (const Agent& a = sim.agents[(size_t)i]; a.alive && a.homeB == home && (size_t)k < a.wear.size() && a.wear[(size_t)k] != Agent::kNoUse) q += 1.f - (float)a.wear[(size_t)k] / kFullJug;
  return q;
}

int Dairy::drinkers(const Sim& sim, int home) const {
  const int k = milkWant(sim);
  int n = 0;
  if (k >= 0 && home >= 0 && home < (int)livesAt_.size())
    for (int i : livesAt_[(size_t)home])
      if (const Agent& a = sim.agents[(size_t)i]; a.alive && a.homeB == home && (size_t)k < a.wear.size()) n += a.wear[(size_t)k] != Agent::kNoUse;
  return n;
}

bool Dairy::onRound(int home) const {
  for (const Round& r : rounds)
    for (const Regular& g : r.regulars)
      if (g.home == home) return true;
  return false;
}

// The walk from house to house, always to the nearest that is left, beginning on the side where the first one is.
void Dairy::order(const Sim& sim, Round& r) const {
  auto at = [&](size_t i) { const Building& b = sim.world.buildings[(size_t)r.regulars[i].home]; return Vec2{b.x, b.y}; };
  for (size_t i = 1; i < r.regulars.size(); ++i) {
    size_t best = i;
    for (size_t k = i + 1; k < r.regulars.size(); ++k)
      if (dist2(at(k), at(i - 1)) < dist2(at(best), at(i - 1))) best = k;
    std::swap(r.regulars[i], r.regulars[best]);
  }
}

void Dairy::found(Sim& sim) {
  milkings.clear(), rounds.clear(), askAgain_.clear();
  today = yesterday = all = {};
  sharedOn_ = -1;
  if (milkOf(sim) < 0) return;
  countHomes(sim);
  std::vector<char> taken(sim.world.buildings.size(), 0);
  for (const Agent& a : sim.agents) {
    if (!a.alive || sim.jobs.occ(a.occ).dairy != DW_delivers) continue;
    Round r;
    r.town = a.settlement, r.milkman = (int)a.id, r.milkmanWas = a.person;
    // two thirds of a full round, in one part of the town
    std::vector<int> free;
    for (int h : sim.homes_[a.settlement])
      if (!taken[(size_t)h] && drinkers(sim, h) > 0) free.push_back(h);
    if (!free.empty()) {
      const Building& first = sim.world.buildings[(size_t)free[hash64(a.id * 7919u) % free.size()]];
      auto far = [&](int h) { const Building& b = sim.world.buildings[(size_t)h]; return dist2({b.x, b.y}, {first.x, first.y}); };
      std::sort(free.begin(), free.end(), [&](int x, int y) { const float dx = far(x), dy = far(y); return dx != dy ? dx < dy : x < y; });
      free.resize(std::min(free.size(), (size_t)(kRegulars * 2 / 3)));
      for (int h : free) taken[(size_t)h] = 1, r.regulars.push_back({h, 0});
      order(sim, r);
    }
    rounds.push_back(std::move(r));
  }
}

void Dairy::settle(Sim& sim) {
  for (Milking& k : milkings)
    if (Agent& a = sim.agents[(size_t)k.maid]; k.out && a.person == k.maidWas) release(a);
  milkings.clear();
  for (Round& r : rounds)
    if (r.stage != Round::Rest) finish(sim, r);
  yesterday = today;
  today = {};
}

// Farm families send a daughter to the dairy when the herds need one more, and the towns find a new milkman for a round.
void Dairy::night(Sim& sim) {
  if (milkOf(sim) < 0) return;
  const int S = (int)sim.world.settlements.size(), day = sim.day();
  int maid = -1, man = -1;
  for (int o = 0; o < sim.jobs.occCount(); ++o) {
    if (sim.jobs.occ(o).dairy == DW_milks) maid = o;
    if (sim.jobs.occ(o).dairy == DW_delivers) man = o;
  }
  const int farmer = sim.jobs.occIndex("farmer");
  // ---- what the maids have not sold turns sour, as it does at the market
  if (const float days = sim.econ.def(milkOf(sim)).lifeDays; days > 0)
    for (Agent& a : sim.agents)
      if (a.alive && a.occ == maid && maid >= 0) Sim::stow(a, milkOf(sim), -Sim::stored(a, milkOf(sim)) / days);
  countHomes(sim);
  // ---- dairymaids
  std::vector<std::vector<Agent*>> maids((size_t)S), hands((size_t)S);
  std::vector<int> onFarm(sim.world.buildings.size(), 0);  // farmers of each farm
  for (const Agent& a : sim.agents)
    if (a.alive && a.occ == farmer && a.workB >= 0) ++onFarm[(size_t)a.workB];
  bool harvest = false;
  if (farmer >= 0)
    for (auto& t : sim.jobs.occ(farmer).tasks) harvest |= t.rush && (t.months >> sim.month() & 1);
  for (Agent& a : sim.agents) {
    if (!a.alive || a.travelPhase != 0 || a.spell || a.fetching) continue;
    if (a.occ == maid) maids[a.settlement].push_back(&a);
    else if (a.occ == farmer && maid >= 0 && (a.workB < 0 || onFarm[(size_t)a.workB] >= kFarmKeeps) && sim.suits(sim.families.person(a.person), maid)) hands[a.settlement].push_back(&a);
  }
  for (int t = 0; t < S && maid >= 0 && farmer >= 0; ++t) {
    const int want = maidsWanted(sim, t), have = (int)maids[(size_t)t].size();
    if (harvest && have * 4 >= want * 3) continue;  // every hand is needed in the corn; the others milk a few more each
    std::vector<Agent*>& from = hands[(size_t)t];
    std::vector<char> herdHere(sim.world.buildings.size(), 0);
    for (const Herd& h : sim.livestock.herds)
      if (h.farm >= 0 && milkers(h) > 0) herdHere[(size_t)h.farm] = 1;
    auto worth = [&](const Agent& a) { return (a.workB >= 0 && herdHere[(size_t)a.workB] ? 0 : 100) + 10 * (int)a.rank + (int)(sim.families.age(a.person) / 10.f); };
    std::stable_sort(from.begin(), from.end(), [&](const Agent* a, const Agent* b) { return worth(*a) < worth(*b); });
    int more = std::min(want - have, 1 + want / 4);
    for (size_t k = 0; k < from.size() && more > 0; ++k) {
      const int farm = from[k]->workB;
      if (farm >= 0 && onFarm[(size_t)farm] < kFarmKeeps) continue;  // it has sent somebody tonight
      if (farm >= 0) --onFarm[(size_t)farm];
      sim.changeTrade(*from[k], maid), --more;
    }
    if (have > want + 2) sim.changeTrade(*maids[(size_t)t].back(), farmer);  // there is not milk enough for all of them
  }
  // ---- milkmen
  for (Round& r : rounds) {
    if (r.milkman < 0) continue;
    const Agent& a = sim.agents[(size_t)r.milkman];
    if (!a.alive || a.person != r.milkmanWas || a.occ != man || a.settlement != r.town) r.milkman = -1, r.milkmanWas = kNoPerson;
  }
  auto takeOver = [&](Agent& a) {
    Round* free = nullptr;
    for (Round& r : rounds)
      if (r.milkman < 0 && r.town == a.settlement && (!free || r.regulars.size() > free->regulars.size())) free = &r;
    if (!free) rounds.push_back({}), free = &rounds.back(), free->town = a.settlement;
    free->milkman = (int)a.id, free->milkmanWas = a.person;
  };
  for (Agent& a : sim.agents)
    if (a.alive && a.occ == man && man >= 0 && !roundOf((int)a.id)) takeOver(a);
  for (int t = 0; t < S && man >= 0; ++t) {
    int homes = 0, men = 0, regulars = 0;
    for (int h : sim.homes_[(size_t)t]) homes += drinkers(sim, h) > 0;
    for (const Round& r : rounds)
      if (r.town == t) regulars += (int)r.regulars.size(), men += r.milkman >= 0;
    // one more when the others have about all they can walk to, and for a round that nobody walks
    const int want = std::max(homes >= 50 ? 1 : 0, (int)std::lround(0.8f * (float)homes / kRegulars));
    if (men >= want || regulars * 4 < men * kRegulars * 3 || (men > 0 && (day + t) % 3 != 0)) continue;
    Agent* best = nullptr;
    auto living = [](const Agent& a) { return a.income + 0.1f * a.coin; };
    for (Agent& a : sim.agents) {
      const Occupation& oc = sim.jobs.occ(a.occ);
      const JobDef& g = sim.jobs.at(a.job);
      if (!a.alive || a.settlement != t || a.travelPhase != 0 || a.spell || a.fetching || g.appointed || g.closed || g.underworld || oc.steady || oc.herd != SK_none || oc.dairy || oc.begs || sim.feuds.prisoner(a)) continue;
      if (day - a.tradeSince < 12 || sim.world.settlements[(size_t)t].occCounts[a.occ] < 3 || sim.villageOf(a) >= 0 || !sim.suits(sim.families.person(a.person), man) || sim.isBuilder(a)) continue;
      if (!best || living(a) < living(*best)) best = &a;
    }
    if (best && sim.changeTrade(*best, man)) takeOver(*best);
  }
  // Nobody new for a round that is left behind: whoever walks the shortest in that town takes it over, if it is the longer one,
  // with as many of their own regulars as fit. The rest of those wait for the next milkman.
  for (Round& left : rounds) {
    if (left.milkman >= 0 || left.regulars.empty()) continue;
    Round* least = nullptr;
    for (Round& r : rounds)
      if (r.milkman >= 0 && r.town == left.town && r.regulars.size() < left.regulars.size() && (!least || r.regulars.size() < least->regulars.size())) least = &r;
    if (!least) continue;
    std::swap(left.milkman, least->milkman), std::swap(left.milkmanWas, least->milkmanWas);
    std::swap(left.doneOn, least->doneOn), std::swap(left.eveningOn, least->eveningOn);
    while (!least->regulars.empty() && left.regulars.size() < (size_t)kRegulars) left.regulars.push_back(least->regulars.back()), least->regulars.pop_back();
  }
  std::erase_if(rounds, [](const Round& r) { return r.milkman < 0 && r.regulars.empty(); });
  for (Round& r : rounds) {  // households that moved out, or where nobody drinks milk any more
    const size_t was = r.regulars.size();
    std::erase_if(r.regulars, [&](const Regular& g) { return drinkers(sim, g.home) == 0; });
    today.lost += (int)(was - r.regulars.size());
    order(sim, r);
  }
}

// ============================================================ milking

// At dawn every maid gets the herds nearest to her farm, until she has as many beasts as she can milk.
void Dairy::shareHerds(Sim& sim) {
  milkings.clear();
  std::vector<int> left;
  std::vector<int> need(sim.world.settlements.size(), 0), maids(need);
  for (const Herd& h : sim.livestock.herds) left.push_back(milkers(h)), need[(size_t)h.town] += left.back();
  auto free = [&](const Agent& a) { return a.alive && sim.jobs.occ(a.occ).dairy == DW_milks && !a.hallDay && !a.spell && !sim.feuds.prisoner(a); };
  for (const Agent& a : sim.agents) maids[a.settlement] += free(a);
  for (const Agent& a : sim.agents) {
    if (!free(a)) continue;
    const int fair = (need[a.settlement] + maids[a.settlement] - 1) / maids[a.settlement];
    int room = std::clamp(fair, 10, kMostAnimals);
    Milking k;
    k.maid = (int)a.id, k.maidWas = a.person;
    const int home = a.workB >= 0 ? a.workB : a.homeB;
    if (home < 0) continue;
    Vec2 at{sim.world.buildings[(size_t)home].x, sim.world.buildings[(size_t)home].y};
    while (room > 0) {
      int best = -1;
      float bd = 1e30f;
      for (size_t i = 0; i < left.size(); ++i) {
        const Herd& h = sim.livestock.herds[i];
        if (left[i] <= 0 || h.town != a.settlement) continue;
        if (const float d = dist2(at, sim.placeOfHerd(h)); d < bd) bd = d, best = (int)i;
      }
      if (best < 0) break;
      const int n = std::min(room, left[(size_t)best]);
      left[(size_t)best] -= n, room -= n;
      k.stops.push_back({sim.livestock.herds[(size_t)best].id, n});
      at = sim.placeOfHerd(sim.livestock.herds[(size_t)best]);
    }
    if (!k.stops.empty()) milkings.push_back(std::move(k));
  }
}

static Herd* herdById(Sim& sim, uint32_t id) {
  for (Herd& h : sim.livestock.herds)
    if (h.id == id) return &h;
  return nullptr;
}

void Dairy::goOn(Sim& sim, Milking& k, Agent& maid) {
  k.until = 0;
  const Herd* h = nullptr;
  while (k.at < k.stops.size() && !(h = herdById(sim, k.stops[k.at].herd))) ++k.at;
  if (!h || sim.hour() >= kLastMilking) {
    k.out = false, k.done = true;
    release(maid);
    return;
  }
  const Vec2 mid = sim.placeOfHerd(*h);
  Vec2 at = mid;
  for (int i = 0; i < 8; ++i) {  // among the beasts, a few steps from the keeper
    const float ang = 6.2832f * hashFloat((int)maid.id, (int)h->id + i, 6421);
    const Vec2 p{mid.x + std::cos(ang) * 3.5f, mid.y + std::sin(ang) * 3.5f};
    if (sim.world.blocked(p.x, p.y, 0.5f) || sim.world.isWaterCell(sim.world.toCell(p.x), sim.world.toCell(p.y))) continue;
    at = p;
    break;
  }
  walk(sim, maid, -1, at);
}

void Dairy::milk(Sim& sim, Milking& k, Agent& maid) {
  const Milking::Stop stop = k.stops[k.at];
  Herd* h = herdById(sim, stop.herd);
  const int res = milkOf(sim);
  if (!h || h->milkers <= 0) return;
  float q = std::min(h->milk, h->fresh * (float)stop.animals / (float)h->milkers);
  if (q <= 0) return;
  h->milk -= q;
  Settlement& town = sim.world.settlements[(size_t)h->town];
  town.supplyToday[(size_t)res] += q;
  today.milked += q, all.milked += q;
  Agent* keeper = h->keeper >= 0 ? &sim.agents[(size_t)h->keeper] : nullptr;
  if (keeper && keeper->alive && keeper->person == h->keeperWas) {
    const float fee = kFee * q * sim.priceOf(h->town, res);
    if (maid.coin - fee >= 1.f) {
      maid.coin -= fee, maid.earned -= fee;
      keeper->coin += fee, keeper->earned += fee;
    } else {  // without the coin she leaves him his share in the pail
      Sim::stow(*keeper, res, q * kFee);
      q *= 1.f - kFee;
    }
    today.fees += fee, all.fees += fee;
  }
  Sim::stow(maid, res, q);
  maid.offered += (float)stop.animals / (float)kAnimals;
}

// ============================================================ the round

void Dairy::finish(Sim& sim, Round& r) {
  Agent* a = r.milkman >= 0 ? &sim.agents[(size_t)r.milkman] : nullptr;
  if (a && a->person == r.milkmanWas) release(*a);
  r.stage = Round::Rest, r.until = 0, r.to = -1;
  if (!r.today.empty()) r.missed = r.today.front();
  r.today.clear(), r.farmsSeen.clear();
}

void Dairy::setOut(Sim& sim, Round& r, Agent& man) {
  r.doneOn = sim.day(), r.began = sim.minute(), r.until = 0;
  r.today.clear(), r.farmsSeen.clear();
  for (const Regular& g : r.regulars)
    if (wanted(sim, g.home) >= kWorthAVisit) r.today.push_back(g.home);
  // he begins where the milk ran out yesterday
  if (const auto it = std::find(r.today.begin(), r.today.end(), r.missed); it != r.today.end()) std::rotate(r.today.begin(), it, r.today.end());
  r.missed = -1;
  man.fetching = true;
  if (!toFarm(sim, r, man)) nextDoor(sim, r, man);
}

// To the farm where most milk is waiting, if it is not much further than another, so that every maid sells some; or, when no maid has any, to the market.
bool Dairy::toFarm(Sim& sim, Round& r, Agent& man) {
  const int res = milkOf(sim);
  float need = kPerDoor * (float)std::min(kDoorsToAsk, kRegulars - (int)r.regulars.size() + 4) - Sim::stored(man, res);
  for (int h : r.today) need += wanted(sim, h);
  if (need < 0.5f || (int)r.farmsSeen.size() >= kMostFarms) return false;
  const float price = sim.priceOf(r.town, res) * kMakerPrice;
  Settlement& town = sim.world.settlements[(size_t)r.town];
  if (const float lack = kFoodCoin + need * price - man.coin; lack > 0) {  // the stallkeepers advance it, as they do for other makers
    const float slate = (float)std::min<double>({(double)lack, (double)(2.f * need * price - man.slate), std::max(0.0, town.marketCoin) * 0.05});
    if (slate > 0) town.marketCoin -= slate, man.coin += slate, man.slate += slate;
  }
  if (man.coin < kFoodCoin + 0.5f * price) return false;
  std::vector<std::pair<int, float>> farms;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.settlement != r.town || a.storeB < 0 || sim.jobs.occ(a.occ).dairy != DW_milks) continue;
    const float q = Sim::stored(a, res);
    if (q < 0.1f || std::find(r.farmsSeen.begin(), r.farmsSeen.end(), a.storeB) != r.farmsSeen.end()) continue;
    const auto it = std::find_if(farms.begin(), farms.end(), [&](const auto& f) { return f.first == a.storeB; });
    if (it == farms.end()) farms.push_back({a.storeB, q});
    else it->second += q;
  }
  int best = -1;
  float most = 0;
  for (const auto& [b, q] : farms) {
    const Building& f = sim.world.buildings[(size_t)b];
    const float worth = std::min(q, 4.f * need) / (kFarmNear + std::sqrt(dist2({f.x, f.y}, {man.x, man.y})));
    if (worth > most) best = b, most = worth;
  }
  if (best < 0) {
    if (r.farmsSeen.size() || town.marketStalls.empty() || town.marketStock[(size_t)res] < 1.f) return false;
    best = town.marketStalls[(size_t)res % town.marketStalls.size()];
    for (int b : town.marketStalls)
      if (sim.world.buildings[(size_t)b].stallRes == res) best = b;
  }
  r.stage = Round::Fetch, r.to = best, r.until = 0;
  r.farmsSeen.push_back(best);
  walk(sim, man, best, {});
  return true;
}

void Dairy::load(Sim& sim, Round& r, Agent& man) {
  const int res = milkOf(sim);
  float need = kPerDoor * (float)std::min(kDoorsToAsk, kRegulars - (int)r.regulars.size() + 4) - Sim::stored(man, res);
  for (int h : r.today) need += wanted(sim, h);
  const float list = sim.priceOf(r.town, res);
  Settlement& town = sim.world.settlements[(size_t)r.town];
  auto buy = [&](float has, float price) {
    const float q = std::max(0.f, std::min({has, need, (man.coin - kFoodCoin) / price}));
    man.coin -= q * price, man.earned -= q * price;
    Sim::stow(man, res, q);
    need -= q;
    return q;
  };
  if (sim.world.buildings[(size_t)r.to].kind == BK_stall) {
    const float q = buy(town.marketStock[(size_t)res], list);
    town.marketStock[(size_t)res] -= q, town.marketCoin += q * list;
    return;
  }
  for (Agent& a : sim.agents) {
    if (!a.alive || a.storeB != r.to || sim.jobs.occ(a.occ).dairy != DW_milks) continue;
    const float price = list * kMakerPrice, q = buy(Sim::stored(a, res), price), coin = q * price;
    if (q <= 0) continue;
    Sim::stow(a, res, -q);
    a.coin += coin, a.earned += coin;
    sim.dayMakerSales_ += coin;
    sim.paySlate(a, coin * kSlateShare);
  }
}

// To the next of his regulars, and when they are all served to the nearest door where nobody has asked lately.
void Dairy::nextDoor(Sim& sim, Round& r, Agent& man) {
  r.until = 0;
  const bool empty = Sim::stored(man, milkOf(sim)) < 0.05f;
  const int h = sim.hour();
  if (empty || !sim.inShift(man, h)) return finish(sim, r);
  int to = -1;
  if (!r.today.empty()) {
    r.stage = Round::Deliver, to = r.today.front();
  } else {
    r.stage = Round::Ask;
    float bd = 1e30f;
    std::vector<char> taken(sim.world.buildings.size(), 0);
    for (const Round& o : rounds) {
      for (const Regular& g : o.regulars) taken[(size_t)g.home] = 1;
      if (&o != &r && o.stage == Round::Ask && o.to >= 0) taken[(size_t)o.to] = 1;
    }
    for (int b : sim.homes_[(size_t)r.town]) {
      if (taken[(size_t)b] || askAgain_[(size_t)b] > sim.minute() / 60 || livesAt_[(size_t)b].empty()) continue;
      const Building& x = sim.world.buildings[(size_t)b];
      if (const float d = dist2({x.doorX, x.doorY}, {man.x, man.y}); d < bd) bd = d, to = b;
    }
    if (to < 0) return finish(sim, r);
  }
  r.to = to;
  walk(sim, man, -1, doorstep(sim.world.buildings[(size_t)to]));
}

float Dairy::sell(Sim& sim, Agent& man, int home, float least) {
  const int res = milkOf(sim), k = milkWant(sim);
  if (k < 0) return 0;
  Settlement& town = sim.world.settlements[man.settlement];
  const float price = sim.priceOf(man.settlement, res) * kDoorPrice;
  Agent* purse = nullptr;  // who has none pays out of that of the household
  for (int i : livesAt_[(size_t)home])
    if (Agent& a = sim.agents[(size_t)i]; a.alive && a.homeB == home && (!purse || a.coin > purse->coin)) purse = &a;
  float sold = 0;
  for (int i : livesAt_[(size_t)home]) {
    Agent& a = sim.agents[(size_t)i];
    if (!a.alive || a.homeB != home || (size_t)k >= a.wear.size() || a.wear[(size_t)k] == Agent::kNoUse) continue;
    const float q = std::min(1.f - (float)a.wear[(size_t)k] / kFullJug, Sim::stored(man, res));
    if (q < least) continue;
    const float coin = q * price;
    Agent* pays = a.coin >= kFoodCoin + coin ? &a : purse;
    if (!pays || pays->coin < kFoodCoin + coin) continue;
    pays->coin -= coin;
    man.coin += coin, man.earned += coin;
    if (a.wear[(size_t)k] > 0) town.demandToday[(size_t)res] += q;  // an empty jug was counted the night it ran dry
    a.wear[(size_t)k] = (uint8_t)std::min(kFullJug, (float)a.wear[(size_t)k] + q * kFullJug + 0.5f);
    Sim::stow(man, res, -q);
    sold += q;
    sim.sales.sold(sim, man, res, q, coin, Sales::Households);
    sim.daySold_ += coin, sim.dayMakerSales_ += coin;
    today.takings += coin, all.takings += coin;
    sim.paySlate(man, coin * kSlateShare);
  }
  today.delivered += sold, all.delivered += sold;
  return sold;
}

void Dairy::serve(Sim& sim, Round& r, Agent& man) {
  const int home = r.to;
  const bool enough = Sim::stored(man, milkOf(sim)) >= 0.5f * wanted(sim, home);
  const float sold = sell(sim, man, home, 0.02f);
  ++today.visits, ++all.visits;
  if (!enough && sold <= 0) return;  // he comes here first tomorrow
  if (!r.today.empty()) r.today.erase(r.today.begin());
  const auto it = std::find_if(r.regulars.begin(), r.regulars.end(), [&](const Regular& g) { return g.home == home; });
  if (it == r.regulars.end()) return;
  it->unpaid = sold > 0 ? 0 : it->unpaid + 1;
  if (it->unpaid >= 3) r.regulars.erase(it), askAgain_[(size_t)home] = (sim.day() + 10) * 24, ++today.lost, ++all.lost;
}

void Dairy::knock(Sim& sim, Round& r, Agent& man) {
  const int home = r.to, day = sim.day();
  ++today.knocks, ++all.knocks;
  const std::vector<int>& there = livesAt_[(size_t)home];
  const auto opens = std::find_if(there.begin(), there.end(), [&](int i) { return isIn(sim, sim.agents[(size_t)i], home); });
  if (opens == there.end()) {
    askAgain_[(size_t)home] = day * 24 + (sim.hour() < kEvening ? kEvening : 24);
    ++today.nobodyIn, ++all.nobodyIn;
    return;
  }
  Agent& a = sim.agents[(size_t)*opens];
  a.belonging = std::min(100.f, a.belonging + 1.f), man.belonging = std::min(100.f, man.belonging + 1.f);
  const int people = drinkers(sim, home);
  if (people == 0) {  // nobody here drinks milk, and he will remember it for a while
    askAgain_[(size_t)home] = (day + 20) * 24;
    return;
  }
  askAgain_[(size_t)home] = (day + 3 + (int)(hash64((uint64_t)home * 31u + (uint64_t)day) % 3)) * 24;
  if (wanted(sim, home) < 0.3f * (float)people || sell(sim, man, home, 0.1f) <= 0) return;  // they have enough, or no coin
  ++today.sales, ++all.sales;
  if ((int)r.regulars.size() >= kRegulars || onRound(home) || hashFloat(home, day, 6422) > 0.6f) return;
  r.regulars.push_back({home, 0});
  ++today.won, ++all.won;
}

// ============================================================ every minute

void Dairy::minute(Sim& sim) {
  if (milkOf(sim) < 0) return;
  const int32_t m = sim.minute();
  const int h = sim.hour(), day = sim.day();
  if (sharedOn_ != day && h >= 5 && h < kLastMilking) {
    sharedOn_ = day;
    for (Milking& k : milkings)  // only after a jump in time
      if (Agent& a = sim.agents[(size_t)k.maid]; k.out && a.person == k.maidWas) release(a);
    countHomes(sim);
    shareHerds(sim);
  }
  if (sharedOn_ != day) return;
  for (Milking& k : milkings) {
    Agent& a = sim.agents[(size_t)k.maid];
    if (k.done) continue;
    if (!a.alive || a.person != k.maidWas || (k.out && (m < k.began || m - k.began > kLongest || sim.feuds.prisoner(a)))) {
      if (k.out && a.person == k.maidWas) release(a);
      k.out = false, k.done = true;
      continue;
    }
    if (!k.out) {
      if (m % 5 != 0 || h >= kLastMilking || !canGo(sim, a)) continue;
      k.out = true, k.began = m;
      a.fetching = true;
      goOn(sim, k, a);
      continue;
    }
    if (a.inCombat || a.spell || a.moving) continue;
    if (a.loc != LOC_errand) {  // something came between
      goOn(sim, k, a);
      continue;
    }
    if (k.until == 0) k.until = m + (int32_t)((float)(kMilkMinutes * k.stops[k.at].animals) * (a.toolWear >= 1.f ? 1.5f : 1.f) * (1.2f - 0.4f * a.skill / 100.f));
    if (const Herd* herd = herdById(sim, k.stops[k.at].herd)) {
      const Vec2 mid = sim.placeOfHerd(*herd);
      a.yaw = std::atan2(mid.y - a.y, mid.x - a.x);
    }
    work(sim, a);
    if (m < k.until) continue;
    milk(sim, k, a);
    ++k.at;
    goOn(sim, k, a);
  }
  for (Round& r : rounds) {
    if (r.milkman < 0) continue;
    Agent& a = sim.agents[(size_t)r.milkman];
    if (r.stage == Round::Rest) {
      if (m % 5 != 0 || a.person != r.milkmanWas || sim.jobs.occ(a.occ).dairy != DW_delivers || !canGo(sim, a)) continue;
      if (r.doneOn != day) {
        setOut(sim, r, a);
      } else if (h >= kEvening && r.eveningOn != day) {  // with what is left in the can
        r.eveningOn = day, r.began = m;
        a.fetching = true;
        nextDoor(sim, r, a);
      }
      continue;
    }
    if (!a.alive || a.person != r.milkmanWas || m < r.began || m - r.began > kLongest || sim.feuds.prisoner(a)) {
      finish(sim, r);
      continue;
    }
    if (a.inCombat || a.spell || a.moving) continue;
    if (a.loc != LOC_errand) {
      const bool door = r.stage != Round::Fetch;
      walk(sim, a, door ? -1 : r.to, door ? doorstep(sim.world.buildings[(size_t)r.to]) : Vec2{});
      continue;
    }
    if (r.until == 0) {
      r.until = m + (r.stage == Round::Fetch ? kLoadMinutes : r.stage == Round::Deliver ? kDoorMinutes : kKnockMinutes);
      if (r.stage != Round::Fetch) a.yaw = sim.world.buildings[(size_t)r.to].rot + 3.14159f;
    }
    work(sim, a);
    if (r.stage == Round::Ask) a.activity = ACT_social;
    if (m < r.until) continue;
    if (r.stage == Round::Fetch) {
      load(sim, r, a);
      if (!toFarm(sim, r, a)) nextDoor(sim, r, a);
    } else {
      if (r.stage == Round::Deliver) {
        const size_t before = r.today.size();
        serve(sim, r, a);
        if (r.today.size() == before) {  // the can is empty
          finish(sim, r);
          continue;
        }
      } else {
        knock(sim, r, a);
      }
      nextDoor(sim, r, a);
    }
  }
}

std::string Dairy::workText(const Sim& sim, const Agent& a) const {
  if (const Milking* k = milkingOf((int)a.id)) {
    const Herd* h = nullptr;
    for (const Herd& x : sim.livestock.herds)
      if (k->at < k->stops.size() && x.id == k->stops[k->at].herd) h = &x;
    if (!h) return "going back to the dairy";
    const std::string whose = h->keeper >= 0 ? " of " + sim.agents[(size_t)h->keeper].name : std::string();
    return (k->until > 0 ? "milking the " : "going to milk the ") + std::string(h->kind == SK_cattle ? "cows" : stock(h->kind).many) + whose;
  }
  const Round* r = roundOf((int)a.id);
  if (!r || r->stage == Round::Rest) return {};
  if (r->stage == Round::Fetch) return sim.world.buildings[(size_t)r->to].kind == BK_stall ? "fetching milk from the market" : "fetching milk from the dairymaids";
  if (r->stage == Round::Ask) return "asking from door to door who needs milk";
  return util::fmt("on the milk round, with %d houses to go", (int)r->today.size());
}
