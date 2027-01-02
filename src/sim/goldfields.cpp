#include "sim/goldfields.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"
#include "world/climbs.h"
#include "world/lodes.h"

namespace {
constexpr int kLateMeeting = 200, kLateGoing = 420;  // minutes, after which nobody waits any longer
constexpr int kAtStall = 4;               // minutes, to have a sack filled
constexpr int kSetting = 150;             // minutes of work for one, to make a camp
constexpr int kPacking = 60, kLoading = 40;
constexpr int kToBed = 22, kUp = 6;       // o'clock
constexpr int kFirstDig = 7, kLastDig = 18;
constexpr float kDigging = 600.f;         // minutes of a miner's day
constexpr float kMealsADay = 2.2f;
constexpr int kLastSpring = 80;           // day of the year after which no caravan sets out: the passes are soon snowed up
constexpr float kOffTrail = 60.f;
constexpr int kFighting = 3;
constexpr int kLongestRaid = 11 * 60;
constexpr const char* kMint = "mint";

Vec2 polar(float r, float a) { return {std::cos(a) * r, std::sin(a) * r}; }
float towards(Vec2 a, Vec2 b) { return std::atan2(b.y - a.y, b.x - a.x); }

bool free(const Sim& sim, const Agent& a) {
  return a.alive && !a.fetching && !a.moving && !a.inCombat && !a.spell && !a.aboard && a.boat < 0 && !a.patrolDuty && !a.onStage && !a.seated && a.travelPhase == 0 && a.busyUntil <= sim.minute() &&
         a.calledOn <= sim.minute() && a.activity != ACT_sleep && !a.hallDay && a.bespoke <= 0.f && !sim.feuds.prisoner(a);
}

// Whom others do not wait for while they are away for a week.
bool spared(const Sim& sim, const Agent& a) {
  const Occupation& oc = sim.jobs.occ(a.occ);
  return !oc.steady && !oc.shop && oc.herd == SK_none && !oc.dairy && a.tavern < 0 && !sim.jobs.at(a.job).closed && !sim.isBuilder(a);
}

bool isStill(const Sim& sim, const Goldfields::Member& m) {
  const Agent& a = sim.agents[(size_t)m.agent];
  return a.alive && a.person == m.was && a.fetching;
}

void release(Agent& a) {
  if (a.moving && a.moveTo == LOC_errand) a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_none;
  if (a.loc == LOC_errand) a.loc = LOC_none;
  a.lying = false;
  a.activity = ACT_idle;
  a.fetching = false;
}

void errand(Sim& sim, Agent& a, Vec2 at, int building = -1) {
  if (a.loc == LOC_errand) a.loc = LOC_none;
  a.errandAt = at;
  a.busyUntil = sim.minute();
  sim.sendOff(a, building);
}

bool isIn(const Agent& a, int building) { return !a.moving && a.loc == LOC_errand && a.locBuilding == building; }

float strength(const Agent& a) { return (0.5f + a.skill / 100.f) * std::max(0.1f, a.health / 100.f); }

// The nearest point of the way: which leg (from way[leg] to the next), how far along it, and how far away.
struct Spot { size_t leg = 0; float t = 0, off = 1e9f; };
Spot nearest(const std::vector<Vec2>& way, Vec2 p) {
  Spot best;
  for (size_t i = 0; i + 1 < way.size(); ++i) {
    const Vec2 d = way[i + 1] - way[i];
    const float len2 = d.x * d.x + d.y * d.y;
    const float t = len2 > 1e-4f ? std::clamp(((p.x - way[i].x) * d.x + (p.y - way[i].y) * d.y) / len2, 0.f, 1.f) : 0.f;
    if (const float off = dist(p, way[i] + d * t); off < best.off) best = {i, t, off};
  }
  return best;
}

// The side of the fire where the tents stand: away from where the trail comes in, and from the rock.
float tentSide(const World& w, const Goldfields::Company& c) {
  const Vec2 fire = c.trail.back(), in = c.trail[c.trail.size() - 2];
  const float a = towards(fire, in), b = towards(fire, w.lodes[(size_t)c.lode].at);
  const Vec2 mid = polar(1.f, a) + polar(1.f, b);
  return std::hypot(mid.x, mid.y) > 0.3f ? std::atan2(-mid.y, -mid.x) : a + 1.5708f;
}

const char* roleName(uint8_t r) {
  static const char* n[] = {"scout", "miner", "overseer", "cook", "guard", "carter"};
  return n[r];
}
}  // namespace

void Goldfields::found(Sim& sim) {
  claims.assign(sim.world.lodes.size(), {});
  for (size_t i = 0; i < claims.size(); ++i) claims[i].left = sim.world.lodes[i].gold;
  companies.clear(), jobs.clear(), raids.clear(), mintings.clear(), loot.clear();
  houses.assign(sim.world.settlements.size(), {});
  for (size_t t = 0; t < houses.size(); ++t) houses[t].scoutOn = 1 + (int)(hash2((int)t, 1, 9921) % (uint32_t)std::max(1, rules.every));
  trails_.clear(), lowUntil_.clear();
  tally = Tally{};
  next_ = 1, last_ = -1;
}

// ============================================================ who is out, and what they do

const Goldfields::Company* Goldfields::of(const Agent& a) const {
  if (a.fetching)
    for (auto& c : companies)
      for (auto& m : c.who)
        if (m.agent == (int)a.id && m.was == a.person) return &c;
  return nullptr;
}

const Goldfields::Member* Goldfields::memberOf(const Agent& a) const {
  if (const Company* c = of(a))
    for (auto& m : c->who)
      if (m.agent == (int)a.id) return &m;
  return nullptr;
}

const Goldfields::Raid* Goldfields::raidOf(const Agent& a) const {
  if (a.fetching)
    for (auto& r : raids)
      for (auto& m : r.gang)
        if (m.agent == (int)a.id && m.was == a.person) return &r;
  return nullptr;
}

const Goldfields::Loot* Goldfields::lootOf(const Agent& a) const {
  if (a.fetching)
    for (auto& l : loot)
      if (l.to.agent >= 0 && !l.bought && l.who.agent == (int)a.id && l.who.was == a.person) return &l;
  return nullptr;
}

const Goldfields::Minting* Goldfields::mintingOf(const Agent& a) const {
  if (a.fetching)
    for (auto& k : mintings)
      if (k.agent == (int)a.id && k.was == a.person) return &k;
  return nullptr;
}

Goldfields::Company* Goldfields::find(uint32_t id) {
  for (auto& c : companies)
    if (c.id == id) return &c;
  return nullptr;
}

bool Goldfields::fighting(const Agent& a) const {
  if (!a.fetching || raids.empty()) return false;
  if (const Raid* r = raidOf(a)) return r->stage == Raid::Fighting;
  const Company* c = of(a);
  return c && memberOf(a)->role == Guard && std::any_of(raids.begin(), raids.end(), [&](const Raid& r) { return r.company == c->id && r.stage == Raid::Fighting; });
}

bool Goldfields::inPlace(const Agent& a) const {
  const Company* c = a.moving ? nullptr : of(a);
  return c && c->stage >= Company::Setting && c->stage <= Company::Packing;
}

bool Goldfields::sociable(const Agent& a) const {
  const Member* m = inPlace(a) ? memberOf(a) : nullptr;
  return m && m->deed == Sits;
}

const std::vector<Vec2>* Goldfields::trailOf(const Agent& a) const {
  if (!a.fetching) return nullptr;
  if (const Company* c = of(a)) return c->stage != Company::Meeting && c->stage != Company::Delivering ? &c->trail : nullptr;
  const Raid* r = raidOf(a);
  return r ? &r->trail : nullptr;
}

std::string Goldfields::text(const Sim& sim, const Agent& a) const {
  if (!a.fetching) return {};
  if (const Minting* k = mintingOf(a)) {
    switch (k->step) {
      case Minting::ToMint: return k->bars > 0 ? "carrying gold bars from the vault to the mint" : "off to work at the mint";
      case Minting::ToVault: return "off to fetch gold bars from the vault";
      case Minting::Smelting: return "smelting gold ore into bars";
      case Minting::Striking: return "striking coin from gold bars";
      default: return k->strikes ? "carrying new coin to the town hall" : "carrying gold bars to the vault";
    }
  }
  if (const Raid* r = raidOf(a)) {
    switch (r->stage) {
      case Raid::Creeping: return r->camp ? "creeping up on a gold camp" : "off to waylay a cart of gold ore";
      case Raid::Hiding: return r->camp ? "watching a gold camp from the dark" : "lying in wait for a cart of gold ore";
      case Raid::Fighting: return "fighting for the gold";
      default: return r->ore > 0 ? "making off with the gold ore of " + r->tags.ownedBy : "running from the guards of the gold";
    }
  }
  if (const Loot* l = lootOf(a)) return "taking gold ore that belongs to " + l->tags.ownedBy + " to a smelter who asks no questions";
  const Company* c = of(a);
  if (!c) return {};
  const Member& m = *memberOf(a);
  if (fighting(a)) return "fighting bandits over the gold";
  const std::string town = sim.world.settlements[(size_t)c->town].name;
  switch (c->stage) {
    case Company::Meeting:
      if (c->kind == Company::Scouts) return "getting ready to look for gold";
      return m.deed == Fetches ? "fetching food for the gold camp" : (m.deed == Brings ? "loading the cart for the gold camp" : "waiting by the cart for the others");
    case Company::Going: return c->kind == Company::Scouts ? "off to look for gold" : (c->kind == Company::Pickup ? "on the way to fetch gold ore" : util::fmt("on the way to dig for gold, as %s", roleName(m.role)));
    case Company::Returning: return c->ore > 0 ? "bringing gold ore home to " + town : "walking home from the hills";
    case Company::Delivering: return "bringing gold ore to the mint";
    default: break;
  }
  switch (m.deed) {
    case Searches: return "digging to see if there is gold";
    case Pitches: return "pitching a tent in the gold camp";
    case Lays: return "laying the fire of the gold camp";
    case Mines: return "digging for gold";
    case Oversees: return "overseeing the miners";
    case Watches: return "guarding the gold camp";
    case Cooks: return "cooking for the gold camp";
    case Gathers: return "gathering firewood for the gold camp";
    case Eats: return "eating in the gold camp";
    case Sleeps: return "sleeping in the gold camp";
    case Loads: return "loading gold ore";
    case Packs: return "striking the gold camp";
    default: return "resting in the gold camp";
  }
}

double Goldfields::held() const {
  double sum = 0;
  for (auto& c : companies) sum += c.purse;
  for (auto& k : mintings) sum += k.coin;
  return sum;
}

void Goldfields::tell(Sim& sim, const std::string& text) {
  sim.logEvent(1, text);
  sim.tidings.push_back(text);
  if (sim.tidings.size() > 24) sim.tidings.erase(sim.tidings.begin());
}

// ============================================================ places

bool Goldfields::route(const std::vector<Vec2>& trail, Vec2 from, Vec2 to, std::vector<Vec2>& way) {
  if (trail.size() < 2) return false;
  const Spot a = nearest(trail, from), b = nearest(trail, to);
  if (a.off > kOffTrail) return false;
  const Vec2 fire = trail.back();
  Vec2 last = from;
  auto go = [&](Vec2 q) {  // round the fire, not through it
    const Vec2 d = q - last;
    const float len = std::max(0.01f, std::hypot(d.x, d.y)), t = std::clamp(((fire.x - last.x) * d.x + (fire.y - last.y) * d.y) / (len * len), 0.f, 1.f);
    if (t > 0.f && t < 1.f && dist(last + d * t, fire) < 1.2f) {
      const float side = (d.x * (fire.y - last.y) - d.y * (fire.x - last.x)) > 0.f ? 1.f : -1.f;
      way.push_back({fire.x + d.y / len * 2.f * side, fire.y - d.x / len * 2.f * side});
    }
    way.push_back(q), last = q;
  };
  if (dist(from, to) > 80.f) {
    const size_t end = trail.size() - 1;  // the fire itself is not a place to walk to
    if ((float)b.leg + b.t > (float)a.leg + a.t) {
      for (size_t i = a.leg + 1; i <= b.leg; ++i)
        if (i != end) go(trail[i]);
    } else {
      for (size_t i = a.leg + 1; i-- > b.leg + 1;)
        if (i != end) go(trail[i]);
    }
  }
  go(to);
  return true;
}

Vec2 Goldfields::tentAt(const World& w, const Company& c, int k) {
  return c.trail.back() + polar(5.6f, tentSide(w, c) + ((float)k - 0.5f * (float)(tents(c) - 1)) * 0.62f);
}

Vec2 Goldfields::cartAt(const World& w, const Company& c, float* yaw) {
  if (c.camped() || c.kind == Company::Pickup) {
    if (c.stage >= Company::Setting && c.stage <= Company::Packing) {
      // beside the way in; the one that fetches the ore stops behind it
      const Vec2 fire = c.trail.back(), in = c.trail[c.trail.size() - 2];
      const float a = towards(fire, in), off = c.kind == Company::Pickup ? 9.f : 6.f;
      if (yaw) *yaw = a;
      return fire + polar(off, a) + polar(2.2f, a + 1.5708f);
    }
  }
  const Vec2 gate = c.trail[0], on = c.trail[1];
  const float a = towards(gate, on);
  if (yaw) *yaw = a;
  return gate + polar(2.4f, a + 1.5708f);
}

Vec2 Goldfields::placeAt(const World& w, const Company& c, size_t i, uint8_t deed, float* yaw) {
  const Vec2 fire = c.trail.back(), rock = w.lodes[(size_t)c.lode].at;
  const float back = tentSide(w, c), front = back + 3.14159f;
  Vec2 at, look = fire;
  if (c.stage == Company::Meeting) {  // round the cart
    const Vec2 cart = cartAt(w, c);
    at = cart + polar(2.6f + 0.5f * (float)(i % 3), 0.7f * (float)i), look = cart;
    if (yaw) *yaw = towards(at, look);
    return at;
  }
  const int n = std::max(1, tents(c));
  switch (deed) {
    case Pitches: case Packs: {
      const Vec2 t = tentAt(w, c, (int)(i / 2) % n);
      at = t + polar(1.55f, towards(fire, t) + (i & 1 ? 1.5708f : -1.5708f)), look = t;
      break;
    }
    case Lays: at = fire + polar(1.05f, front); break;
    case Cooks: at = fire + polar(1.15f, front + 1.1f); break;
    case Gathers: {
      at = fire + polar(12.f, back);
      for (int k = 0; k < 8; ++k)
        if (const Vec2 q = fire + polar(13.f, back + 0.785f * (float)((k + (int)i) % 8)); climbs::uneven(w, q, 1.5f) < 1.5f && std::fabs(w.surfaceAt(q.x, q.y) - w.surfaceAt(fire.x, fire.y)) < 6.f) {
          at = q;
          break;
        }
      look = at + (at - fire);
      break;
    }
    case Searches: case Mines: {  // round the rock, on the side of the camp
      const float a = towards(rock, fire) + ((float)(i % 8) - 3.5f) * 0.50f;
      at = rock + polar(2.7f, a), look = rock;
      break;
    }
    case Oversees: at = rock + polar(5.2f, towards(rock, fire) + 0.35f), look = rock; break;
    case Watches: {
      const float a = back + 1.5708f * (float)(c.who[i].turn % 4) + 0.785f;
      at = fire + polar(10.5f, a);
      for (float d = 10.5f; d > 6.f && climbs::uneven(w, at, 1.f) > 1.5f; d -= 1.5f) at = fire + polar(d, a);
      look = at + (at - fire);
      break;
    }
    case Loads: {
      const Vec2 cart = cartAt(w, c);
      const float a = towards(fire, c.trail[c.trail.size() - 2]) + 3.14159f;
      at = cart + polar(2.1f, a + (i & 1 ? 0.6f : -0.6f)), look = cart;
      break;
    }
    case Sleeps: {
      const Vec2 t = tentAt(w, c, (int)(i / 2) % n);
      const float a = towards(fire, t);
      at = t + polar(-0.75f, a) + polar(i & 1 ? 0.45f : -0.45f, a + 1.5708f), look = t + polar(3.f, a) + (at - t);
      break;
    }
    default: at = fire + polar(2.0f + 0.9f * (float)(i % 2), front + ((float)i - 0.5f * (float)(c.who.size() - 1)) * 0.48f); break;
  }
  if (yaw) *yaw = towards(at, look);
  return at;
}

const std::vector<Vec2>* Goldfields::trailTo(Sim& sim, int town, int village, int lode) {
  const auto [it, fresh] = trails_.try_emplace({village >= 0 ? -1 - village : town, lode});
  if (fresh) {
    const Vec2 camp = sim.world.lodes[(size_t)lode].camp;
    const Settlement& s = sim.world.place(town, village);
    Vec2 from = s.plaza;
    if (village < 0) {
      float best = 1e30f;
      for (const Vec2& g : sim.gates_[(size_t)town])
        if (dist(g, camp) < best) best = dist(g, camp), from = g;
    } else if (s.radius > 0) {  // the edge of the village, on that side
      const float a = towards(s.center, camp);
      for (float d = s.radius; d < s.radius + 80.f; d += 8.f)
        if (const Vec2 q = s.center + polar(d, a); climbs::uneven(sim.world, q, 3.f) < 2.f) {
          from = q;
          break;
        }
    }
    climbs::trail(sim.world, from, camp, lodes::kFurthest, it->second, village < 0 ? lodes::kCartSteep : climbs::kSteepWalk);
  }
  return it->second.size() < 2 ? nullptr : &it->second;
}

// ============================================================ setting out

float Goldfields::payOf(uint8_t role) const {
  const float p[] = {rules.scoutPay, rules.minerPay, rules.overseerPay, rules.cookPay, rules.guardPay, rules.carterPay};
  return p[role];
}

Goldfields::Company& Goldfields::set(Sim& sim, uint8_t kind, int town, int village, int lode, const std::vector<Vec2>& trail) {
  Company c;
  c.id = next_++, c.kind = kind, c.town = town, c.village = village, c.lode = lode;
  c.began = c.since = sim.minute();
  c.trail = trail;
  c.paidOn = sim.day() - 1;
  companies.push_back(std::move(c));
  return companies.back();
}

void Goldfields::join(Sim& sim, Company& c, Agent& a, uint8_t role) {
  Member m;
  m.agent = (int)a.id, m.was = a.person, m.role = role;
  m.deed = c.stall >= 0 ? Fetches : Waits;
  a.fetching = true;
  c.who.push_back(m);
  if (c.stall >= 0) errand(sim, a, {}, c.stall);
  else errand(sim, a, placeAt(sim.world, c, c.who.size() - 1, Waits));
}

// Somebody with little to live on, who takes up the trade because the town pays for it.
void Goldfields::recruit(Sim& sim, int town) {
  const int trade = sim.jobs.occIndex("adventurer");
  if (trade < 0) return;
  Agent* best = nullptr;
  auto living = [](const Agent& a) { return a.income + 0.1f * a.coin; };
  for (Agent& a : sim.agents) {
    const JobDef& g = sim.jobs.at(a.job);
    if (a.settlement != town || !free(sim, a) || !spared(sim, a) || a.health < 80.f || g.appointed || g.underworld || a.occ == trade || sim.jobs.occ(a.occ).begs) continue;
    if (sim.day() - a.tradeSince < 12 || sim.world.settlements[(size_t)town].occCounts[a.occ] < 3 || sim.villageOf(a) >= 0 || !sim.suits(sim.families.person(a.person), trade)) continue;
    if (living(a) < 4.f && (!best || living(a) < living(*best))) best = &a;
  }
  if (best && sim.changeTrade(*best, trade)) ++tally.recruits;
}

// ============================================================ what they take along

namespace {
constexpr int kKit = 3;
int kitRes(const Sim& sim, int k) { return sim.econ.index(k == 0 ? "tools" : k == 1 ? "tents" : "carts"); }
int& kitCount(Goldfields::Kit& kit, int k) { return k == 0 ? kit.picks : k == 1 ? kit.tents : kit.carts; }
int kitCount(const Goldfields::Kit& kit, int k) { return k == 0 ? kit.picks : k == 1 ? kit.tents : kit.carts; }

// Whoever has a cart for their trade, and one that still holds together.
bool hasCart(const Sim& sim, const Agent& a) { return sim.econ.carts >= 0 && sim.jobs.occ(a.occ).tool == sim.econ.carts && a.toolWear < 1.f; }
}  // namespace

double Goldfields::kitCost(const Sim& sim, int town, const Kit& need) const {
  double sum = 0;
  for (int k = 0; k < kKit; ++k)
    if (const int r = kitRes(sim, k), lacks = kitCount(need, k) - kitCount(houses[(size_t)town].kit, k); r >= 0 && lacks > 0) sum += (double)lacks * sim.priceOf(town, r);
  return sum;
}

// From the stalls, of whatever they are made of, the cheapest first. After two days without luck somebody is sent to buy it in
// the town that has the most, as for a building (Planning::buy). What is bought stays in the town's store until all is there.
bool Goldfields::outfit(Sim& sim, int town, const Kit& need) {
  House& h = houses[(size_t)town];
  Settlement& s = sim.world.settlements[(size_t)town];
  const bool abroad = h.lackedOn >= 0 && sim.day() - h.lackedOn >= 2;
  bool all = true;
  for (int k = 0; k < kKit; ++k) {
    const int first = kitRes(sim, k);
    if (first < 0) continue;
    int& have = kitCount(h.kit, k);
    std::vector<int> kinds = sim.econ.kindsOf(first);
    std::sort(kinds.begin(), kinds.end(), [&](int x, int y) { return sim.priceOf(town, x) < sim.priceOf(town, y); });
    const int lacks = kitCount(need, k) - have;
    if (lacks > 0 && !h.asked[k]) s.demandToday[(size_t)first] += (float)lacks, h.asked[k] = true;
    auto buy = [&](Settlement& from, int r) {
      const double price = sim.priceOf(from.id, r);
      if (have >= kitCount(need, k) || from.marketStock[(size_t)r] < 1.f || s.treasury < price) return false;
      from.marketStock[(size_t)r] -= 1.f, from.marketCoin += price, s.treasury -= price, sim.daySold_ += price;
      ++have, ++(k == 0 ? tally.picks : k == 1 ? tally.tents : tally.carts), tally.kit += price;
      return true;
    };
    for (int r : kinds)
      while (buy(s, r)) {}
    for (bool more = abroad; more && have < kitCount(need, k);) {
      Settlement* from = &s;
      int what = first;
      for (Settlement& o : sim.world.settlements)
        for (int r : kinds)
          if (o.marketStock[(size_t)r] > from->marketStock[(size_t)what]) from = &o, what = r;
      more = buy(*from, what);
    }
    if (have >= kitCount(need, k)) h.asked[k] = false;
    else all = false;
  }
  if (all) h.lackedOn = -1;
  else if (h.lackedOn < 0) h.lackedOn = sim.day();
  return all;
}

// Back in the store, as far as it has not fallen to pieces. lost: nobody has come home with it.
void Goldfields::giveBack(Sim& sim, Company& c, bool lost) {
  Kit& kit = houses[(size_t)c.town].kit;
  const float days = (float)(sim.minute() - c.began) / (float)Sim::kMinutesPerDay;
  for (int k = 0; k < kKit && !lost; ++k) {
    const int n = kitCount(c.kit, k), r = kitRes(sim, k);
    if (n <= 0 || r < 0) continue;
    const ResourceDef& d = sim.econ.def(r);
    kit.worn[k] += (float)n * days / std::max(1.f, k == 1 ? d.tripDays : d.toolDays);
    int left = kitCount(kit, k) + n;
    while (kit.worn[k] >= 1.f && left > 0) kit.worn[k] -= 1.f, --left;
    kitCount(kit, k) = left;
  }
  c.kit = {};
}

// In the morning: the town, or one of its villages in turn, has the nearest untried outcrop looked at.
void Goldfields::sendScouts(Sim& sim, int town) {
  House& h = houses[(size_t)town];
  Settlement& s = sim.world.settlements[(size_t)town];
  if (sim.day() < h.scoutOn || sim.season() == 3) return;
  // one place with gold at a time is as much as a town can dig
  for (auto& c : claims)
    if (c.town == town && c.known == Claim::Gold) return;
  for (auto& c : companies)
    if (c.town == town && c.kind == Company::Scouts) return;
  const double cost = (double)rules.scouts * rules.scoutPay + rules.finder;
  if (s.treasury < 3.0 * cost) return;
  std::vector<int> from{-1};
  for (auto& v : sim.world.villages)
    if (v.town == town) from.push_back(v.id);
  const int village = from[(size_t)h.turn % from.size()];
  const Vec2 home = sim.world.place(town, village).center;
  std::vector<std::pair<float, int>> near;
  for (size_t i = 0; i < claims.size(); ++i) {
    if (claims[i].known != Claim::Untried || std::any_of(companies.begin(), companies.end(), [&](const Company& c) { return c.lode == (int)i; })) continue;
    if (const float d = dist(home, sim.world.lodes[i].at); d < lodes::kFurthest) near.push_back({d, (int)i});
  }
  std::sort(near.begin(), near.end());
  int lode = -1;
  const std::vector<Vec2>* trail = nullptr;
  for (size_t k = 0; k < near.size() && k < 3 && !trail; ++k) {
    trail = trailTo(sim, town, village, near[k].second), lode = near[k].second;
    if (trail && !trailTo(sim, town, -1, lode)) trail = nullptr;  // no cart from the town would get there
  }
  if (!trail) {
    ++h.turn, h.scoutOn = sim.day() + 1;
    return;
  }
  std::vector<Agent*> who;
  for (Agent& a : sim.agents) {
    const Occupation& oc = sim.jobs.occ(a.occ);
    if (a.settlement == town && !oc.kit.empty() && !oc.shop && free(sim, a) && a.health > 60.f && a.fatigue < 70.f) who.push_back(&a);
  }
  // adventurers before explorers, those with a spade first, and then whoever earns least
  const int spade = Outfitters::gearOf(sim, "spade"), trade = sim.jobs.occIndex("adventurer");
  auto fit = [&](const Agent* a) { return (a->occ == trade ? 40.f : 0.f) + (Outfitters::carries(*a, spade) ? 20.f : 0.f) - a->income; };
  std::stable_sort(who.begin(), who.end(), [&](const Agent* a, const Agent* b) { return fit(a) > fit(b); });
  if (who.empty()) {
    if (sim.hour() >= 10 && ++h.wanting >= 2) recruit(sim, town), h.wanting = 0;
    return;
  }
  h.wanting = 0, ++h.turn, h.scoutOn = sim.day() + rules.every;
  Company& c = set(sim, Company::Scouts, town, village, lode, *trail);
  s.treasury -= cost, c.purse = cost;
  for (size_t i = 0; i < who.size() && i < rules.scouts; ++i) join(sim, c, *who[i], Scout);
  ++tally.parties;
}

// A carter, miners, an overseer, a cook and guards. The town buys what they need for the work, and puts their pay and the coin for the food aside.
void Goldfields::sendCaravan(Sim& sim, int town) {
  House& h = houses[(size_t)town];
  Settlement& s = sim.world.settlements[(size_t)town];
  if (sim.day() < h.caravanOn || sim.season() == 3 || (sim.dayOfYear() > kLastSpring && sim.season() == 2)) return;
  for (auto& c : companies)
    if (c.town == town && c.kind == Company::Caravan) return;
  int lode = -1;
  for (size_t i = 0; i < claims.size(); ++i)
    if (claims[i].town == town && claims[i].known == Claim::Gold && claims[i].left > 0 && (lode < 0 || claims[i].foundOn < claims[(size_t)lode].foundOn)) lode = (int)i;
  if (lode < 0) return;
  const std::vector<Vec2>* trail = trailTo(sim, town, -1, lode);
  if (!trail) {
    claims[(size_t)lode].town = -1, claims[(size_t)lode].known = Claim::Spent;
    return;
  }
  const int wanted = std::clamp((int)((float)s.population / rules.peopleEach), rules.leastMiners, rules.mostMiners);
  std::vector<int> taken;
  auto pick = [&](auto&& worth) -> Agent* {  // the best of those who are free; below 0: not at all
    Agent* best = nullptr;
    float most = 0;
    for (Agent& a : sim.agents) {
      if (a.settlement != town || !free(sim, a) || !spared(sim, a) || a.health < 65.f || a.fatigue > 70.f || std::find(taken.begin(), taken.end(), (int)a.id) != taken.end()) continue;
      if (const float v = worth(a); v > most) most = v, best = &a;
    }
    if (best) taken.push_back((int)best->id);
    return best;
  };
  const int gov = sim.jobs.index("government"), army = sim.jobs.index("army"), free_company = sim.jobs.index("adventurer");
  auto need = [](const Agent& a) { return 10.f / (1.f + a.income + 0.1f * a.coin); };  // who has least to live on is first to come
  auto digger = [&](const Agent& a) {
    const std::string& id = sim.jobs.occ(a.occ).id;
    return id.size() > 6 && id.compare(id.size() - 6, 6, "_miner") == 0;
  };
  auto common = [&](const Agent& a) { return !sim.jobs.at(a.job).appointed && !sim.jobs.at(a.job).underworld && a.job != free_company && sim.families.age(a.person) < 55.f; };
  struct Hand { Agent* a; uint8_t role; };
  std::vector<Hand> who;
  auto hire = [&](Agent* a, uint8_t role) {
    if (a) who.push_back({a, role});
    return a != nullptr;
  };
  // whoever has a cart comes first
  const int carters = sim.jobs.index("carters");
  if (!hire(pick([&](const Agent& a) { return !common(a) ? -1.f : (hasCart(sim, a) ? 100.f : 0.f) + (a.job == carters || sim.jobs.occ(a.occ).id == "laborer" ? 50.f : 0.f) + need(a); }), Carter)) return;
  if (!hire(pick([&](const Agent& a) { return a.job == gov && !sim.jobs.occ(a.occ).collects ? 1.f + a.skill : -1.f; }), Overseer))
    hire(pick([&](const Agent& a) { return digger(a) ? 1.f + a.skill : -1.f; }), Overseer);
  for (int k = 0; k < wanted; ++k)  // every other one knows the trade, and iron and copper are still dug at home
    if (k % 2 || !hire(pick([&](const Agent& a) { return digger(a) && s.occCounts[a.occ] > 1 ? 1.f + a.skill : -1.f; }), Miner))
      hire(pick([&](const Agent& a) { return common(a) ? (sim.jobs.occ(a.occ).id == "laborer" ? 3.f : 0.f) + need(a) : -1.f; }), Miner);
  auto cooks = [&](const Agent& a) {
    const std::string& id = sim.jobs.occ(a.occ).id;
    return id == "cook" ? 60.f : id == "piebaker" || id == "baker" ? 20.f : 0.f;
  };
  hire(pick([&](const Agent& a) { return common(a) ? cooks(a) + need(a) : -1.f; }), Cook);
  for (int k = 0; k < (wanted >= 5 ? 3 : 2); ++k)
    hire(pick([&](const Agent& a) { return a.job == free_company ? 100.f + a.skill : (a.job == army ? 1.f + a.skill : -1.f); }), Guard);
  const auto miners = std::count_if(who.begin(), who.end(), [](const Hand& p) { return p.role == Miner; });
  if (miners < 2) return;
  double cost = 0;
  for (auto& p : who) cost += payOf(p.role);
  cost *= rules.days + 1;
  cost += (double)who.size() * kMealsADay * (rules.days + 1) * sim.econ.mealFoodUnits * 1.6;  // GUESS: what a unit of food costs, with some to spare
  Kit kit;
  kit.picks = (int)miners, kit.tents = ((int)who.size() + 1) / 2, kit.carts = hasCart(sim, *who[0].a) ? 0 : 1;
  if (cost + kitCost(sim, town, kit) > rules.spare * s.treasury) return;
  if (!outfit(sim, town, kit)) {  // again tomorrow
    ++tally.waited;
    return;
  }
  Company& c = set(sim, Company::Caravan, town, -1, lode, *trail);
  s.treasury -= cost, c.purse = cost;
  c.kit = kit, h.kit.picks -= kit.picks, h.kit.tents -= kit.tents, h.kit.carts -= kit.carts;
  tally.ownCarts += !kit.carts;
  c.homeOn = sim.day() + rules.days;
  c.stall = sim.pickStall(*who[0].a, true);
  std::string list;
  for (auto& p : who) join(sim, c, *p.a, p.role);
  ++tally.caravans, tally.people += (int)c.who.size();
  h.caravanOn = c.homeOn + rules.rest;
  tell(sim, util::fmt("%s sends out %d people with a cart, to dig for gold %s.", s.name.c_str(), (int)c.who.size(), lodes::whereabouts(sim.world, sim.world.lodes[(size_t)lode], s).c_str()));
}

// ============================================================ the job of fetching the ore

void Goldfields::postJobs(Sim& sim) {
  for (size_t i = 0; i < claims.size(); ++i) {
    const Claim& c = claims[i];
    if (c.town < 0 || c.heap < rules.perBar) continue;
    const Company* camp = nullptr;
    bool fetched = std::any_of(jobs.begin(), jobs.end(), [&](const Job& j) { return j.lode == (int)i; });
    for (auto& k : companies)
      if (k.lode == (int)i) (k.kind == Company::Caravan ? camp = &k : camp), fetched |= k.kind == Company::Pickup;
    if (fetched || (camp && (c.heap < 0.6f * rules.load || camp->stage != Company::Working || camp->homeOn <= sim.day()))) continue;
    jobs.push_back({c.town, (int)i, sim.day(), rules.carterPay});
  }
}

void Goldfields::takeJobs(Sim& sim) {
  for (size_t k = 0; k < jobs.size();) {
    const Job j = jobs[k];
    Settlement& s = sim.world.settlements[(size_t)j.town];
    const std::vector<Vec2>* trail = claims[(size_t)j.lode].heap < 1.f ? nullptr : trailTo(sim, j.town, -1, j.lode);
    if (!trail) {
      jobs.erase(jobs.begin() + (std::ptrdiff_t)k);
      continue;
    }
    ++k;
    if (sim.season() == 3 && sim.day() % 3) continue;  // on days when the snow lets them through
    const int carters = sim.jobs.index("carters"), free_company = sim.jobs.index("adventurer"), army = sim.jobs.index("army");
    Agent *carter = nullptr, *guard = nullptr;
    float best = 0, bestGuard = 0;
    for (Agent& a : sim.agents) {
      if (a.settlement != j.town || !free(sim, a) || !spared(sim, a) || a.health < 60.f || a.fatigue > 65.f) continue;
      const std::string& id = sim.jobs.occ(a.occ).id;
      // the longer it hangs there, the less they ask who does it
      const bool any = sim.day() > j.posted && !sim.jobs.at(a.job).appointed && !sim.jobs.at(a.job).underworld;
      const bool cart = hasCart(sim, a) && !sim.jobs.at(a.job).underworld && !sim.jobs.at(a.job).appointed;
      const float v = id == "carter" ? 100.f : (cart ? 75.f : (a.job == carters || id == "laborer" ? 50.f : (any ? 1.f : 0.f)));
      if (v > 0 && v + 10.f / (1.f + a.income) > best) best = v + 10.f / (1.f + a.income), carter = &a;
      const float g = a.job == free_company ? 100.f + a.skill : (a.job == army ? 1.f + a.skill : 0.f);
      if (g > bestGuard) bestGuard = g, guard = &a;
    }
    if (guard == carter) guard = nullptr;
    Company* camp = nullptr;
    for (auto& c : companies)
      if (c.lode == j.lode && c.kind == Company::Caravan) camp = &c;
    // food for the camp: as much as it still needs
    const float meals = camp ? std::max(0.f, (float)camp->who.size() * kMealsADay * (float)(camp->homeOn - sim.day() + 1) - camp->food) : 0.f;
    const double cost = 2.0 * rules.carterPay + 2.0 * rules.guardPay + (double)(meals + 6.f) * sim.econ.mealFoodUnits * 1.6;
    if (!carter) continue;
    Kit kit;
    kit.carts = hasCart(sim, *carter) ? 0 : 1;
    if (s.treasury < cost + kitCost(sim, j.town, kit)) continue;
    if (!outfit(sim, j.town, kit)) {
      ++tally.waited;
      continue;
    }
    Company& c = set(sim, Company::Pickup, j.town, -1, j.lode, *trail);
    s.treasury -= cost, c.purse = cost;
    c.kit = kit, houses[(size_t)j.town].kit.carts -= kit.carts;
    tally.ownCarts += !kit.carts;
    c.stall = sim.pickStall(*carter, true);
    c.homeOn = (int)std::ceil(meals);  // until they have left: the meals that they take along
    join(sim, c, *carter, Carter);
    if (guard) join(sim, c, *guard, Guard);
    ++tally.pickups;
    if (hashFloat((int)c.id, sim.day(), 9922) < rules.ambush) lieInWait(sim, c, false);
    jobs.erase(jobs.begin() + (std::ptrdiff_t)--k);
  }
}

// The cheapest food in the market that the town can do without.
void Goldfields::buyFood(Sim& sim, Company& c, float meals) {
  Settlement& s = sim.world.settlements[(size_t)c.town];
  float units = meals * sim.econ.mealFoodUnits;
  for (int f : sim.econ.foods()) {
    const float each = sim.econ.def(f).nutrition, price = sim.priceOf(c.town, f);
    const float q = std::min({units / each, 0.5f * s.marketStock[(size_t)f], (float)c.purse / std::max(0.01f, price)});
    if (q <= 0.01f) continue;
    s.marketStock[(size_t)f] -= q, s.demandToday[(size_t)f] += q;
    s.marketCoin += (double)q * price, c.purse -= (double)q * price, sim.daySold_ += (double)q * price;
    c.food += q * each / sim.econ.mealFoodUnits;
    if ((units -= q * each) < 0.05f) return;
  }
}

// ============================================================ on the way

void Goldfields::walkTo(Sim& sim, const std::vector<Vec2>& trail, Agent& a, Vec2 to) {
  const Vec2 from{a.x, a.y};
  if (!a.moving && dist2(from, to) < 0.04f) return;
  std::vector<Vec2> way{from};
  if (!route(trail, from, to, way)) {  // still in town: to the gate first
    if (!a.moving) errand(sim, a, trail[0]);
    return;
  }
  a.path = std::move(way), a.pathIdx = 0, a.faceLeg = -1;
  a.moving = true, a.moveTo = LOC_errand, a.moveBuilding = -1;
  a.errandAt = to;
  a.loc = LOC_none, a.locBuilding = -1, a.room = -1, a.lying = false;
  a.listening = -1, a.leaveAt = 0, a.chatUntil = 0, a.chatWith = 0;
  a.activity = ACT_walk;
  a.busyUntil = sim.minute();
}

void Goldfields::enter(Sim& sim, Company& c, uint8_t stage) {
  c.stage = stage, c.since = sim.minute();
  if (stage != Company::Going && stage != Company::Returning) return;
  for (size_t i = 0; i < c.who.size(); ++i) c.who[i].deed = Walks, c.who[i].next = sim.minute() + (int32_t)i / 4;  // not all abreast
}

// For the days they have been out, each once.
void Goldfields::pay(Sim& sim, Company& c) {
  if (c.paidOn >= sim.day()) return;
  c.paidOn = sim.day();
  for (auto& m : c.who) {
    if (!isStill(sim, m)) continue;
    Agent& a = sim.agents[(size_t)m.agent];
    const float coin = (float)std::min(c.purse, (double)payOf(m.role));
    a.coin += coin, a.earned += coin, c.purse -= coin, tally.paid += coin;
  }
}

// home: they are back, and have done what they went out for.
void Goldfields::disband(Sim& sim, Company& c, bool home) {
  House& h = houses[(size_t)c.town];
  Settlement& s = sim.world.settlements[(size_t)c.town];
  if (home) {
    pay(sim, c);
    h.ore += c.ore, tally.home += c.ore, c.ore = 0;
    if (c.kind == Company::Scouts && c.worked >= (float)rules.search) {
      Claim& k = claims[(size_t)c.lode];
      const Lode& l = sim.world.lodes[(size_t)c.lode];
      const std::string who = c.village >= 0 ? "Scouts sent out by the village of " + sim.world.villages[(size_t)c.village].name : "Scouts from " + s.name;
      if (l.gold > 0) {
        k.known = Claim::Gold, k.town = c.town, k.village = c.village, k.foundOn = sim.day();
        ++tally.found;
        for (auto& m : c.who) {
          Agent& a = sim.agents[(size_t)m.agent];
          const float coin = (float)std::min(c.purse, (double)rules.finder / (double)c.who.size());
          a.coin += coin, a.earned += coin, c.purse -= coin, tally.paid += coin;
        }
        tell(sim, who + " have found gold " + lodes::whereabouts(sim.world, l, s) + "!");
      } else {
        k.known = Claim::Barren, ++tally.barren;
        tell(sim, who + " dug for gold " + lodes::whereabouts(sim.world, l, s) + ", and there was none.");
      }
    }
  } else {
    claims[(size_t)c.lode].heap += c.ore, c.ore = 0;  // it can be fetched another time
  }
  s.treasury += c.purse, c.purse = 0;
  if (c.cart() && !c.kit.carts && !c.who.empty() && c.who[0].role == Carter && isStill(sim, c.who[0])) {  // a hired cart wears as well
    Agent& a = sim.agents[(size_t)c.who[0].agent];
    if (hasCart(sim, a)) a.toolWear = std::min(1.f, a.toolWear + (float)(sim.minute() - c.began) / (float)Sim::kMinutesPerDay / std::max(1.f, sim.econ.def(sim.econ.carts).toolDays));
  }
  giveBack(sim, c, !home && c.stage != Company::Meeting);
  for (auto& m : c.who)
    if (isStill(sim, m)) release(sim.agents[(size_t)m.agent]);
  c.who.clear();
}

// At the gate: each brings a sack of food from the market to the cart. all: whoever is not there yet stays behind.
void Goldfields::load(Sim& sim, Company& c, bool all) {
  const int32_t m = sim.minute();
  const float meals = c.kind == Company::Pickup ? (float)c.homeOn + 4.f : (float)c.who.size() * kMealsADay * (float)(rules.food + 1);
  const float each = meals / (float)std::max<size_t>(1, c.who.size());
  bool ready = true;
  for (size_t i = 0; i < c.who.size(); ++i) {
    Member& k = c.who[i];
    Agent& a = sim.agents[(size_t)k.agent];
    if (a.moving) { ready = false; continue; }
    const Vec2 at = placeAt(sim.world, c, i, Waits);
    if (k.deed == Fetches) {
      ready = false;
      if (!isIn(a, c.stall)) {
        errand(sim, a, {}, c.stall), k.next = 0;
      } else if (!k.next) {
        k.next = m + kAtStall;
      } else if (m >= k.next) {
        buyFood(sim, c, each);
        k.deed = Brings, k.next = 0;
        errand(sim, a, at);
      }
    } else if (dist2({a.x, a.y}, at) > 4.f) {
      ready = false;
      errand(sim, a, at);
    } else {
      if (k.deed == Brings) k.deed = Waits, ++c.sacks;
      a.activity = ACT_rest;
      a.yaw = towards({a.x, a.y}, cartAt(sim.world, c));
    }
  }
  if (!ready && !all) return;
  for (size_t i = c.who.size(); i-- > 0;) {
    Agent& a = sim.agents[(size_t)c.who[i].agent];
    if (!a.moving && c.who[i].deed == Waits) continue;
    release(a);
    c.who.erase(c.who.begin() + (std::ptrdiff_t)i);
  }
  const auto miners = std::count_if(c.who.begin(), c.who.end(), [](const Member& k) { return k.role == Miner; });
  const bool cart = c.kit.carts > 0 || (!c.who.empty() && c.who[0].role == Carter);  // or it stayed behind with its owner
  if (c.who.empty() || !cart || (c.kind == Company::Caravan && (miners < 1 || c.food < (float)c.who.size() * kMealsADay))) {
    c.food = 0;  // eaten on the spot, says everybody
    disband(sim, c, false);
    return;
  }
  if (c.kind == Company::Pickup) c.homeOn = 0;
  enter(sim, c, Company::Going);
}

// A day in the camp, for each by their role.
void Goldfields::camp(Sim& sim, Company& c) {
  const int32_t m = sim.minute();
  const int h = sim.hour(), at = m % Sim::kMinutesPerDay;
  Claim& claim = claims[(size_t)c.lode];
  const bool dig = h >= kFirstDig && h < kLastDig && h != 12, night = h >= kToBed || h < kUp;
  const bool mealtime = (at >= 380 && at < 400) || (at >= 735 && at < 760) || (at >= 1110 && at < 1140);
  if (m % 60 == 0 && h == kUp) tally.nights += (int)c.who.size();
  c.lit = (h >= 17 && h < 24) || h == 6 || h == 11 || h == 12;
  int guards = 0;
  const float awake = 100.f / (sim.econ.fatigueHours * 60.f), asleep = 100.f / (sim.econ.sleepHours * 60.f) * 1.3f;
  for (size_t i = 0; i < c.who.size(); ++i) {
    Member& k = c.who[i];
    Agent& a = sim.agents[(size_t)k.agent];
    uint8_t deed = night ? Sleeps : (mealtime ? Eats : Sits);
    if (k.role == Guard) {  // the first watches at night, the others by day
      const bool first = guards++ == 0, sleeps = first ? h >= 7 && h < 14 : night;
      deed = sleeps ? Sleeps : (mealtime ? Eats : Watches);
    } else if (dig && !mealtime) {
      if (k.role == Miner) deed = claim.left > 0 ? Mines : Sits;
      else if (k.role == Overseer) deed = Oversees;
      else if (k.role == Carter) deed = h == 12 || h == 13 ? Sits : (claim.heap > 1.f ? Loads : Gathers);
      else if (k.role == Cook) deed = h == 9 || h == 10 || h == 15 ? Gathers : (h == 11 || h == 17 ? Cooks : Sits);
    }
    if (deed != k.deed) {
      k.deed = deed;
      walkTo(sim, c.trail, a, placeAt(sim.world, c, i, deed));
    } else if (deed == Watches && !a.moving && m >= k.next) {
      k.next = m + 25 + (int32_t)(20.f * hashFloat(k.agent, m, 9923)), ++k.turn;
      walkTo(sim, c.trail, a, placeAt(sim.world, c, i, deed));
    }
    if (a.moving) continue;
    switch (k.deed) {
      case Mines: {
        a.activity = ACT_work;
        const float q = std::min(claim.left, rules.digs / kDigging * (0.6f + 0.4f * a.skill / 100.f));
        claim.left -= q, claim.heap += q, tally.dug += q;
        if (a.skill < 85.f) a.skill += 0.003f;
        break;
      }
      case Sleeps: {
        a.activity = ACT_sleep, a.lying = true;
        a.fatigue = std::max(0.f, a.fatigue - awake - asleep);
        break;
      }
      case Sits: a.activity = ACT_rest; break;
      case Eats: a.activity = ACT_eat; break;
      default: a.activity = ACT_work; break;
    }
    if (((mealtime && a.hunger > 25.f) || a.hunger > 65.f) && k.deed != Sleeps) {
      if (c.food >= 1.f) {
        c.food -= 1.f;
        a.hunger = std::max(0.f, a.hunger - sim.econ.hungerPerMeal);
        ++a.mealsToday, ++sim.dayMeals_, sim.dayFoodCons_ += sim.econ.mealFoodUnits;
      } else {
        sim.eatOutside(a);
      }
    }
  }
  if (claim.left <= 0.f && claim.known == Claim::Gold) {
    claim.known = Claim::Spent;
    tell(sim, "The gold " + lodes::whereabouts(sim.world, sim.world.lodes[(size_t)c.lode], sim.world.settlements[(size_t)c.town]) + " is all dug out.");
  }
  const bool starving = c.food < (float)c.who.size() * 0.8f && std::none_of(companies.begin(), companies.end(), [&](const Company& k) { return k.lode == c.lode && k.kind == Company::Pickup; });
  const bool nobody = std::none_of(c.who.begin(), c.who.end(), [](const Member& k) { return k.role == Miner; });
  if (h >= 7 && h < 15 && (sim.day() >= c.homeOn || claim.left <= 0.f || starving || nobody || sim.season() == 3)) {
    enter(sim, c, Company::Packing);
    c.worked = 0;
    for (size_t i = 0; i < c.who.size(); ++i) c.who[i].deed = c.who[i].role == Miner ? Loads : Packs, walkTo(sim, c.trail, sim.agents[(size_t)c.who[i].agent], placeAt(sim.world, c, i, c.who[i].deed));
  }
}

void Goldfields::step(Sim& sim, Company& c, bool& over) {
  const int32_t m = sim.minute();
  for (size_t i = 0; i < c.who.size();) {
    Agent& a = sim.agents[(size_t)c.who[i].agent];
    const bool still = isStill(sim, c.who[i]) && a.settlement == c.town;
    if (still && !a.inCombat && !a.spell && a.health > 12.f) {
      ++i;
      continue;
    }
    if (isStill(sim, c.who[i])) release(a);
    c.who.erase(c.who.begin() + (std::ptrdiff_t)i);
  }
  if (c.who.empty()) {
    disband(sim, c, false), over = true;
    return;
  }
  Claim& claim = claims[(size_t)c.lode];
  const bool attacked = std::any_of(raids.begin(), raids.end(), [&](const Raid& r) { return r.company == c.id && r.stage == Raid::Fighting; });
  bool all = true;
  for (size_t i = 0; i < c.who.size(); ++i) {
    Member& k = c.who[i];
    Agent& a = sim.agents[(size_t)k.agent];
    all &= !a.moving;
    if (a.moving) continue;
    if (inPlace(a)) {
      float yaw = a.yaw;
      placeAt(sim.world, c, i, k.deed, &yaw);
      a.yaw = yaw;
      a.warmth = std::max(0.f, a.warmth - (c.lit || k.deed == Sleeps ? 0.5f : 0.1f));
      a.belonging = std::min(100.f, a.belonging + 0.05f), a.purpose = std::min(100.f, a.purpose + 0.02f);
      a.thirst = std::min(a.thirst, 45.f);  // from a spring near by
    }
    if (c.stage != Company::Working && a.hunger > 70.f) {
      if (c.food >= 1.f) c.food -= 1.f, a.hunger = std::max(0.f, a.hunger - sim.econ.hungerPerMeal), ++a.mealsToday, ++sim.dayMeals_, sim.dayFoodCons_ += sim.econ.mealFoodUnits;
      else sim.eatOutside(a);
    }
  }
  if (attacked) return;  // everything else waits
  switch (c.stage) {
    case Company::Meeting: {
      const bool late = m - c.began >= kLateMeeting;
      if (c.stall >= 0) {
        load(sim, c, late);
        over = c.who.empty();
        return;
      }
      for (size_t i = 0; i < c.who.size(); ++i) {
        Agent& a = sim.agents[(size_t)c.who[i].agent];
        const Vec2 at = placeAt(sim.world, c, i, Waits);
        if (!a.moving && dist2({a.x, a.y}, at) > 4.f) all = false, errand(sim, a, at);
      }
      if (all) enter(sim, c, Company::Going);
      else if (late) disband(sim, c, false), over = true;
      return;
    }
    case Company::Going: case Company::Returning: {
      const bool out = c.stage == Company::Going;
      bool there = true;
      for (size_t i = 0; i < c.who.size(); ++i) {
        Member& k = c.who[i];
        Agent& a = sim.agents[(size_t)k.agent];
        if (k.deed == Walks) {
          there = false;
          if (m < k.next) continue;
          k.deed = Waits;
          const uint8_t stage = c.stage;
          c.stage = out ? Company::Setting : Company::Meeting;  // places there, or round the cart at the gate
          const Vec2 at = placeAt(sim.world, c, i, out && c.kind == Company::Scouts ? Searches : Waits);
          c.stage = stage;
          walkTo(sim, c.trail, a, at);
        } else {
          there &= !a.moving;
        }
      }
      if (!there && m - c.since < kLateGoing) return;
      if (out) {
        enter(sim, c, c.kind == Company::Caravan ? Company::Setting : Company::Working);
        c.worked = 0;
        for (Member& k : c.who) k.deed = Waits;
        return;
      }
      if (c.kind == Company::Scouts || c.ore <= 0.f) {
        disband(sim, c, true), over = true;
        return;
      }
      // the one with the cart, and a guard, go on into the town
      enter(sim, c, Company::Delivering);
      pay(sim, c);
      size_t guard = 1;
      while (guard < c.who.size() && c.who[guard].role != Guard) ++guard;
      for (size_t i = c.who.size(); i-- > 1;)
        if (i != guard) release(sim.agents[(size_t)c.who[i].agent]), c.who.erase(c.who.begin() + (std::ptrdiff_t)i);
      return;
    }
    case Company::Setting: {
      for (size_t i = 0; i < c.who.size(); ++i) {
        Member& k = c.who[i];
        Agent& a = sim.agents[(size_t)k.agent];
        const uint8_t deed = k.role == Overseer ? Oversees : (k.role == Cook ? Lays : (k.role == Guard ? Watches : (i % 3 == 0 ? Gathers : Pitches)));
        if (k.deed != deed) k.deed = deed, walkTo(sim, c.trail, a, placeAt(sim.world, c, i, deed));
        else if (!a.moving) a.activity = ACT_work, c.set = std::min(1.f, c.set + 1.f / (float)kSetting);
      }
      if (c.set >= 1.f || m - c.since > 3 * kSetting) c.set = 1.f, enter(sim, c, Company::Working);
      return;
    }
    case Company::Working: {
      if (c.kind == Company::Caravan) return camp(sim, c);
      const uint8_t deed = c.kind == Company::Scouts ? Searches : Loads;
      for (size_t i = 0; i < c.who.size(); ++i) {
        Member& k = c.who[i];
        Agent& a = sim.agents[(size_t)k.agent];
        if (k.deed != deed) k.deed = deed, walkTo(sim, c.trail, a, placeAt(sim.world, c, i, deed));
        else if (!a.moving) a.activity = ACT_work;
      }
      if (!all) return;
      c.worked += 1.f;
      if (c.kind == Company::Scouts) {
        if (c.worked >= (float)rules.search) enter(sim, c, Company::Returning);
        return;
      }
      if (c.worked < (float)kLoading) return;
      c.ore = std::min(rules.load, claim.heap), claim.heap -= c.ore;
      for (auto& k : companies)
        if (k.lode == c.lode && k.kind == Company::Caravan && k.camped()) {
          const float keep = std::min(c.food, 2.f * (float)c.who.size());
          k.food += c.food - keep, c.food = keep;
        }
      enter(sim, c, Company::Returning);
      return;
    }
    case Company::Packing: {
      for (Member& k : c.who)
        if (Agent& a = sim.agents[(size_t)k.agent]; !a.moving) a.activity = ACT_work;
      if (!all) return;
      if ((c.worked += 1.f) < (float)kPacking) return;
      c.ore = std::min(rules.load, claim.heap), claim.heap -= c.ore;
      c.set = 0, c.lit = false;
      enter(sim, c, Company::Returning);
      return;
    }
    default: {  // through the streets to the mint, or to the town hall while there is none
      const int mint = houses[(size_t)c.town].mint, to = mint >= 0 ? mint : sim.townHall(c.town);
      for (Member& k : c.who) {
        Agent& a = sim.agents[(size_t)k.agent];
        if (a.moving) continue;
        if (to < 0 || isIn(a, to) || m - c.since > kLateMeeting) {
          if (&k != &c.who[0]) continue;
          disband(sim, c, true), over = true;
          return;
        }
        errand(sim, a, {}, to);
      }
      return;
    }
  }
}

// ============================================================ bandits

// Those of the town who live by robbery go after a camp at dusk, or after a cart in the morning.
void Goldfields::lieInWait(Sim& sim, const Company& c, bool camp) {
  const int bandits = sim.jobs.index("bandits");
  std::vector<Agent*> gang;
  for (Agent& a : sim.agents) {
    if (a.job != bandits || a.settlement != c.town || sim.jobs.occ(a.occ).rustles || !free(sim, a) || a.health < 55.f) continue;
    if (const auto it = lowUntil_.find(a.person); it != lowUntil_.end() && it->second > sim.day()) continue;
    gang.push_back(&a);
    if (gang.size() >= rules.gang) break;
  }
  if (gang.empty()) return;
  Raid r;
  r.town = c.town, r.lode = c.lode, r.company = c.id, r.camp = camp, r.since = sim.minute();
  // a stone's throw before the camp, or half way there
  float len = 0;
  for (size_t i = 1; i < c.trail.size(); ++i) len += dist(c.trail[i - 1], c.trail[i]);
  float to = camp ? std::max(len * 0.5f, len - 95.f) : len * (0.35f + 0.3f * hashFloat((int)c.id, 1, 9924));
  r.trail.push_back(c.trail[0]);
  for (size_t i = 1; i < c.trail.size(); ++i) {
    const float leg = dist(c.trail[i - 1], c.trail[i]);
    if (leg >= to) {
      r.trail.push_back(c.trail[i - 1] + (c.trail[i] - c.trail[i - 1]) * (to / std::max(0.1f, leg)));
      break;
    }
    to -= leg, r.trail.push_back(c.trail[i]);
  }
  if (r.trail.size() < 2) return;
  for (Agent* a : gang) {
    Member m;
    m.agent = (int)a->id, m.was = a->person;
    a->fetching = true;
    r.gang.push_back(m);
  }
  ++tally.raids;
  raids.push_back(std::move(r));
}

void Goldfields::planRaids(Sim& sim) {
  for (auto& c : companies)
    if (c.kind == Company::Caravan && c.stage == Company::Working && claims[(size_t)c.lode].heap > rules.perBar && hashFloat((int)c.id, sim.day(), 9925) < rules.raid) lieInWait(sim, c, true);
}

void Goldfields::fight(Sim& sim, Raid& r, Company& c) {
  float ours = 0, theirs = 0;
  int guards = 0;
  for (auto& m : r.gang) ours += 1.3f * strength(sim.agents[(size_t)m.agent]);
  for (auto& m : c.who) {
    const float s = strength(sim.agents[(size_t)m.agent]);
    if (m.role == Guard) theirs += (m.deed == Sleeps ? 1.0f : 1.8f) * s, ++guards;
    else theirs += 0.15f * s;  // with a pick or a ladle
  }
  const int salt = sim.minute();
  const bool held = hashFloat(r.gang[0].agent, salt, 9926) < theirs / std::max(0.01f, theirs + ours);
  auto wound = [&](int agent, float least, float more) {
    Agent& a = sim.agents[(size_t)agent];
    a.health = std::max(14.f, a.health - sim.spared(a) * (least + more * hashFloat(agent, salt, 9927)));
    if (hashFloat(agent, salt, 9928) < 0.03f) release(a), sim.killAgent(a), ++tally.killed;
  };
  const std::string town = sim.world.settlements[(size_t)r.town].name, what = r.camp ? "the gold camp of " : "a cart of gold ore on the way to ";
  for (auto& m : r.gang) wound(m.agent, held ? 18.f : 0.f, held ? 35.f : 18.f), lowUntil_[m.was] = sim.day() + (held ? rules.layLow : rules.layLow / 2);
  for (auto& m : c.who)
    if (m.role == Guard) wound(m.agent, held ? 0.f : 15.f, held ? 15.f : 28.f);
  if (held) {
    ++tally.beaten;
    tell(sim, std::string(guards ? "The guards" : "The people") + " beat off bandits who came for " + what + town + ".");
  } else {
    float& from = r.camp ? claims[(size_t)r.lode].heap : c.ore;
    r.ore = std::min(from, rules.grabs * (float)r.gang.size());
    from -= r.ore, tally.stolen += r.ore;
    r.tags.fence("the town of " + town, kNoPerson);
    if (const Agent& lead = sim.agents[(size_t)r.gang[0].agent]; true) r.tags.steal(lead.name, lead.person);
    ++tally.robbed;
    tell(sim, "Bandits robbed " + what + town + ".");
  }
  r.stage = Raid::Fleeing, r.since = salt;
}

void Goldfields::step(Sim& sim, Raid& r, bool& over) {
  const int32_t m = sim.minute();
  r.gang.erase(std::remove_if(r.gang.begin(), r.gang.end(), [&](const Member& k) {
    Agent& a = sim.agents[(size_t)k.agent];
    if (isStill(sim, k) && !a.inCombat && !a.spell && a.health > 12.f) return false;
    if (isStill(sim, k)) release(a);
    return true;
  }), r.gang.end());
  if (r.gang.empty()) {
    claims[(size_t)r.lode].heap += r.ore, over = true;  // found again beside the way
    return;
  }
  Company* c = find(r.company);
  auto flee = [&] { r.stage = Raid::Fleeing, r.since = m; };
  const Vec2 hide = r.trail.back();
  const auto spot = [&](size_t i) { return hide + polar(1.5f + 1.2f * (float)i, 2.1f * (float)i); };
  if (r.stage != Raid::Fleeing && (!c || m - r.since > kLongestRaid || (r.camp && !c->camped()))) flee();
  switch (r.stage) {
    case Raid::Creeping: {
      bool there = true;
      for (size_t i = 0; i < r.gang.size(); ++i) {
        Agent& a = sim.agents[(size_t)r.gang[i].agent];
        if (dist2({a.x, a.y}, spot(i)) < 1.f && !a.moving) continue;
        there = false;
        if (!a.moving) walkTo(sim, r.trail, a, spot(i));
      }
      if (there) r.stage = Raid::Hiding;
      return;
    }
    case Raid::Hiding: {
      for (auto& k : r.gang) sim.agents[(size_t)k.agent].activity = ACT_rest;
      if (r.camp) {
        if (sim.hour() < 23 && sim.hour() >= 5) return;
      } else {
        const Agent& lead = sim.agents[(size_t)c->who[0].agent];
        if (c->ore <= 0.f || dist({lead.x, lead.y}, hide) > 100.f) {
          if (c->stage == Company::Delivering) flee();
          return;
        }
        for (auto& k : c->who) {  // the cart is stopped
          Agent& a = sim.agents[(size_t)k.agent];
          a.moving = false, a.path.clear(), a.pathIdx = 0, a.loc = LOC_errand;
        }
      }
      r.stage = Raid::Fighting, r.since = m;
      const Agent& goal = sim.agents[(size_t)c->who[0].agent];
      const Vec2 at = r.camp ? cartAt(sim.world, *c) : Vec2{goal.x, goal.y};
      std::vector<Vec2> way;
      for (size_t i = 0; i < r.gang.size(); ++i) {
        Agent& a = sim.agents[(size_t)r.gang[i].agent];
        walkTo(sim, c->trail, a, at + polar(1.6f, 1.3f * (float)i));
      }
      for (size_t i = 0; r.camp && i < c->who.size(); ++i)
        if (Member& k = c->who[i]; k.role == Guard) k.deed = Watches, walkTo(sim, c->trail, sim.agents[(size_t)k.agent], at + polar(2.8f, 1.3f * (float)i));
      return;
    }
    case Raid::Fighting: {
      for (auto& k : r.gang)
        if (Agent& a = sim.agents[(size_t)k.agent]; !a.moving) a.activity = ACT_work;
      if (m - r.since < kFighting + 1) return;
      fight(sim, r, *c);
      if (!r.camp)  // whoever is left goes on
        for (auto& k : c->who) k.deed = Walks, k.next = m + 5;
      return;
    }
    default: {
      bool gone = m - r.since > kLateGoing;
      for (size_t i = 0; i < r.gang.size() && !gone; ++i) {
        Agent& a = sim.agents[(size_t)r.gang[i].agent];
        if (a.moving) {
          if (m - r.since < 2 && !a.path.empty() && dist2(a.path.back(), r.trail[0]) > 25.f) walkTo(sim, r.trail, a, r.trail[0]);
          continue;
        }
        if (dist2({a.x, a.y}, r.trail[0]) > 25.f) walkTo(sim, r.trail, a, r.trail[0]);
        else if (r.ore > 0) gone = true;  // the first who is home hides it
      }
      gone |= std::all_of(r.gang.begin(), r.gang.end(), [&](const Member& k) { const Agent& a = sim.agents[(size_t)k.agent]; return !a.moving && dist2({a.x, a.y}, r.trail[0]) <= 25.f; });
      if (!gone) return;
      for (auto& k : r.gang) {  // each has a part of it, and somebody has to smelt it before it is gold
        Agent& a = sim.agents[(size_t)k.agent];
        if (const float q = r.ore / (float)r.gang.size(); q > 0) {
          Loot l;
          l.who.agent = k.agent, l.who.was = k.was, l.town = r.town, l.ore = q, l.tags = r.tags;
          l.tags.steal(a.name, a.person);
          loot.push_back(std::move(l));
        }
        release(a);
      }
      r.ore = 0, over = true;
      return;
    }
  }
}

namespace {
// Who can make gold of it: smelters, and in a town that has none the goldsmiths and moneyers.
bool smelts(const Sim& sim, const Agent& a) {
  const int smelter = sim.jobs.occIndex("smelter");
  if (smelter >= 0 && sim.world.settlements[a.settlement].occCounts[(size_t)smelter] > 0) return a.occ == smelter;
  return sim.jobs.at(a.job).id == "goldsmiths";
}
}  // namespace

bool Goldfields::crooked(const Sim& sim, const Agent& s) {
  if (!smelts(sim, s)) return false;
  const float h = hashFloat((int)s.person, 1, 9930);
  if (h < sim.gold.rules.crooked) return true;
  for (const Agent& a : sim.agents)  // where all of them are honest, one is less so than the others
    if (a.alive && a.settlement == s.settlement && a.person != s.person && smelts(sim, a) && hashFloat((int)a.person, 1, 9930) <= h) return false;
  return true;
}

void Goldfields::struckDown(Sim& sim, int agent) {
  for (size_t i = 0; i < loot.size();) {
    Loot& l = loot[i];
    if (l.bought || l.who.agent != agent || l.who.was != sim.agents[(size_t)agent].person || l.to.agent < 0) { ++i; continue; }
    houses[(size_t)l.town].ore += l.ore, tally.home += l.ore;
    tell(sim, "Stolen gold ore was found on " + sim.agents[(size_t)agent].name + ", and is back with " + l.tags.ownedBy + ".");
    loot.erase(loot.begin() + (std::ptrdiff_t)i);
  }
}

// From the bandit's home to the smelter's back door, and through the furnace.
void Goldfields::step(Sim& sim, Loot& l, bool& over) {
  const int32_t m = sim.minute();
  const int gold = sim.econ.index("gold"), coal = sim.econ.index("coal");
  Agent& a = sim.agents[(size_t)l.who.agent];
  Settlement& town = sim.world.settlements[(size_t)l.town];
  if (!a.alive || a.person != l.who.was || gold < 0) {  // whoever clears out the house brings it to the town hall
    houses[(size_t)l.town].ore += l.ore, tally.home += l.ore;
    over = true;
    return;
  }
  if (l.bought) {  // an hour at the furnace, between other work
    if (m % 60 != 50 || a.loc != LOC_work || a.moving || !sim.onShift(a)) return;
    float bars = std::min(l.ore / rules.perBar, 60.f / (float)rules.smelting);
    if (coal >= 0) {
      const float need = bars * rules.coal, own = std::min(need, Sim::stored(a, coal));
      float& shelf = town.marketStock[(size_t)coal];
      const float price = sim.priceOf(l.town, coal), more = std::min({need - own, std::max(0.f, shelf), std::max(0.f, a.coin) / price});
      if (own > 0) Sim::stow(a, coal, -own);
      shelf -= more, a.coin -= more * price, a.earned -= more * price, town.marketCoin += more * price;
      town.demandToday[(size_t)coal] += need - own;
      bars *= need > 0 ? (own + more) / need : 1.f;
    }
    if (bars <= 1e-4f) return;
    l.ore -= bars * rules.perBar;
    const float coin = (float)std::min((double)(bars * sim.priceOf(l.town, gold) * 0.88f), std::max(0.0, town.marketCoin));  // as any maker
    town.marketStock[(size_t)gold] += bars, town.supplyToday[(size_t)gold] += bars;
    town.marketCoin -= coin, a.coin += coin, a.earned += coin;
    sim.paySlate(a, coin);
    tally.loot += bars;
    over = l.ore < 0.01f;
    return;
  }
  if (l.to.agent < 0) {  // at home, until they find a time to go
    if (m % 30 != 10 || sim.hour() < 8 || sim.hour() >= 21 || !free(sim, a)) return;
    const Agent* best = nullptr;
    for (const Agent& s : sim.agents)
      if (s.alive && s.settlement == a.settlement && s.storeB >= 0 && s.id != a.id && smelts(sim, s) && (!best || s.coin > best->coin) && crooked(sim, s)) best = &s;
    if (!best) return;
    l.to.agent = (int)best->id, l.to.was = best->person, l.since = m, l.until = 0;
    a.fetching = true;
    errand(sim, a, {}, best->storeB);
    return;
  }
  Agent& s = sim.agents[(size_t)l.to.agent];
  if (!a.fetching || a.inCombat || a.spell || !s.alive || s.person != l.to.was || s.storeB < 0 || m - l.since > 300 || m < l.since) {
    if (a.fetching && !a.inCombat) release(a);
    l.to = {};
    return;
  }
  if (a.moving) return;
  if (!isIn(a, s.storeB)) return errand(sim, a, {}, s.storeB);
  if (!l.until) l.until = m + 8;
  if (m < l.until) return;
  // what he has, and what the stallkeepers advance him for something that they do not ask about
  const float asks = l.ore / rules.perBar * sim.priceOf(l.town, gold) * rules.quiet, own = std::clamp(s.coin - 3.f, 0.f, asks);
  const float lent = (float)std::clamp((double)(asks - own), 0.0, std::max(0.0, town.marketCoin) * 0.05), part = asks > 0 ? (own + lent) / asks : 0.f;
  release(a);
  l.to = {};
  if (part < 0.05f) return;
  s.coin -= own, s.slate += lent, s.earned -= own + lent, town.marketCoin -= lent;
  a.coin += own + lent, a.earned += own + lent;
  tally.fenced += own + lent;
  const float rest = l.ore * (1.f - part);
  Loot left = l;
  l.ore -= rest, l.bought = true, l.who.agent = (int)s.id, l.who.was = s.person;
  l.tags.fence(s.name, s.person);
  if (rest > 0.05f) left.ore = rest, loot.push_back(std::move(left));  // l is not good after this
}

// ============================================================ the mint and the vault

// Enough in the market to smelt a bar with, and the coin to pay for it.
bool Goldfields::hasCoal(const Sim& sim, int town) const {
  const int coal = sim.econ.index("coal");
  const Settlement& s = sim.world.settlements[(size_t)town];
  return coal < 0 || (s.marketStock[(size_t)coal] >= rules.coal && s.treasury >= rules.coal * sim.priceOf(town, coal));
}

// In working hours: somebody who knows metal is called to the mint, if there is anything to do.
void Goldfields::mint(Sim& sim, int hour) {
  for (size_t t = 0; t < houses.size(); ++t) {
    House& h = houses[t];
    if (h.mint < 0 || h.mint >= (int)sim.world.buildings.size() || sim.world.buildings[(size_t)h.mint].structureId != kMint) {
      h.mint = -1;
      for (auto& b : sim.world.buildings)
        if (b.settlement == (int)t && b.structureId == kMint) h.mint = b.id;
    }
    if (h.mint < 0 || sim.townHall((int)t) < 0) continue;
    for (const bool strikes : {true, false}) {
      bool work = strikes ? h.bars >= 1.f && sim.planning.banks[t].bars >= 1.f : h.ore >= rules.perBar && hour <= 14;
      if (work && !strikes && !hasCoal(sim, (int)t)) {  // the ore waits for charcoal, which the town asks for once a day
        work = false;
        if (hour == 8) sim.world.settlements[t].demandToday[(size_t)sim.econ.index("coal")] += rules.coal * std::min(12.f, h.ore / rules.perBar), ++tally.noCoal;
      }
      if (!work || std::any_of(mintings.begin(), mintings.end(), [&](const Minting& k) { return k.town == (int)t && k.strikes == strikes; })) continue;
      Agent* best = nullptr;
      float most = 0;
      for (Agent& a : sim.agents) {
        if (a.settlement != t || !free(sim, a) || !spared(sim, a) || a.health < 50.f || a.fatigue > 75.f) continue;
        const Occupation& oc = sim.jobs.occ(a.occ);
        const std::string& guild = sim.jobs.at(a.job).id;
        const float v = sim.mints(oc) ? 200.f + a.skill : guild == "goldsmiths" ? 100.f + a.skill : (guild == "blacksmith" || guild == "founders") && oc.at != AT_forest ? 1.f + a.skill : 0.f;
        if (v > most) most = v, best = &a;
      }
      if (!best) continue;
      Minting k;
      k.town = (int)t, k.agent = (int)best->id, k.was = best->person, k.strikes = strikes;
      k.step = strikes ? Minting::ToVault : Minting::ToMint, k.since = sim.minute();
      best->fetching = true;
      errand(sim, *best, {}, strikes ? sim.townHall((int)t) : h.mint);
      mintings.push_back(k);
    }
  }
}

void Goldfields::step(Sim& sim, Minting& k, bool& over) {
  const int32_t m = sim.minute();
  Agent& a = sim.agents[(size_t)k.agent];
  House& h = houses[(size_t)k.town];
  Settlement& s = sim.world.settlements[(size_t)k.town];
  float& vault = sim.planning.banks[(size_t)k.town].bars;
  const int hall = sim.townHall(k.town);
  const bool still = a.alive && a.person == k.was && a.fetching && a.settlement == k.town && !a.inCombat && !a.spell;
  if (!still || hall < 0 || h.mint < 0 || m - k.since > 16 * 60) {  // what they had goes where it belongs
    vault += k.bars, s.treasury += k.coin;
    if (a.person == k.was && a.alive && a.fetching) release(a);
    over = true;
    return;
  }
  if (a.moving) return;
  if (a.hunger > 70.f) sim.eatOutside(a);
  const int at = k.step == Minting::ToVault || k.step == Minting::Bringing ? hall : h.mint;
  if (!isIn(a, at)) {
    errand(sim, a, {}, at);
    return;
  }
  switch (k.step) {
    case Minting::ToVault:
      k.bars = std::floor(std::min({h.bars, vault, 12.f}));
      vault -= k.bars, h.bars -= k.bars;
      k.step = k.bars >= 1.f ? Minting::ToMint : Minting::Bringing;
      return;
    case Minting::ToMint:
      k.step = k.strikes ? Minting::Striking : Minting::Smelting;
      k.next = m + (k.strikes ? rules.striking : rules.smelting);
      return;
    case Minting::Smelting: {
      a.activity = ACT_work;
      if (m >= k.next && h.ore >= rules.perBar) {
        if (!hasCoal(sim, k.town)) {
          k.step = Minting::Bringing;
          return;
        }
        h.ore -= rules.perBar, k.bars += 1.f, tally.bars += 1;
        k.next = m + rules.smelting;
        if (const int coal = sim.econ.index("coal"); coal >= 0) {
          s.demandToday[(size_t)coal] += rules.coal;
          const float cost = rules.coal * sim.priceOf(k.town, coal);
          s.marketStock[(size_t)coal] -= rules.coal, s.marketCoin += cost, s.treasury -= cost;
        }
      }
      if (h.ore < rules.perBar || sim.hour() >= 17 || k.bars >= 12.f) k.step = Minting::Bringing;
      return;
    }
    case Minting::Striking:
      a.activity = ACT_work;
      if (m < k.next) return;
      k.next = m + rules.striking;
      if (k.bars >= 1.f) {
        k.bars -= 1.f, k.coin += rules.coins;
        tally.struck += 1, tally.coin += rules.coins;
        sim.harbour.coinage += rules.coins;  // there is so much more on the island from now on, and the silver mint keeps it at that
      }
      if (k.bars < 1.f) k.step = Minting::Bringing;
      return;
    default: {
      vault += k.bars, s.treasury += k.coin;
      const float coin = (float)std::min(std::max(0.0, s.treasury), (double)rules.minterPay);
      a.coin += coin, a.earned += coin, s.treasury -= coin, tally.paid += coin;
      release(a);
      over = true;
      return;
    }
  }
}

// ============================================================ the clock

void Goldfields::minute(Sim& sim) {
  const int32_t m = sim.minute();
  if (last_ >= 0 && m != last_ + 1) {  // the clock was set: they are at home again, and the ore with them
    for (auto& c : companies) {
      houses[(size_t)c.town].ore += c.ore, tally.home += c.ore, c.ore = 0;
      disband(sim, c, false);
    }
    for (auto& r : raids) {
      claims[(size_t)r.lode].heap += r.ore;
      for (auto& k : r.gang)
        if (isStill(sim, k)) release(sim.agents[(size_t)k.agent]);
    }
    for (auto& k : mintings) {
      sim.planning.banks[(size_t)k.town].bars += k.bars, sim.world.settlements[(size_t)k.town].treasury += k.coin;
      if (Agent& a = sim.agents[(size_t)k.agent]; a.person == k.was && a.alive && a.fetching) release(a);
    }
    for (auto& l : loot)
      if (l.to.agent >= 0) {
        if (isStill(sim, l.who)) release(sim.agents[(size_t)l.who.agent]);
        l.to = {};
      }
    companies.clear(), raids.clear(), mintings.clear();
  }
  last_ = m;
  if (sim.world.lodes.empty() || houses.empty()) return;
  const int h = sim.hour(), past = m % 60;
  if (past == 10 && (h == 8 || h == 9 || h == 10))
    for (int t = 0; t < (int)houses.size(); ++t) sendCaravan(sim, t), sendScouts(sim, t);
  if (past == 0 && h >= 7 && h <= 15) postJobs(sim);
  if (past == 20 && h >= 8 && h <= 12) takeJobs(sim);
  if (past == 30 && h >= 8 && h <= 15) mint(sim, h);
  if (past == 0 && h == 19) planRaids(sim);
  auto each = [&](auto& list) {
    for (size_t i = 0; i < list.size();) {
      bool over = false;
      step(sim, list[i], over);
      if (over) list.erase(list.begin() + (std::ptrdiff_t)i);
      else ++i;
    }
  };
  each(raids), each(companies), each(mintings), each(loot);
}

void Goldfields::night(Sim& sim) {
  for (auto& c : companies) {
    c.paidOn = std::min(c.paidOn, sim.day() - 2);  // finishDay runs in the first minute of the next day
    const int today = c.paidOn;
    pay(sim, c);
    c.paidOn = std::max(today, sim.day() - 1);
  }
  const int guild = sim.jobs.index("goldsmiths");
  for (size_t t = 0; t < houses.size(); ++t) {
    House& h = houses[t];
    const Settlement& s = sim.world.settlements[t];
    // a town that has gold wants a mint
    const bool gold = h.ore > 0 || std::any_of(claims.begin(), claims.end(), [&](const Claim& c) { return c.town == (int)t && c.known == Claim::Gold; });
    if (gold && h.mint < 0 && guild >= 0 && sim.structuresIn((int)t, kMint) == 0) sim.planning.townAsks(sim, (int)t, guild, kMint);
    // and one that is short of money has some made
    const double missing = s.wagesDue - s.wagesPaid;
    h.bars = missing > 0.03 * s.wagesDue ? (float)std::ceil(missing * rules.wageDays / rules.coins) : 0.f;
    if (s.treasury < 0.3 * s.wagesDue) h.bars += 1.f;
  }
  sellBars(sim);
}

// Goldsmiths work with silver when there is no gold, so they do not bid for it: the towns look how many there are.
void Goldfields::sellBars(Sim& sim) {
  const int gold = sim.econ.index("gold");
  if (gold < 0) return;
  double have = 0, daily = 0;
  for (const Settlement& s : sim.world.settlements) have += s.marketStock[(size_t)gold];
  for (const Agent& a : sim.agents) {
    if (!a.alive) continue;
    for (auto& i : sim.jobs.occ(a.occ).inputs) {
      if (i.res == gold) daily += i.qty;
      for (auto& [res, qty] : i.instead) daily += res == gold ? qty : 0.f;
    }
    have += Sim::stored(a, gold);
  }
  for (size_t t = 0; t < houses.size() && have < daily * rules.smithDays; ++t) {
    Settlement& s = sim.world.settlements[t];
    float& vault = sim.planning.banks[t].bars;
    const double price = sim.priceOf((int)t, gold) * 0.88;  // as for any maker
    if (vault - houses[t].bars < rules.keeps + 1.f || s.marketCoin < price) continue;
    vault -= 1.f, s.marketStock[(size_t)gold] += 1.f, have += 1;
    s.supplyToday[(size_t)gold] += 1.f;
    s.marketCoin -= price, s.treasury += price;
    tally.sold += 1;
  }
}
