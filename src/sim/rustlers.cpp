#include "sim/rustlers.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kFoodCoin = 3.f;
constexpr int kSetOut = 20, kDark = 21, kLastRaid = 22;   // o'clock
constexpr int kGathering = 8, kFighting = 3;              // minutes
constexpr int kLongest = 230;                             // minutes for a raid
constexpr int kNotice = 6, kNoticeBy = 18;                // o'clock, between which a farmer goes to the hall
constexpr int kTalk = 8;                                  // minutes there
constexpr int kDusk = 19, kDawn = 5;                      // o'clock: a guard's night
constexpr int kTurn = 25;                                 // minutes on one side of the herd
constexpr float kStoreDays = 6.f;                         // of work, that a butcher takes in (livestock.cpp)

Herd* herdWith(Sim& sim, uint32_t id) {
  for (Herd& h : sim.livestock.herds)
    if (h.id == id) return &h;
  return nullptr;
}
const Herd* herdWith(const Sim& sim, uint32_t id) {
  for (const Herd& h : sim.livestock.herds)
    if (h.id == id) return &h;
  return nullptr;
}
bool isStill(const Sim& sim, const Rustlers::Member& m) { return sim.agents[(size_t)m.agent].alive && sim.agents[(size_t)m.agent].person == m.was; }

bool free(const Sim& sim, const Agent& a) {
  return a.alive && !a.fetching && !a.moving && !a.inCombat && !a.spell && !a.aboard && a.boat < 0 && !a.patrolDuty && !a.onStage && !a.seated && a.travelPhase == 0 && a.busyUntil <= sim.minute() &&
         a.calledOn <= sim.minute() && !sim.feuds.prisoner(a);
}

void walkTo(Sim& sim, Agent& a, Vec2 at, int building = -1) {
  if (a.loc == LOC_errand) a.loc = LOC_none;
  a.errandAt = at;
  a.busyUntil = sim.minute();
  sim.sendOff(a, building);
}

void release(Agent& a) {
  if (a.moving && a.moveTo == LOC_errand) a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_none;
  if (a.loc == LOC_errand) a.loc = LOC_none;
  a.activity = ACT_idle;
  a.fetching = false;
}

float needOf(const Sim& sim, const Agent& a) {
  for (auto& i : sim.jobs.occ(a.occ).inputs)
    if (i.res == sim.econ.livestock) return i.qty;
  return 0.f;
}

// How well somebody fights: skill at arms for those who live by it, and how they are today.
float strength(const Agent& a) { return (0.5f + a.skill / 100.f) * std::max(0.1f, a.health / 100.f); }

// Beside the herd, `side` quarter turns round it, where one can stand.
Vec2 beside(const Sim& sim, const Herd& h, float away, uint32_t side) {
  bool yard = false;
  const Vec2 mid = sim.placeOfHerd(h, &yard);
  for (uint32_t k = 0; k < 8; ++k) {
    const float ang = 1.5708f * (float)(side + h.id) + 0.785f * (float)k;
    const Vec2 p{mid.x + std::cos(ang) * away, mid.y + std::sin(ang) * away};
    if (!sim.world.blocked(p.x, p.y, 0.6f) && !sim.world.isWaterCell(sim.world.toCell(p.x), sim.world.toCell(p.y))) return p;
  }
  return mid;
}
}  // namespace

void Rustlers::found() {
  raids.clear(), requests.clear(), guards.clear(), lowUntil_.clear();
  tally = Tally{};
}

void Rustlers::tell(Sim& sim, const std::string& text) {
  sim.logEvent(1, text);
  sim.tidings.push_back(text);
  if (sim.tidings.size() > 24) sim.tidings.erase(sim.tidings.begin());
}

bool Rustlers::crooked(const Sim& sim, const Agent& butcher) {
  if (needOf(sim, butcher) <= 0.f) return false;
  if (hashFloat((int)butcher.person, 1, 9601) < sim.rustlers.rules.crooked) return true;
  for (const Agent& a : sim.agents)  // where all of them are honest, one is less so than the others
    if (a.alive && a.settlement == butcher.settlement && a.person != butcher.person && needOf(sim, a) > 0.f && hashFloat((int)a.person, 1, 9601) <= hashFloat((int)butcher.person, 1, 9601)) return false;
  return true;
}

const Rustlers::Raid* Rustlers::raidOf(const Agent& a) const {
  if (a.fetching)
    for (auto& r : raids)
      for (auto& m : r.gang)
        if (m.agent == (int)a.id && m.was == a.person) return &r;
  return nullptr;
}

const Rustlers::Guard* Rustlers::guardOf(const Agent& a) const {
  if (a.fetching)
    for (auto& g : guards)
      if (g.who.agent == (int)a.id && g.who.was == a.person) return &g;
  return nullptr;
}

Rustlers::Request* Rustlers::find(uint32_t herd) {
  for (auto& r : requests)
    if (r.herd == herd) return &r;
  return nullptr;
}
const Rustlers::Request* Rustlers::requestOf(uint32_t herd) const { return const_cast<Rustlers*>(this)->find(herd); }

bool Rustlers::robbed(int keeper) const {
  return std::any_of(requests.begin(), requests.end(), [&](const Request& r) { return r.posted && r.keeper == keeper; });
}

bool Rustlers::guarded(uint32_t herd) const {
  return std::any_of(guards.begin(), guards.end(), [&](const Guard& g) { return g.herd == herd; });
}

bool Rustlers::onWatch(const Agent& a) const {
  const Guard* g = guardOf(a);
  return g && g->there;
}

bool Rustlers::fighting(const Agent& a) const {
  if (const Raid* r = raidOf(a)) return r->stage == Raid::Fighting;
  const Guard* g = guardOf(a);
  return g && g->there && std::any_of(raids.begin(), raids.end(), [&](const Raid& r) { return r.herd == g->herd && r.stage == Raid::Fighting; });
}

std::string Rustlers::text(const Sim& sim, const Agent& a) const {
  auto of = [&](uint32_t id) {
    const Herd* h = herdWith(sim, id);
    return !h ? std::string("a herd") : std::string("the ") + stock(h->kind).many + (h->keeper >= 0 ? " of " + sim.agents[(size_t)h->keeper].name : "");
  };
  if (const Raid* r = raidOf(a)) {
    switch (r->stage) {
      case Raid::Creeping: return "creeping up on " + of(r->herd);
      case Raid::Fighting: return "fighting the guard of " + of(r->herd);
      case Raid::Gathering: return "stealing from " + of(r->herd);
      default: return "driving off stolen beasts";
    }
  }
  if (const Guard* g = guardOf(a)) return (fighting(a) ? "fighting rustlers over " : g->there ? "guarding " : "off to guard ") + of(g->herd);
  if (a.fetching)
    for (auto& r : requests)
      if (!r.posted && r.set && r.keeper == (int)a.id) return "off to the Adventurers' Hall, to hire a guard against rustlers";
  return {};
}

// ============================================================ the raid

// At dusk: which rustlers go out tonight, for whom, and after which herd.
void Rustlers::plan(Sim& sim) {
  const int day = sim.day();
  const int32_t m = sim.minute();
  std::vector<std::vector<Agent*>> willing(sim.world.settlements.size()), buyers(willing.size());
  for (Agent& a : sim.agents) {
    if (needOf(sim, a) > 0.f && a.alive && a.storeB >= 0 && !a.spell) buyers[a.settlement].push_back(&a);
    if (!sim.jobs.occ(a.occ).rustles || !free(sim, a) || a.health < 55.f) continue;
    if (const auto low = lowUntil_.find(a.person); low != lowUntil_.end() && low->second > day) continue;
    const float need = std::clamp((rules.content * 1.3f - a.coin) / rules.content, 0.08f, 0.8f);  // an empty purse makes bold
    if (hashFloat((int)a.id, day, 9602) < need) willing[a.settlement].push_back(&a);
  }
  for (size_t t = 0; t < willing.size(); ++t) {
    std::vector<Agent*>& w = willing[t];
    Settlement& town = sim.world.settlements[t];
    for (size_t first = 0; first < w.size(); first += (size_t)rules.gang) {
      const size_t many = std::min((size_t)rules.gang, w.size() - first);
      // ---- the butcher who can use and pay most
      Agent* buyer = nullptr;
      float most = 0;
      const float price = sim.priceOf((int)t, sim.econ.livestock) * rules.pays;
      auto taken = [&](const Agent& b) { return std::any_of(raids.begin(), raids.end(), [&](const Raid& r) { return r.butcher == (int)b.id; }); };
      for (Agent* b : buyers[t]) {
        const float room = needOf(sim, *b) * kStoreDays - Sim::stored(*b, sim.econ.livestock);
        const float slate = (float)std::clamp((double)(needOf(sim, *b) * kStoreDays * price - b->slate), 0.0, std::max(0.0, town.marketCoin) * 0.05);  // the stalls advance it, and ask no questions
        const float units = std::min(room, (b->coin - kFoodCoin + slate) / price);
        if (units > most && !taken(*b) && crooked(sim, *b)) most = units, buyer = b;
      }
      if (!buyer) break;
      // ---- a herd not too far away, and as far as they know without a guard
      const Building& shop = sim.world.buildings[(size_t)buyer->storeB];
      const Herd* herd = nullptr;
      float best = 1e30f;
      for (const Herd& h : sim.livestock.herds) {
        if (h.town != (int)t || h.keeper < 0 || h.farm < 0 || h.kind == SK_horses) continue;  // no butcher takes a horse
        if (std::none_of(h.beasts.begin(), h.beasts.end(), [&](const Beast& b) { return !b.keep && sim.livestock.grown(b, day) && stock(h.kind).units <= most; })) continue;
        if (guarded(h.id) && hashFloat((int)h.id, day, 9603) < rules.scouted) continue;
        if (std::any_of(raids.begin(), raids.end(), [&](const Raid& r) { return r.herd == h.id; })) continue;
        const float d = (dist(sim.placeOfHerd(h), {shop.x, shop.y}) + 2000.f * hashFloat((int)h.id, day, 9604)) * (find(h.id) ? rules.again : 1.f);
        if (d < best) best = d, herd = &h;
      }
      if (!herd) break;
      Raid r;
      r.town = (int)t, r.herd = herd->id, r.butcher = (int)buyer->id, r.butcherWas = buyer->person, r.began = m;
      r.at = beside(sim, *herd, 14.f, (uint32_t)day % 4u);
      for (size_t k = 0; k < many; ++k) {
        Agent& a = *w[first + k];
        a.fetching = true;
        walkTo(sim, a, {r.at.x + 1.6f * (float)k, r.at.y});
        r.gang.push_back({(int)a.id, a.person});
      }
      raids.push_back(std::move(r));
      ++tally.raids;
    }
  }
}

void Rustlers::disband(Sim& sim, Raid& r) {
  for (auto& m : r.gang) {
    Agent& a = sim.agents[(size_t)m.agent];
    if (a.person == m.was && a.fetching) release(a);
  }
  r.gang.clear();
}

void Rustlers::meetGuards(Sim& sim, Raid& r, bool& over) {
  float theirs = 0, ours = 0;
  const int lamp = Outfitters::gearOf(sim, "lanterns");
  for (auto& g : guards)
    if (g.herd == r.herd && g.there && isStill(sim, g.who)) {
      const Agent& a = sim.agents[(size_t)g.who.agent];
      theirs += 1.8f * strength(a) * (Outfitters::carries(a, lamp) ? 1.15f : 1.f);  // armed, and with a light not taken by surprise
    }
  if (theirs <= 0) return;
  for (auto& m : r.gang) ours += strength(sim.agents[(size_t)m.agent]);
  if (ours < theirs * 0.8f || hashFloat(r.gang[0].agent, sim.minute(), 9605) > rules.bold) {
    ++tally.frightened;
    over = true;
    return;
  }
  ++tally.fights;
  r.stage = Raid::Fighting, r.until = sim.minute() + kFighting;
}

// Three minutes in the dark, and one side runs.
void Rustlers::fight(Sim& sim, Raid& r, bool& over) {
  std::vector<Guard*> watch;
  float theirs = 0, ours = 0;
  for (auto& g : guards)
    if (g.herd == r.herd && g.there && isStill(sim, g.who)) watch.push_back(&g), theirs += 1.8f * strength(sim.agents[(size_t)g.who.agent]);
  for (auto& m : r.gang) ours += strength(sim.agents[(size_t)m.agent]);
  const Herd* h = herdWith(sim, r.herd);
  const int salt = sim.minute();
  const bool held = !watch.empty() && hashFloat(r.gang[0].agent, salt, 9606) < theirs / std::max(0.01f, theirs + ours);
  auto wound = [&](int agent, float least, float more) {
    Agent& a = sim.agents[(size_t)agent];
    a.health = std::max(4.f, a.health - sim.spared(a) * (least + more * hashFloat(agent, salt, 9607)));
    if (hashFloat(agent, salt, 9608) < 0.04f) release(a), sim.killAgent(a), ++tally.killed;
  };
  const std::string whose = h && h->keeper >= 0 ? sim.agents[(size_t)h->keeper].name : "a farmer", town = sim.world.settlements[(size_t)r.town].name;
  if (held) {
    ++tally.beaten;
    tell(sim, sim.agents[(size_t)watch[0]->who.agent].name + " beat off rustlers who came for the herd of " + whose + " near " + town + ".");
    for (auto& m : r.gang) lowUntil_[m.was] = sim.day() + rules.layLow, wound(m.agent, 20.f, 40.f);
    for (Guard* g : watch) wound(g->who.agent, 0.f, 18.f);
    if (Request* q = find(r.herd)) q->nights = std::max(q->nights, rules.nights);  // they may come again
    over = true;
    return;
  }
  ++tally.guardsBeaten;
  tell(sim, "Rustlers beat the guard of " + whose + "'s herd near " + town + ".");
  for (auto& m : r.gang) wound(m.agent, 0.f, 20.f);
  for (size_t i = 0; i < guards.size();) {  // to bed, or to the healer
    if (guards[i].herd != r.herd) { ++i; continue; }
    const int who = guards[i].who.agent;
    if (isStill(sim, guards[i].who)) wound(who, 25.f, 30.f);
    if (isStill(sim, guards[i].who)) release(sim.agents[(size_t)who]);
    guards.erase(guards.begin() + (std::ptrdiff_t)i);
  }
  r.gang.erase(std::remove_if(r.gang.begin(), r.gang.end(), [&](const Member& m) { return !isStill(sim, m); }), r.gang.end());
  r.stage = Raid::Gathering, r.until = sim.minute() + kGathering;
  over = r.gang.empty();
}

// As many beasts as the butcher takes. From here on they are a Drive, which brings them in and hands them over.
bool Rustlers::driveOff(Sim& sim, Raid& r) {
  Herd* h = herdWith(sim, r.herd);
  Agent& buyer = sim.agents[(size_t)r.butcher];
  if (!h || !buyer.alive || buyer.person != r.butcherWas || needOf(sim, buyer) <= 0.f || buyer.storeB < 0) return false;
  Settlement& town = sim.world.settlements[(size_t)r.town];
  const int day = sim.day();
  const float price = sim.priceOf(r.town, sim.econ.livestock) * rules.pays, day6 = needOf(sim, buyer) * kStoreDays;
  const float slate = (float)std::clamp((double)(day6 * price - buyer.slate), 0.0, std::max(0.0, town.marketCoin) * 0.05);
  const float room = std::min(day6 - Sim::stored(buyer, sim.econ.livestock), (buyer.coin - kFoodCoin + slate) / price);
  Drive d;
  float units = 0;
  for (size_t i = 0; i < h->beasts.size() && d.beasts.size() < 2 * r.gang.size();) {  // two are all that one can drive in the dark
    const Beast b = h->beasts[i];
    const float u = sim.livestock.unitsOf(h->kind, b, day);
    if (b.keep || !sim.livestock.grown(b, day) || units + u > room) {  // the best stand in the fold
      ++i;
      continue;
    }
    units += u, d.beasts.push_back(b);
    h->beasts.erase(h->beasts.begin() + (std::ptrdiff_t)i);
  }
  if (d.beasts.empty()) return false;
  h->due = std::max(0.f, h->due - (float)d.beasts.size());
  d.stolen = true, d.picked = true;
  if (const Agent &lead = sim.agents[(size_t)r.gang[0].agent]; h->keeper >= 0) d.tags.fence(sim.agents[(size_t)h->keeper].name, h->keeperWas), d.tags.steal(lead.name, lead.person);
  d.town = r.town, d.driver = r.gang[0].agent, d.kind = h->kind, d.keeper = h->keeper, d.keeperWas = h->keeperWas;
  d.shares.push_back({r.butcher, r.butcherWas, units});
  d.fee = units * price;
  if (const float lack = d.fee - (buyer.coin - kFoodCoin); lack > 0) town.marketCoin -= lack, buyer.coin += lack, buyer.slate += lack;
  buyer.coin -= d.fee, buyer.earned -= d.fee;
  d.from = h->farm, d.to = buyer.storeB, d.placed = sim.minute();
  town.supplyToday[(size_t)sim.econ.livestock] += units;
  r.beast = d.beasts[0].id, r.fee = d.fee;
  const Building& shop = sim.world.buildings[(size_t)d.to];
  for (size_t k = 1; k < r.gang.size(); ++k) walkTo(sim, sim.agents[(size_t)r.gang[k].agent], {shop.doorX, shop.doorY}, d.to);
  // the farmer counts them in the morning
  Request* q = find(h->id);
  if (!q) requests.push_back({}), q = &requests.back();
  const bool again = q->posted;
  q->herd = h->id, q->town = r.town, q->keeper = h->keeper, q->keeperWas = h->keeperWas, q->day = day;
  q->beasts = (again ? q->beasts : 0) + (int)d.beasts.size(), q->worth = (again ? q->worth : 0.f) + units * price / rules.pays;
  q->nights = rules.nights, q->unpaid = 0;
  tally.stolen += (int)d.beasts.size();
  sim.livestock.drives.push_back(std::move(d));
  return true;
}

// The beasts go back to whoever owns them, and the coin to the butcher. How many they were.
int Rustlers::handBack(Sim& sim, Raid& r) {
  Settlement& town = sim.world.settlements[(size_t)r.town];
  Herd* h = herdWith(sim, r.herd);
  int back = 0;
  for (size_t i = 0; i < sim.livestock.drives.size(); ++i) {
    Drive& d = sim.livestock.drives[i];
    if (!d.stolen || d.beasts.empty() || d.beasts[0].id != r.beast) continue;
    back = (int)d.beasts.size();
    if (h) h->beasts.insert(h->beasts.end(), d.beasts.begin(), d.beasts.end());
    if (Agent& b = sim.agents[(size_t)r.butcher]; b.alive && b.person == r.butcherWas) b.coin += d.fee, b.earned += d.fee;  // he never saw them, and keeps his coin
    else town.treasury += d.fee;
    town.supplyToday[(size_t)sim.econ.livestock] = std::max(0.f, town.supplyToday[(size_t)sim.econ.livestock] - d.shares[0].units);
    sim.livestock.drives.erase(sim.livestock.drives.begin() + (std::ptrdiff_t)i);
    break;
  }
  tally.saved += back;
  for (size_t i = 0; i < requests.size(); ++i)  // all is well again, unless they had been there before
    if (requests[i].herd == r.herd && !requests[i].posted && !requests[i].set) {
      requests.erase(requests.begin() + (std::ptrdiff_t)i);
      break;
    }
  return back;
}

void Rustlers::struckDown(Sim& sim, int agent) {
  for (size_t i = 0; i < raids.size(); ++i) {
    Raid& r = raids[i];
    if (r.stage != Raid::Driving || r.gang.empty() || r.gang[0].agent != agent || !isStill(sim, r.gang[0])) continue;
    std::string whose;
    for (const Drive& d : sim.livestock.drives)
      if (d.stolen && !d.beasts.empty() && d.beasts[0].id == r.beast) whose = d.tags.ownedBy;
    for (auto& m : r.gang) lowUntil_[m.was] = sim.day() + rules.layLow;
    const int back = handBack(sim, r);
    if (back) tell(sim, sim.agents[(size_t)agent].name + " was stopped with " + util::fmt("%d", back) + " stolen beasts, and they are home with " + whose + " again.");
    disband(sim, r);
    raids.erase(raids.begin() + (std::ptrdiff_t)i);
    return;
  }
}

// Whether a watchman comes upon them with the beasts. That is the only thing the watch does about rustlers.
bool Rustlers::seen(Sim& sim, Raid& r) {
  const Agent& lead = sim.agents[(size_t)r.gang[0].agent];
  if (lead.room >= 0) return false;
  const int police = sim.jobs.index("police");
  Agent* watch = nullptr;
  for (Agent& a : sim.agents)
    if (a.job == police && a.alive && a.settlement == r.town && a.room < 0 && !a.inCombat && !a.spell && !a.fetching && sim.onShift(a) && dist2({a.x, a.y}, {lead.x, lead.y}) < rules.sees * rules.sees &&
        sim.world.clearLine({a.x, a.y}, {lead.x, lead.y})) {
      watch = &a;
      break;
    }
  if (!watch) return false;
  Settlement& town = sim.world.settlements[(size_t)r.town];
  Herd* h = herdWith(sim, r.herd);
  const int back = handBack(sim, r);
  for (auto& m : r.gang) {
    Agent& a = sim.agents[(size_t)m.agent];
    if (a.person != m.was) continue;
    const float fine = std::max(0.f, a.coin) * rules.fine;
    a.coin -= fine, town.treasury += fine;
    lowUntil_[m.was] = sim.day() + rules.layLow;
  }
  watch->standing += 3.f;
  town.safety = std::min(100.f, town.safety + 0.5f);
  ++tally.caught;
  tell(sim, watch->name + " of the watch caught rustlers in " + town.name + (h ? " with " + countBeasts(h->kind, back) + (h->keeper >= 0 ? " of " + sim.agents[(size_t)h->keeper].name : "") : "") + ".");
  return true;
}

void Rustlers::step(Sim& sim, Raid& r, bool& over) {
  const int32_t m = sim.minute();
  if (r.stage != Raid::Driving)
    r.gang.erase(std::remove_if(r.gang.begin(), r.gang.end(), [&](const Member& x) { return !isStill(sim, x) || sim.agents[(size_t)x.agent].inCombat || sim.agents[(size_t)x.agent].spell; }), r.gang.end());
  if (r.gang.empty() || m < r.began || m - r.began > kLongest) {
    over = r.stage != Raid::Driving || r.gang.empty();
    if (over) return;
  }
  switch (r.stage) {
    case Raid::Creeping: {
      bool all = true;
      for (auto& x : r.gang) {
        Agent& a = sim.agents[(size_t)x.agent];
        if (a.moving) all = false;
        else if (a.loc != LOC_errand) walkTo(sim, a, r.at), all = false;  // held up on the way
        else a.activity = ACT_idle;
      }
      if (!all || sim.hour() < kDark) return;
      meetGuards(sim, r, over);
      if (!over && r.stage == Raid::Creeping) r.stage = Raid::Gathering, r.until = m + kGathering;
      return;
    }
    case Raid::Fighting:
      for (auto& x : r.gang) sim.agents[(size_t)x.agent].activity = ACT_train;  // swords drawn
      if (m >= r.until) fight(sim, r, over);
      return;
    case Raid::Gathering:
      for (auto& x : r.gang) sim.agents[(size_t)x.agent].activity = ACT_work;
      if (seen(sim, r)) over = true;
      else if (m >= r.until) {
        if (driveOff(sim, r)) r.stage = Raid::Driving;
        else over = true;
      }
      return;
    default: {
      const bool under = std::any_of(sim.livestock.drives.begin(), sim.livestock.drives.end(), [&](const Drive& d) { return d.stolen && !d.beasts.empty() && d.beasts[0].id == r.beast; });
      if (under) {
        over = seen(sim, r);
        return;
      }
      over = true;  // delivered, and paid: settled in minute()
    }
  }
}

// ============================================================ the farmer's request

// In the morning a robbed keeper goes to the Adventurers' Hall and has a notice written.
void Rustlers::farmers(Sim& sim) {
  const int32_t m = sim.minute();
  const int h = sim.hour(), guild = sim.jobs.index("adventurer");
  for (size_t i = 0; i < requests.size();) {
    Request& r = requests[i];
    const Herd* herd = herdWith(sim, r.herd);
    Agent& k = sim.agents[(size_t)r.keeper];
    const bool same = k.alive && k.person == r.keeperWas;
    if (!same && r.set && !r.posted) r.set = 0;
    if (!herd || herd->keeper < 0 || r.nights <= 0 || r.unpaid > 4 || sim.day() - r.day > 30) {
      if (same && r.set && !r.posted && k.fetching) release(k);
      requests.erase(requests.begin() + (std::ptrdiff_t)i);
      continue;
    }
    ++i;
    if (r.posted) continue;
    if (!r.set) {
      if (h < kNotice || h >= kNoticeBy || m % 15) continue;
      r.keeper = herd->keeper, r.keeperWas = herd->keeperWas;  // whoever has the herd now
      Agent& a = sim.agents[(size_t)r.keeper];
      const int hall = guild >= 0 ? sim.world.settlements[(size_t)r.town].guildHall[(size_t)guild] : -1;
      if (!free(sim, a) || a.activity == ACT_sleep) continue;
      if (hall < 0) {  // the word goes round
        r.posted = true, ++tally.requests;
        continue;
      }
      a.fetching = true, r.set = m, r.until = 0;
      walkTo(sim, a, {}, hall);
      continue;
    }
    if (k.moving && m - r.set < 300) continue;
    if (m - r.set < 300 && k.loc != LOC_errand) {
      walkTo(sim, k, {}, sim.world.settlements[(size_t)r.town].guildHall[(size_t)guild]);
      continue;
    }
    if (!r.until) r.until = m + kTalk;
    if (m < r.until && m - r.set < 300) continue;
    release(k);
    r.posted = true;
    ++tally.requests;
    tell(sim, util::fmt("%s of %s has lost %s to rustlers, and pays sellswords to guard the herd.", k.name.c_str(), sim.world.settlements[(size_t)r.town].name.c_str(), countBeasts(herd->kind, r.beasts).c_str()));
  }
}

// At dusk whoever is hired sets off. The farmer pays for the night ahead.
void Rustlers::hire(Sim& sim) {
  const int guild = sim.jobs.index("adventurer");
  for (Request& r : requests) {
    if (!r.posted || guarded(r.herd)) continue;
    const Herd* h = herdWith(sim, r.herd);
    if (!h || h->keeper < 0) continue;
    Agent& k = sim.agents[(size_t)h->keeper];
    const float pay = std::min((rules.nightPay + rules.worthPay * r.worth) * (1.f + rules.haste * (float)r.unpaid), std::max(0.f, k.coin - kFoodCoin) * rules.purse);
    if (pay < 1.f) continue;
    std::vector<int> said;
    Agent* best = nullptr;
    while (true) {
      best = nullptr;
      auto worth = [&](const Agent& a) { return -100.f * (float)a.rank - a.coin; };  // it is work for the lowest rank, and for whoever needs the coin
      for (Agent& a : sim.agents)
        if (a.job == guild && a.settlement == r.town && !sim.jobs.occ(a.occ).shop && !sim.jobs.occ(a.occ).kit.empty() && free(sim, a) && a.health > 60.f && a.fatigue < 75.f && !a.hallDay &&
            std::find(said.begin(), said.end(), (int)a.id) == said.end() && (!best || worth(a) > worth(*best))) best = &a;
      if (!best || !sim.grudges.refuses(best->person, k.person, Grudges::Guarding)) break;
      said.push_back((int)best->id);
    }
    if (!best) continue;
    k.coin -= pay, k.earned -= pay, best->coin += pay, best->earned += pay;
    tally.wages += pay;
    ++tally.nights;
    --r.nights, r.unpaid = 0;
    Guard g;
    g.who = {(int)best->id, best->person}, g.herd = r.herd, g.town = r.town, g.pay = pay;
    g.from = sim.minute(), g.until = (sim.day() + 1) * Sim::kMinutesPerDay + kDawn * 60;
    best->fetching = true;
    walkTo(sim, *best, beside(sim, *h, 12.f, 0));
    guards.push_back(g);
  }
}

// Where farmers pay and nobody comes, one of those who earn least takes up the sword.
void Rustlers::recruit(Sim& sim) {
  int trade = -1;
  for (int o = 0; o < sim.jobs.occCount(); ++o)
    if (!sim.jobs.occ(o).shop && !sim.jobs.occ(o).kit.empty() && sim.jobs.occ(o).guild == sim.jobs.index("adventurer")) trade = o;
  if (trade < 0) return;
  for (size_t t = 0; t < sim.world.settlements.size(); ++t) {
    if (std::none_of(requests.begin(), requests.end(), [&](const Request& r) { return r.town == (int)t && r.posted && r.unpaid >= 2 && !guarded(r.herd); })) continue;
    Agent* best = nullptr;
    auto living = [](const Agent& a) { return a.income + 0.1f * a.coin; };
    for (Agent& a : sim.agents) {
      const Occupation& oc = sim.jobs.occ(a.occ);
      const JobDef& g = sim.jobs.at(a.job);
      if (!free(sim, a) || a.settlement != (int)t || a.health < 80.f || g.appointed || g.closed || g.underworld || a.occ == trade || oc.shop || oc.steady || oc.herd != SK_none || oc.dairy || oc.begs) continue;
      if (sim.day() - a.tradeSince < 12 || sim.world.settlements[t].occCounts[a.occ] < 3 || a.bespoke > 0 || sim.villageOf(a) >= 0 || !sim.suits(sim.families.person(a.person), trade) || sim.isBuilder(a)) continue;
      if (living(a) < 4.f && (!best || living(a) < living(*best))) best = &a;
    }
    if (best && sim.changeTrade(*best, trade)) ++tally.recruits;
  }
}

// Hunger makes rustlers, where there are more herds than those who are at it already can visit.
void Rustlers::tempt(Sim& sim) {
  int trade = -1;
  for (int o = 0; o < sim.jobs.occCount(); ++o)
    if (sim.jobs.occ(o).rustles) trade = o;
  if (trade < 0) return;
  for (size_t t = 0; t < sim.world.settlements.size(); ++t) {
    int herds = 0;
    for (const Herd& h : sim.livestock.herds) herds += h.kind != SK_horses && h.town == (int)t && h.keeper >= 0 && !guarded(h.id);
    if ((float)(sim.world.settlements[t].occCounts[(size_t)trade] + 1) * rules.herdsEach > (float)herds || hashFloat((int)t, sim.day(), 9609) > rules.tempted) continue;
    Agent* worst = nullptr;
    for (Agent& a : sim.agents) {
      const Occupation& oc = sim.jobs.occ(a.occ);
      const JobDef& g = sim.jobs.at(a.job);
      if (!free(sim, a) || a.settlement != (int)t || a.coin > 4.f || a.income > 1.5f || a.health < 60.f || g.appointed || g.closed || oc.shop || oc.steady || oc.herd != SK_none || oc.dairy || a.occ == trade) continue;
      if (sim.day() - a.tradeSince < 6 || a.bespoke > 0 || !sim.suits(sim.families.person(a.person), trade) || sim.isBuilder(a)) continue;
      if (!worst || a.coin + a.income < worst->coin + worst->income) worst = &a;
    }
    if (worst) sim.changeTrade(*worst, trade);
  }
}

void Rustlers::keepWatch(Sim& sim) {
  const int32_t m = sim.minute();
  for (size_t i = 0; i < guards.size();) {
    Guard& g = guards[i];
    Agent& a = sim.agents[(size_t)g.who.agent];
    const Herd* h = herdWith(sim, g.herd);
    const bool there = isStill(sim, g.who);
    if (!there || !h || m >= g.until || m < g.from || a.inCombat || a.spell || a.health < 25.f) {
      if (there) {
        release(a);
        for (const char* used : {"lanterns", "camp_roll", "tents", "tinderbox", "cauldron", "waterskin"})  // a night out wears their gear
          if (const int gear = Outfitters::gearOf(sim, used); gear >= 0) Outfitters::use(a, gear, 250.f / sim.econ.def(sim.econ.gear()[(size_t)gear]).tripDays);
      }
      guards.erase(guards.begin() + (std::ptrdiff_t)i);
      continue;
    }
    ++i;
    if (a.moving) continue;
    const bool fights = std::any_of(raids.begin(), raids.end(), [&](const Raid& r) { return r.herd == g.herd && r.stage == Raid::Fighting; });
    if (a.loc != LOC_errand) {
      walkTo(sim, a, beside(sim, *h, 12.f, (uint32_t)(m / kTurn) % 4u));
    } else if (!g.there) {
      g.there = true, g.turn = m + kTurn;
    } else if (fights) {
      a.activity = ACT_train;
    } else if (m >= g.turn) {  // round to another side of the herd, which may have moved into the yard
      g.turn = m + kTurn;
      walkTo(sim, a, beside(sim, *h, 12.f, (uint32_t)(m / kTurn) % 4u));
    } else {
      a.activity = ACT_idle;
      if (a.hunger > 60.f) sim.eatOutside(a);
    }
  }
}

void Rustlers::minute(Sim& sim) {
  if (sim.econ.livestock < 0) return;
  const int32_t m = sim.minute();
  const int h = sim.hour();
  farmers(sim);
  if (h >= kDusk && h < kDark && m % 15 == 0) hire(sim);
  if (h == kDark && m % 60 == 0)  // an evening with nobody to send, or no coin to send them for
    for (Request& r : requests)
      if (r.posted && !guarded(r.herd)) ++r.unpaid;
  keepWatch(sim);
  if (h >= kSetOut && h < kLastRaid && m % 60 == 20) plan(sim);
  for (size_t i = 0; i < raids.size();) {
    bool over = false;
    Raid& r = raids[i];
    const bool drove = r.stage == Raid::Driving;
    const int caught = tally.caught;
    step(sim, r, over);
    if (over && drove && caught == tally.caught) share(sim, r);
    if (over) {
      disband(sim, r);
      raids.erase(raids.begin() + (std::ptrdiff_t)i);
    } else {
      ++i;
    }
  }
}

// The one who drove the beasts got the coin, and the others want their part.
void Rustlers::share(Sim& sim, Raid& r) {
  tally.sold += r.fee;
  r.gang.erase(std::remove_if(r.gang.begin(), r.gang.end(), [&](const Member& m) { return !isStill(sim, m); }), r.gang.end());
  if (r.gang.size() < 2) return;
  Agent& lead = sim.agents[(size_t)r.gang[0].agent];
  const float each = std::min(r.fee, std::max(0.f, lead.coin)) / (float)r.gang.size();
  for (size_t k = 1; k < r.gang.size(); ++k) {
    Agent& a = sim.agents[(size_t)r.gang[k].agent];
    lead.coin -= each, lead.earned -= each, a.coin += each, a.earned += each;
  }
}

void Rustlers::settle(Sim& sim) {
  for (auto& r : raids) {
    if (r.stage == Raid::Driving) share(sim, r);
    disband(sim, r);
  }
  raids.clear();
  recruit(sim);
  tempt(sim);
}
