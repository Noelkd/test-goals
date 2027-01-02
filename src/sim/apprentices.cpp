#include "sim/apprentices.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/xml.h"
#include "sim/sim.h"

namespace {
constexpr int kLeaveFrom = 7, kLeaveUntil = 11;  // o'clock, when somebody sets off on a long walk
constexpr int kWorkFrom = 7, kWorkUntil = 17, kUpFrom = 6, kBedAt = 21;
constexpr int kMealEvery = 6 * 60;
constexpr float kMasterSkill = 35.f;
constexpr float kMasterKeeps = 6.f;              // coins that no master spends on a gift
constexpr int kPatience = 12;                    // days before somebody who never got away is let off

int living(const Sim& sim, int town, int village, int occ) {
  int n = 0;
  for (const Agent& a : sim.agents) n += a.alive && a.occ == occ && a.settlement == town && sim.villageOf(a) == village;
  return n;
}

int nearestTown(const Sim& sim, const Agent& a) {
  int best = a.settlement;
  float d = 1e30f;
  for (const Settlement& s : sim.world.settlements)
    if (const float q = dist2(s.center, {a.x, a.y}); q < d) d = q, best = s.id;
  return best;
}
}  // namespace

bool VillageRules::load(const std::string& assetsDir, const Jobs& jobs, std::string& err) {
  const std::string path = util::pathJoin(assetsDir, "economy/villages.xml");
  xml::Node root;
  if (!xml::parseFile(path, root, err)) return false;
  if (root.tag != "villages") return err = path + ": root element must be <villages>", false;
  *this = {};
  bool good = true;
  auto number = [&](const xml::Node& n, const char* key, float usual, float least, float most) {
    const std::string s = n.attr(key);
    if (s.empty()) return usual;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || *end || !(v >= least && v <= most)) good = false, err = path + ": bad value '" + s + "' for " + key;
    return v;
  };
  elders = (int)number(root, "elders", (float)elders, 0, 12), elderAge = (int)number(root, "elder-age", (float)elderAge, 20, 100);
  every = (int)number(root, "gather-every", (float)every, 1, 1000), hour = (int)number(root, "gather-hour", (float)hour, 8, 20), comers = (int)number(root, "comers", (float)comers, 1, 27);
  full = number(root, "full", full, 0, 10), plot = number(root, "plot", plot, 0, 10);
  helpers = (int)number(root, "helpers", (float)helpers, 1, 50), helpFrom = (int)number(root, "help-from", (float)helpFrom, 0, 23), helpUntil = (int)number(root, "help-until", (float)helpUntil, 1, 24);
  if (const xml::Node* t = root.child("training")) {
    fee = number(*t, "fee", fee, 0, 1000), bound = (int)number(*t, "bound", (float)bound, 0, 10000), learned = number(*t, "learned", learned, 0, 100);
    youngest = number(*t, "youngest", youngest, 10, 90), oldest = number(*t, "oldest", oldest, 10, 90);
  }
  for (const xml::Node* n : root.childrenOf("trade")) {
    Trade t;
    t.occ = jobs.occIndex(n->attr("id"));
    if (t.occ < 0) return err = path + ": unknown trade '" + n->attr("id") + "'", false;
    t.village = (int)number(*n, "village", 0, 0, 100), t.town = (int)number(*n, "town", 0, 0, 100), t.days = (int)number(*n, "days", 10, 1, 1000);
    t.papers = n->attr("papers") == "true";
    trades.push_back(t);
  }
  return good;
}

void Apprentices::found() { all.clear(), bound_.clear(), tally = {}; }

const Apprentices::Training* Apprentices::of(PersonId who) const {
  for (const Training& t : all)
    if (t.who == who) return &t;
  return nullptr;
}

const Apprentices::Training* Apprentices::of(const Agent& a) const { return all.empty() ? nullptr : of(a.person); }

bool Apprentices::bound(PersonId who, int day) const {
  const auto it = bound_.find(who);
  return it != bound_.end() && day < it->second;
}

bool Apprentices::wantedAt(int occ) const {
  return std::any_of(rules.trades.begin(), rules.trades.end(), [&](const VillageRules::Trade& t) { return t.occ == occ && t.village > 0; });
}

bool Apprentices::teaches(PersonId who) const {
  return std::any_of(all.begin(), all.end(), [&](const Training& t) { return t.master == who && t.stage != Training::Returning; });
}

std::vector<int> Apprentices::missing(const Sim& sim, int town, int village) const {
  std::vector<int> out;
  for (const VillageRules::Trade& t : rules.trades) {
    if (std::any_of(all.begin(), all.end(), [&](const Training& x) { return x.town == town && x.village == village && x.occ == t.occ; })) continue;
    const int have = living(sim, town, village, t.occ), want = village >= 0 ? t.village : t.town;
    if (have < want) out.push_back(t.occ);
    else if (t.papers && village < 0 && have < 6 && std::max(sim.contracts.waitDays(town, Contracts::Lease), sim.contracts.waitDays(town, Contracts::Title)) > 1.f) out.push_back(t.occ);
  }
  return out;
}

int Apprentices::send(Sim& sim, int town, int village, PersonId* who) {
  for (int occ : missing(sim, town, village))
    if (choose(sim, town, village, occ, who)) return occ;
  return -1;
}

// The nearest one with a good hand and nobody else to teach.
int Apprentices::masterFor(const Sim& sim, int town, int occ, PersonId notThis) const {
  int best = -1;
  float bestV = 1e30f;
  for (const Agent& m : sim.agents) {
    if (!m.alive || m.occ != occ || m.skill < kMasterSkill || m.homeB < 0 || m.person == notThis || m.spell || of(m) || sim.expeditions.out(m) || sim.gold.out(m) || sim.feuds.prisoner(m)) continue;
    if (teaches(m.person)) continue;
    const float v = dist(sim.world.settlements[(size_t)town].center, sim.world.settlements[m.settlement].center) - 10.f * m.skill;
    if (v < bestV) bestV = v, best = (int)m.id;
  }
  return best;
}

bool Apprentices::choose(Sim& sim, int town, int village, int occ, PersonId* who) {
  const auto rule = std::find_if(rules.trades.begin(), rules.trades.end(), [&](const VillageRules::Trade& t) { return t.occ == occ; });
  const int days = rule == rules.trades.end() ? 10 : rule->days;
  const double half = 0.5 * rules.fee * days;
  const Settlement& s = sim.world.settlements[(size_t)town];
  if (s.treasury < 2 * half + 0.5 * s.population) return false;
  const Families& f = sim.families;
  const Agent* best = nullptr;
  float bestV = 0;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.settlement != town || sim.villageOf(a) != village || !a.person || a.spell || a.inCombat || a.travelPhase != 0 || a.patrolDuty || a.occ == occ || a.rank > 1) continue;
    const float age = f.age(a.person);
    const JobDef& g = sim.jobs.at(a.job);
    const Occupation& o = sim.jobs.occ(a.occ);
    if (age < rules.youngest || age > rules.oldest || f.spouseOf(a.person) || f.person(a.person).house >= 0 || g.appointed || g.closed || g.underworld || !sim.suits(f.person(a.person), occ)) continue;
    if (o.herd != SK_none || o.dairy || o.shop || a.boat >= 0 || a.tavern >= 0 || of(a) || bound(a.person, sim.day()) || sim.debts.of(a.person) || sim.expeditions.out(a) || sim.gold.out(a) || sim.feuds.prisoner(a)) continue;
    if (s.occCounts[a.occ] < 2) continue;  // nor the last of another trade
    bool others = false;               // who feed the household meanwhile
    for (PersonId id : f.atHome(a.homeB)) others |= id != a.person && f.person(id).agent >= 0;
    if (!others) continue;
    const Person& p = f.person(a.person);
    float v = 1.f + hashFloat((int)a.person, sim.day(), 9411) - 0.05f * a.income - 0.05f * std::fabs(age - 16.f);
    for (PersonId q : {p.father, p.mother})
      if (const int t = f.person(q).trade; t >= 0 && sim.jobs.occ(t).guild == sim.jobs.occ(occ).guild) v += 1.f;  // it runs in the family
    if (!best || v > bestV) bestV = v, best = &a;
  }
  if (!best) return ++tally.noYouth, false;
  const int master = masterFor(sim, town, occ, best->person);
  if (master < 0) return ++tally.noMaster, false;
  Training t;
  t.who = best->person, t.agent = (int)best->id, t.town = town, t.village = village, t.occ = occ;
  t.master = sim.agents[(size_t)master].person, t.at = sim.agents[(size_t)master].settlement;
  t.since = sim.day(), t.days = days, t.fee = half;
  all.push_back(t);
  ++tally.chosen;
  sim.contracts.askIndenture(sim, t.who, t.master, town, occ, days, (float)(2 * half));
  if (who) *who = t.who;
  return true;
}

// Through the streets, along the roads, and to that door.
bool Apprentices::walk(Sim& sim, Training& t, Agent& a, int building) {
  if (a.loc == LOC_errand && !a.moving && a.locBuilding == building) return true;
  if (a.moving && a.moveBuilding == building && a.moveTo == LOC_errand) return false;
  const World& w = sim.world;
  const Building& b = w.buildings[(size_t)building];
  const int from = t.stage == Training::Learning ? t.at : nearestTown(sim, a), to = b.settlement;
  const Building* out = a.locBuilding >= 0 ? &w.buildings[(size_t)a.locBuilding] : nullptr;
  const int village = out ? out->village : w.villageNear(from, {a.x, a.y});
  const int node = out && out->doorNode >= 0 ? out->doorNode : sim.nearestStreetNode(w.place(from, village), a.x, a.y);
  std::vector<Vec2> path{{a.x, a.y}};
  if (out && a.room >= 0) path.push_back({out->doorX, out->doorY});
  if (from == to) {
    w.way(from, village, node, b.village, b.doorNode, path);
  } else {
    w.way(from, village, node, -1, 0, path);
    if (!sim.roadTo(from, to, path)) return false;
    w.way(to, -1, 0, b.village, b.doorNode, path);
  }
  path.push_back({b.doorX, b.doorY});
  if (t.stage == Training::Going)
    for (size_t i = 1; i < path.size(); ++i) tally.walked += dist(path[i - 1], path[i]);
  a.path = std::move(path), a.pathIdx = 0, a.faceLeg = -1;
  a.moving = true, a.moveTo = LOC_errand, a.moveBuilding = building;
  a.loc = LOC_none, a.locBuilding = -1, a.room = -1, a.lying = false;
  a.activity = ACT_walk, a.busyUntil = sim.minute();
  return false;
}

// At the master's table, or from the bag on the way. The master buys what is eaten.
void Apprentices::board(Sim& sim, Training& t, Agent& a) {
  t.ate = sim.minute();
  a.thirst = 0;
  if (a.larder < sim.econ.mealFoodUnits) {
    Settlement& s = sim.world.settlements[(size_t)(t.stage == Training::Learning ? t.at : nearestTown(sim, a))];
    int cheap = -1;
    float price = 1e30f;
    for (int f : sim.econ.foods())
      if (const float p = sim.priceOf(s.id, f) / sim.econ.def(f).nutrition; s.marketStock[(size_t)f] >= 1.f && p < price && (cheap < 0 || !sim.econ.def(f).raw)) price = p, cheap = f;
    if (cheap < 0) return;
    const int m = sim.families.person(t.master).agent;
    float& purse = m >= 0 && t.stage == Training::Learning ? sim.agents[(size_t)m].coin : a.coin;
    const float cost = std::min(std::max(0.f, purse), sim.econ.mealFoodUnits * price), q = sim.econ.mealFoodUnits / sim.econ.def(cheap).nutrition;
    purse -= cost, s.marketCoin += cost, s.marketStock[(size_t)cheap] -= q, s.demandToday[(size_t)cheap] += q;
    a.larder += sim.econ.mealFoodUnits;
    tally.board += cost;
  }
  sim.eatOutside(a);
}

// The master buys it at the market of the town, as a parting gift. What their purse does not allow is paid by the town that sent them.
void Apprentices::firstTool(Sim& sim, Training& t) {
  const int tool = sim.jobs.occ(t.occ).tool, m = sim.families.person(t.master).agent;
  if (tool < 0 || tool == sim.econ.horses) return;
  Settlement& s = sim.world.settlements[(size_t)t.at];
  int got = -1;
  for (int k : sim.econ.kindsOf(tool))
    if (s.marketStock[(size_t)k] >= 1.f && (got < 0 || sim.priceOf(s.id, k) < sim.priceOf(s.id, got))) got = k;
  Agent* master = m >= 0 && sim.agents[(size_t)m].alive ? &sim.agents[(size_t)m] : nullptr;
  double& chest = sim.world.settlements[(size_t)t.town].treasury;
  const float price = got >= 0 ? sim.priceOf(s.id, got) : 0.f, own = master ? std::clamp(master->coin - kMasterKeeps, 0.f, price) : 0.f, rest = price - own;
  if (got < 0 || (rest > 0.f && chest < rest)) return void(++tally.without);
  if (master) master->coin -= own;
  chest -= rest, s.marketCoin += price, s.marketStock[(size_t)got] -= 1.f;
  sim.daySold_ += price, sim.retail_[(size_t)s.id * (size_t)sim.econ.count() + (size_t)got] += 1.f;
  s.demandToday[(size_t)got] += 1.f;
  t.tool = true, ++tally.tools, tally.byMaster += own, tally.byTown += rest;
}

void Apprentices::arriveHome(Sim& sim, Training& t, Agent& a) {
  a.fetching = false, a.lodgesB = -1, a.lying = false, a.room = -1;
  a.loc = LOC_none, a.activity = ACT_idle, a.busyUntil = sim.minute();
  if (t.paper) sim.contracts.end(t.paper, sim.day());
  if (!t.taught) return void(++tally.failed);
  sim.changeTrade(a, t.occ);
  a.skill = std::max(a.skill, rules.learned);
  if (t.tool) {
    sim.heirlooms.sellTool(sim, a);  // an old one they had already
    a.toolWear = 0, a.toolAsked = a.toolMended = false;
  }
  bound_[t.who] = sim.day() + rules.bound;
  ++tally.home;
  const std::string where = sim.world.place(t.town, t.village).name;
  sim.logEvent(0, util::fmt("%s came home to %s as a %s, taught by %s", a.name.c_str(), where.c_str(), util::lower(sim.jobs.occ(t.occ).name).c_str(), sim.families.person(t.master).name().c_str()));
}

void Apprentices::minute(Sim& sim) {
  const int32_t m = sim.minute();
  const int h = sim.hour();
  for (size_t i = 0; i < all.size();) {
    Training& t = all[i];
    Agent& a = sim.agents[(size_t)t.agent];
    if (!a.alive || a.person != t.who) {  // died on the way, or before
      if (t.paper) sim.contracts.end(t.paper, sim.day());
      ++tally.failed;
      all[i] = std::move(all.back()), all.pop_back();
      continue;
    }
    ++i;
    if (t.stage == Training::Signing) {
      if (!t.paper)
        if (const Contracts::Contract* c = sim.contracts.of(Contracts::Indenture, t.who)) t.paper = c->id, t.since = sim.day();
      const int master = sim.families.person(t.master).agent;
      if (!t.paper || sim.day() <= t.since || h < kLeaveFrom || h >= kLeaveUntil || master < 0 || !sim.contracts.free(sim, a)) continue;
      if (Settlement& s = sim.world.settlements[(size_t)t.town]; s.treasury >= t.fee) s.treasury -= t.fee, sim.agents[(size_t)master].coin += (float)t.fee, tally.fees += t.fee;
      t.stage = Training::Going, t.ate = m;
      a.fetching = true, a.listening = -1, a.seated = false;
      ++tally.sent;
    }
    if (a.inCombat || a.spell) continue;
    if (m - t.ate >= kMealEvery && a.hunger > 30.f && a.activity != ACT_sleep) board(sim, t, a);
    if (t.stage == Training::Returning) {
      if (a.homeB < 0 || walk(sim, t, a, a.homeB)) {
        arriveHome(sim, t, a);
        all[i - 1] = std::move(all.back()), all.pop_back(), --i;
      }
      continue;
    }
    const int mi = sim.families.person(t.master).agent;
    const Agent* master = mi >= 0 && sim.agents[(size_t)mi].alive && sim.agents[(size_t)mi].occ == t.occ && sim.agents[(size_t)mi].homeB >= 0 ? &sim.agents[(size_t)mi] : nullptr;
    if (!master) {  // another one takes over, or there is nothing to do but go home
      if (const int next = masterFor(sim, t.at, t.occ, t.who); next >= 0 && sim.agents[(size_t)next].settlement == t.at) t.master = sim.agents[(size_t)next].person;
      else t.stage = Training::Returning, t.taught = t.learnt * 2 >= t.days, a.lodgesB = -1;
      if (t.stage == Training::Returning && t.taught) firstTool(sim, t);
      continue;
    }
    if (t.stage == Training::Going) {
      t.at = master->settlement;
      if (walk(sim, t, a, master->homeB)) t.stage = Training::Learning;
      continue;
    }
    // ---- in the master's house, and at work beside them
    a.lodgesB = master->homeB;
    const bool work = h >= kWorkFrom && h < kWorkUntil;
    const int shop = work && master->workB >= 0 && sim.world.buildings[(size_t)master->workB].settlement == t.at ? master->workB : master->homeB;
    if (!walk(sim, t, a, shop)) continue;
    const uint8_t does = work ? (h % 3 == 0 ? ACT_study : ACT_work) : (h >= kBedAt || h < kUpFrom ? ACT_sleep : ACT_social);
    if (a.activity == ACT_eat && m - t.ate < 20) continue;
    a.activity = does, a.busyUntil = m + 2;
    if (work) a.skill = std::min(rules.learned, a.skill + 0.01f);
  }
}

void Apprentices::night(Sim& sim) {
  const int day = sim.day();
  for (size_t i = 0; i < all.size();) {
    Training& t = all[i];
    if (t.stage == Training::Learning && ++t.learnt >= t.days) {
      Agent& a = sim.agents[(size_t)t.agent];
      if (const int m = sim.families.person(t.master).agent; m >= 0)
        if (Settlement& s = sim.world.settlements[(size_t)t.town]; s.treasury >= t.fee) s.treasury -= t.fee, sim.agents[(size_t)m].coin += (float)t.fee, tally.fees += t.fee;
      t.stage = Training::Returning, t.taught = true, a.lodgesB = -1;
      firstTool(sim, t);
    }
    if (t.stage == Training::Signing && day - t.since > kPatience) {
      if (t.paper) sim.contracts.end(t.paper, day);
      ++tally.failed;
      all[i] = std::move(all.back()), all.pop_back();
      continue;
    }
    ++i;
  }
  for (auto it = bound_.begin(); it != bound_.end();) it = day >= it->second ? bound_.erase(it) : std::next(it);
  for (const Settlement& s : sim.world.settlements)  // in the villages it is the elders who see to it
    if (day % rules.every == s.id % rules.every)
      send(sim, s.id, -1);
}

std::string Apprentices::text(const Sim& sim, const Agent& a) const {
  const Training* t = of(a);
  if (!t || t->stage == Training::Signing) return {};
  const std::string trade = util::lower(sim.jobs.occ(t->occ).name), where = sim.world.settlements[(size_t)t->at].name;
  if (t->stage == Training::Going) return "on the road to " + where + ", to become a " + trade;
  if (t->stage == Training::Returning) return t->taught ? "on the way home, a " + trade + " now" : "on the way home";
  return "learning to be a " + trade + " from " + sim.families.person(t->master).name();
}
