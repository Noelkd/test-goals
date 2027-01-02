#include "sim/theft.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/crowd.h"
#include "sim/sim.h"

namespace {
constexpr int kCry = 5;               // minutes a witness stands and shouts
constexpr float kLooks = -0.17f;      // cosine of the angle to either side at which they still see something (100 degrees)
constexpr float kCatch = 10.f;        // metres at which a watchman has a thief by the collar
constexpr float kStallNear = 18.f, kHomeNear = 70.f;  // how far from their pitch a thief looks for something
constexpr float kLonely = 900.f;      // and robbers, from the woods, the road or the water, for a house
constexpr float kPurseNear = 45.f, kMarkNear = 250.f;  // for a purse; and a forger for somebody to sell to
constexpr float kPoor = 3.f;          // coins with which nobody is worth robbing
constexpr int kInWait = 50;           // minutes behind a bush
constexpr float kWatchNear = 60.f;    // metres at which robbers let a watchman pass, and whoever is with them
constexpr int kSoldAfter = 240;       // minutes until a thing is with the fence
constexpr float kFenceKeeps = 3.f;    // coins a fence does not spend: food money
constexpr double kFenceLent = 0.05;   // of the coin in the tills, the most that the stallkeepers advance a fence for one thing
constexpr int kRemember = 3;          // days a theft is kept on the list

bool lawful(const Sim& sim, const Agent& a) {
  const std::string& id = sim.jobs.at(a.job).id;
  return id == "police" || id == "army";
}

bool free(const Sim& sim, const Agent& a) {
  return a.alive && !a.fetching && !a.moving && !a.inCombat && !a.spell && !a.aboard && a.boat < 0 && !a.onStage && !a.seated && a.travelPhase == 0 && a.busyUntil <= sim.minute() &&
         a.calledOn <= sim.minute() && a.deskUntil <= sim.minute() && !sim.feuds.prisoner(a);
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
  a.pries = -1;
  a.fetching = false;
}

bool lurks(const Agent& a) { return a.workAt == AT_road || a.workAt == AT_forest || a.workAt == AT_water; }  // robs whoever passes

float strength(const Agent& a) { return (0.5f + a.skill / 100.f) * std::max(0.1f, a.health / 100.f); }

// Eyes go over furniture and the counters of the stalls, but not through walls.
bool openView(const World& w, Vec2 a, Vec2 b, int floorA, int floorB) {
  const int n = (int)(dist(a, b) / 0.25f);
  for (int i = 1; i < n; ++i) {
    const Vec2 p = a + (b - a) * ((float)i / (float)n);
    floorA = w.floorAt(p.x, p.y, floorA);
    if (!w.blocked(p.x, p.y, 0.05f, false, floorA)) continue;
    const int in = w.buildingAt(p.x, p.y, 0.06f);
    if (in < 0 || w.buildings[(size_t)in].kind != BK_stall) return false;
  }
  return w.floorAt(b.x, b.y, floorA) == floorB;
}

bool same(const belongings::Thing& a, const belongings::Thing& b) {
  return a.kind == b.kind && a.res == b.res && a.owner == b.owner && a.want == b.want && a.unit == b.unit && a.paper == b.paper;
}

float worthOf(const Sim& sim, const Thefts::Theft& t) {
  return t.thing.kind == belongings::Thing::Coin ? t.ware.qty : belongings::worth(sim, t.town, t.ware);
}

std::string nameOf(const Sim& sim, const Thefts::Theft& t) {
  const std::string name = belongings::nameOf(sim, t.thing);
  return t.thing.kind == belongings::Thing::Paper ? name : util::lower(name);
}
}  // namespace

void Thefts::found() {
  thefts.clear(), attacks.clear(), calls.clear(), jobs.clear(), news.clear(), cries_.clear(), lowUntil_.clear();
  tally = Tally{};
  last_ = 0;
}

void Thefts::tell(int level, Vec2 at, bool player, const std::string& text) {
  if (news.size() >= 16) news.erase(news.begin());  // nobody is listening
  news.push_back({level, at, player, text});
}

Thefts::Theft* Thefts::find(uint32_t id) {
  for (Theft& t : thefts)
    if (t.id == id) return &t;
  return nullptr;
}

const Thefts::Call* Thefts::callOf(const Agent& a) const {
  for (const Call& c : calls)
    if (c.guard == (int)a.id && c.was == a.person) return &c;
  return nullptr;
}

const Thefts::Job* Thefts::jobOf(const Agent& a) const {
  if (a.fetching)
    for (const Job& j : jobs)
      if (j.agent == (int)a.id && j.was == a.person) return &j;
  return nullptr;
}

bool Thefts::byPlayer(const Agent& guard) const {
  const Call* c = callOf(guard);
  const Theft* t = c ? const_cast<Thefts*>(this)->find(c->theft) : nullptr;
  return t && t->thief == kPlayer && !t->over;
}

bool Thefts::crying(int agent, int32_t minute) const {
  const auto it = cries_.find(agent);
  return it != cries_.end() && it->second > minute;
}

std::string Thefts::text(const Sim& sim, const Agent& a) const {
  if (!a.fetching) return {};
  if (callOf(a)) return "looking for a thief";
  if (const Job* j = jobOf(a); j && j->cargo) return "waiting for the carts from the ship";
  if (const Job* j = jobOf(a); j && j->how == Job::Ambush) return "lying in wait for somebody with a purse";
  if (const Job* j = jobOf(a); j && j->how == Job::Purse) return "standing close to other people's purses";
  if (const Job* j = jobOf(a); j && j->how == Job::Con) return "telling somebody a story about their coin";
  if (const Job* j = jobOf(a)) return sim.world.buildings[(size_t)j->building].kind == BK_stall ? "hanging about the stalls" : "looking round somebody else's house";
  return {};
}

// ============================================================ who sees it

bool Thefts::sees(const Sim& sim, Vec2 eye, float yaw, int floor, Vec2 at, int atFloor) const {
  const World& w = sim.world;
  const float d = dist(eye, at);
  const bool out = w.insideOf(at.x, at.y, nullptr, atFloor) < 0;
  if (d > (out && sim.isNight() ? rules.seesDark : rules.sees)) return false;
  if (d > rules.hears && ((at.x - eye.x) * std::cos(yaw) + (at.y - eye.y) * std::sin(yaw)) < kLooks * d) return false;
  return openView(w, eye, at, floor, atFloor);
}

bool Thefts::looksAway(const Sim& sim, const Agent& a, int thief, PersonId who) const {
  const Families& f = sim.families;
  const Person &p = f.person(a.person), &q = f.person(who);
  if (p.spouse == who || p.father == who || p.mother == who || q.father == a.person || q.mother == a.person) return true;
  const int job = thief == kPlayer ? sim.player.job : (int)sim.agents[(size_t)thief].job;
  return (thief != kPlayer && a.homeB >= 0 && a.homeB == sim.agents[(size_t)thief].homeB) || (job == (int)a.job && sim.jobs.at(job).underworld);
}

std::vector<Thefts::Eye> Thefts::watching(const Sim& sim, int thief, PersonId who, Vec2 at, int floor, const Crowd* crowd) const {
  std::vector<Eye> out;
  auto look = [&](int i, Vec2 pos, float yaw, int f) {
    const Agent& a = sim.agents[(size_t)i];
    if (i == thief || !a.alive || a.activity == ACT_sleep || a.lying || a.spell || a.aboard || dist2(pos, at) > rules.sees * rules.sees) return;
    if (!looksAway(sim, a, thief, who) && sees(sim, pos, yaw, f, at, floor)) out.push_back({i, pos, yaw, f});
  };
  if (crowd) {
    for (const Body& b : crowd->bodies())
      if (!b.lying) look(b.agent, b.pos, b.yaw, b.floor);
  } else {
    std::vector<int> near;  // looked for by all threads
    const_cast<Sim&>(sim).sift(near, [&](const Agent& a) { return (a.travelPhase == 0 || a.moving) && a.alive && a.activity != ACT_sleep && !(dist2({a.x, a.y}, at) > rules.sees * rules.sees) && !looksAway(sim, a, thief, who) && sees(sim, {a.x, a.y}, a.yaw, sim.floorOf(a), at, floor); });
    for (const int i : near) {
      const Agent& a = sim.agents[(size_t)i];
      if (i != thief && !a.lying && !a.spell && !a.aboard) out.push_back({i, {a.x, a.y}, a.yaw, sim.floorOf(a)});
    }
  }
  return out;
}

// ============================================================ what they do about it

Thefts::Seen Thefts::react(Sim& sim, Theft& t, const std::vector<Eye>& eyes) {
  Seen seen;
  const bool player = t.thief == kPlayer;
  const int32_t m = sim.minute();
  const std::string ware = nameOf(sim, t);
  seen.witnesses = t.witnesses = (int)eyes.size();
  ++tally.thefts, tally.seen += !eyes.empty(), tally.witnesses += (int)eyes.size(), tally.worth += worthOf(sim, t);
  int shouts = 0, watchman = -1;
  std::string first, armed;
  for (const Eye& e : eyes) {
    Agent& a = sim.agents[(size_t)e.agent];
    if (lawful(sim, a) && sim.onShift(a)) {
      if (watchman < 0) watchman = e.agent;
      continue;
    }
    const bool old = sim.grudges.bears(a.person, t.who);
    const float deep = 0.5f * Grudges::temper(a.person) + 0.5f * hashFloat((int)a.person, (int)t.id, 9701);
    sim.grudges.bear(a.person, t.who, Grudges::Theft, sim.day(), t.thing.owner == e.agent ? rules.most : rules.least + (int)std::lround(deep * (float)(rules.most - rules.least)));
    if (a.inCombat) continue;
    if (old && a.health >= 25.f) {
      attacks.push_back({e.agent, t.thief, a.person, t.id, m});
      ++seen.attackers, ++tally.attacks;
      if (armed.empty()) armed = a.name;
      continue;
    }
    ++shouts;
    if (first.empty()) first = a.name;
    cries_[e.agent] = m + kCry;
    if (a.fetching || a.onStage || a.seated || a.calledOn > m || a.deskUntil > m) continue;  // they shout, but have something else in hand
    a.chatUntil = std::max(a.chatUntil, m + kCry);  // stands and points
    a.chatWith = 0;
    a.chatYaw = a.yaw = std::atan2(t.at.y - e.pos.y, t.at.x - e.pos.x);
  }
  const auto others = [](int n) { return n < 2 ? std::string() : n == 2 ? std::string(" and somebody else") : util::fmt(" and %d others", n - 1); };
  if (watchman >= 0 || shouts) {
    if (player) {
      t.bounty = std::min(rules.dearest, rules.fine + rules.perWorth * worthOf(sim, t));
      sim.player.bounty += t.bounty;
    }
    if (watchman >= 0) seen.watch = true;
    else seen.watch = callWatch(sim, t);
  }
  if (shouts) {
    tell(player ? 2 : 1, t.at, player, first + others(shouts) + (shouts > 1 ? " shout" : " shouts") + ": \"Stop, thief! Watch!\"" +
         (player && !seen.watch ? " But no watchman is near enough to hear." : ""));
  } else if (watchman >= 0) {
    tell(player ? 2 : 1, t.at, player, sim.agents[(size_t)watchman].name + (player ? " of the watch saw you take the " + ware + "." : " of the watch saw a thief take " + ware + "."));
  }
  if (seen.attackers) tell(player ? 2 : 1, t.at, player, armed + others(seen.attackers) + (seen.attackers > 1 ? " reach" : " reaches") + " for a weapon: \"" + (player ? "You again" : "That one again") + "! I will not let it pass this time!\"");
  if (watchman >= 0 && !player) arrest(sim, t, watchman);
  return seen;
}

bool Thefts::callWatch(Sim& sim, const Theft& t) {
  Agent* best = nullptr;
  float bd = rules.watchComes * rules.watchComes;
  const int police = sim.jobs.index("police");
  for (Agent& a : sim.agents) {
    if (a.job != police || !a.alive || a.fetching || a.inCombat || a.spell || a.travelPhase != 0 || a.calledOn > sim.minute() || a.activity == ACT_sleep || !sim.onShift(a)) continue;
    const float d = dist2({a.x, a.y}, t.at);
    if (d < bd) bd = d, best = &a;
  }
  if (!best) return false;
  Call c;
  c.guard = (int)best->id, c.was = best->person, c.theft = t.id;
  c.until = sim.minute() + rules.chase + (int)(std::sqrt(bd) / 3.f);  // one sees them run, and that takes longer than for the simulation
  best->fetching = true;
  best->chatUntil = 0, best->chatWith = 0;
  if (best->moving) best->moving = false, best->path.clear(), best->pathIdx = 0, best->loc = LOC_none;
  const int in = sim.world.insideOf(t.at.x, t.at.y, nullptr, t.floor);
  walkTo(sim, *best, t.at, in);
  calls.push_back(c);
  ++tally.calls;
  return true;
}

Thefts::Seen Thefts::byPlayer(Sim& sim, const Crowd& crowd, int building, const belongings::Thing& thing, const Ware& ware) {
  Theft t;
  t.id = ++last_, t.who = sim.player.person, t.building = building, t.thing = thing, t.ware = ware;
  t.town = building >= 0 ? sim.world.buildings[(size_t)building].settlement : sim.player.settlement;
  t.at = sim.player.pos, t.floor = sim.player.floor, t.when = sim.minute();
  const Seen seen = react(sim, t, watching(sim, kPlayer, t.who, t.at, t.floor, &crowd));
  thefts.push_back(std::move(t));
  return seen;
}

void Thefts::returned(Sim& sim, int building, const belongings::Thing& thing) {
  for (size_t i = thefts.size(); i-- > 0;) {
    Theft& t = thefts[i];
    if (t.thief != kPlayer || t.over || t.building != building || !same(t.thing, thing)) continue;
    t.over = true;
    sim.player.bounty = std::max(0.f, sim.player.bounty - t.bounty);
    if (t.witnesses) tell(0, t.at, true, "You put it back. The watch lets it rest, but those who saw it will remember.");
    return;
  }
}

Thefts::Seen Thefts::byVillager(Sim& sim, int agent, int building, const belongings::Thing& thing, const Ware& ware, const belongings::Tags& tags, uint32_t lot) {
  Agent& a = sim.agents[(size_t)agent];
  Theft t;
  t.id = ++last_, t.thief = agent, t.who = a.person, t.building = building, t.thing = thing, t.ware = ware;
  t.town = sim.world.buildings[(size_t)building].settlement;
  t.tags = tags, t.lot = lot;
  if (thing.kind == belongings::Thing::Coin) t.from = sim.personOf(thing.owner);
  t.tags.steal(a.name, a.person);
  t.at = {a.x, a.y}, t.floor = sim.floorOf(a), t.when = sim.minute();
  const std::vector<Eye> eyes = watching(sim, agent, t.who, t.at, t.floor, nullptr);
  if (ware.res >= 0) a.bought = (int16_t)ware.res;  // in their hands
  const Seen seen = react(sim, t, eyes);
  if (seen.witnesses) lowUntil_[a.person] = sim.day() + rules.layLow;
  thefts.push_back(std::move(t));
  return seen;
}

// ============================================================ thieves among the villagers

void Thefts::plan(Sim& sim) {
  const int32_t m = sim.minute();
  const int day = sim.day();
  const World& w = sim.world;
  for (Agent& a : sim.agents) {
    const Occupation& oc = sim.jobs.occ(a.occ);
    if (!oc.robs() || a.loc != LOC_work || a.health < 50.f || !free(sim, a) || !sim.onShift(a)) continue;
    if (const auto low = lowUntil_.find(a.person); low != lowUntil_.end() && low->second > day) continue;
    const float need = std::clamp((rules.content * 1.5f - a.coin) / rules.content, 0.2f, 1.5f);
    uint8_t steals = oc.steals;
    if (oc.loot > 0 && hashFloat((int)a.id, m, 9711) < (steals == ST_none ? 1.f : 0.5f)) {
      // a well-kept town leaves them fewer chances
      const float order = std::clamp(1.3f - w.settlements[a.settlement].safety / 100.f, 0.2f, 1.f);
      if (hashFloat((int)a.id, m, 9712) >= rules.tries * rules.purses * need * order) continue;
      const bool late = sim.hour() >= 22 || sim.hour() < 4;
      if (!(lurks(a) && late && hashFloat((int)a.id, m, 9713) < 0.4f)) {
        stalk(sim, a);
        continue;
      }
      steals = ST_homes;
    } else if (steals == ST_none) continue;
    if (a.room >= 0) continue;
    if (steals == ST_cargo) {
      const std::vector<int>& stalls = w.settlements[a.settlement].marketStalls;
      if (!sim.harbour.carting(a.settlement) || stalls.empty() || hashFloat((int)a.id, m, 9702) >= rules.waylays) continue;
      Job j;
      j.agent = (int)a.id, j.was = a.person, j.cargo = true, j.until = m + 60;
      j.building = sim.harbour.town == a.settlement && sim.harbour.dock >= 0 ? sim.harbour.dock : stalls[0];  // where it would have gone by
      j.thing.kind = belongings::Thing::OnSale;  // what is brought back goes to the market
      j.stand = {a.x, a.y};  // their place by the water
      a.fetching = true;
      walkTo(sim, a, j.stand);
      jobs.push_back(j);
      ++tally.tries;
      continue;
    }
    const bool raids = oc.steals != steals;  // one of those who rob people, and has made up their mind
    if (!raids && hashFloat((int)a.id, m, 9702) >= rules.tries * need) continue;
    const Vec2 from{a.x, a.y};
    // ---- the nearest stall, or a house where they believe nobody is up
    int at = -1;
    float best = steals == ST_stalls ? kStallNear : raids ? kLonely : kHomeNear;
    auto taken = [&](int b) { return std::any_of(jobs.begin(), jobs.end(), [&](const Job& j) { return j.building == b; }); };
    if (steals == ST_stalls) {
      for (int s : w.settlements[a.settlement].marketStalls) {
        const Building& b = w.buildings[(size_t)s];
        if (b.stallRes >= 0 && dist({b.doorX, b.doorY}, from) < best && !taken(s)) best = dist({b.doorX, b.doorY}, from), at = s;
      }
    } else {
      std::vector<std::pair<float, int>> near;
      for (const Building& b : w.buildings)
        if ((b.kind == BK_home || b.kind == BK_farmhouse) && !b.rooms.empty() && b.id != a.homeB && dist({b.doorX, b.doorY}, from) < best && !taken(b.id)) near.push_back({dist({b.doorX, b.doorY}, from), b.id});
      std::sort(near.begin(), near.end());
      for (auto& [d, b] : near) {
        const bool somebody = std::any_of(sim.agents.begin(), sim.agents.end(), [&, home = b](const Agent& o) { return o.alive && o.locBuilding == home && o.room >= 0 && o.activity != ACT_sleep; });
        if (somebody && hashFloat((int)a.id, b, (uint64_t)m + 9703) < 0.9f) continue;  // a light in the window, or voices
        at = b;
        break;
      }
    }
    if (at < 0) continue;
    // ---- and what they are after: the dearer the better, but not always the same
    const Building& b = w.buildings[(size_t)at];
    const std::vector<belongings::Inside> in = belongings::lookInto(sim, {at});
    const belongings::Thing* thing = nullptr;
    float most = 0;
    for (const belongings::Thing& t : in[0].things) {
      if (t.there && t.kind == belongings::Thing::Coin && oc.loot > 0 && t.owner >= 0 && t.owner != (int)a.id) {  // a purse in a chest
        const float v = std::min(std::max(0.f, sim.agents[(size_t)t.owner].coin) * rules.purse, 2.f * oc.loot) * (0.3f + hashFloat((int)a.id, t.owner, (uint64_t)m + 9704)) * (raids ? 4.f : 1.f);
        if (v > most) most = v, thing = &t;
        continue;
      }
      if (!t.there || t.res < 0 || (t.kind != belongings::Thing::Owned && t.kind != belongings::Thing::Store && t.kind != belongings::Thing::OnSale)) continue;
      if (t.at == belongings::Kept::Bed || t.at == belongings::Kept::Hearth || t.owner == (int)a.id) continue;
      const float v = sim.econ.def(t.res).price * (0.3f + hashFloat((int)a.id, (int)(&t - in[0].things.data()), (uint64_t)m + 9704));
      if (v > most) most = v, thing = &t;
    }
    if (!thing) continue;
    Job j;
    j.agent = (int)a.id, j.was = a.person, j.building = at, j.thing = *thing, j.until = m + 60;
    if (b.kind == BK_stall) {
      j.stand = {b.doorX, b.doorY};
      for (int k = 0; k < 8; ++k) {  // beside the counter
        const float ang = b.rot + 0.785f * (float)k;
        const Vec2 p{b.doorX + std::cos(ang) * 0.6f, b.doorY + std::sin(ang) * 0.6f};
        if (!w.blocked(p.x, p.y, 0.3f)) { j.stand = p; break; }
      }
    } else {
      const Vec2 it = b.toWorld(thing->u, thing->v);
      int room = -1;
      for (size_t r = 0; r < b.rooms.size(); ++r) {
        const Room& q = b.rooms[r];
        if (q.floor == thing->floor && thing->u >= q.u0 && thing->u <= q.u1 && thing->v >= q.v0 && thing->v <= q.v1) room = (int)r;
      }
      if (room < 0) continue;
      j.room = (int8_t)room;
      j.stand = w.roomSpot(b, room, a.id);
      bool found = false;
      for (float away = 0.6f; away < 1.3f && !found; away += 0.2f)
        for (int k = 0; k < 12 && !found; ++k) {
          const Vec2 p{it.x + std::cos(0.524f * (float)k) * away, it.y + std::sin(0.524f * (float)k) * away};
          int r = -1;
          if (w.insideOf(p.x, p.y, &r, thing->floor) == at && r == room && !w.blocked(p.x, p.y, 0.28f, true, thing->floor)) j.stand = p, found = true;
        }
    }
    a.fetching = true, a.pries = j.room;
    walkTo(sim, a, j.stand, b.kind == BK_stall ? -1 : at);
    jobs.push_back(j);
    ++tally.tries;
  }
}

bool Thefts::worthRobbing(const Sim& sim, const Agent& a, const Agent& v) const {
  return v.alive && v.id != a.id && v.coin >= kPoor && !v.aboard && !v.spell && !v.inCombat && v.activity != ACT_sleep && !lawful(sim, v) && !looksAway(sim, v, (int)a.id, a.person);
}

// Whose purse it will be.
bool Thefts::stalk(Sim& sim, Agent& a) {
  const World& w = sim.world;
  const Occupation& oc = sim.jobs.occ(a.occ);
  const int32_t m = sim.minute();
  Job j;
  j.agent = (int)a.id, j.was = a.person, j.until = m + 60;
  if (lurks(a)) {
    j.how = Job::Ambush, j.stand = {a.x, a.y};
  } else {
    if (oc.forges() && a.forged < 0.5f) return false;  // nothing to show yet
    const bool lies = oc.forges() || (oc.at == AT_market && !oc.steals);
    const Agent* best = nullptr;
    float most = 0;
    for (const Agent& v : sim.agents) {
      if (v.settlement != a.settlement || v.moving || v.travelPhase != 0 || v.lying || !worthRobbing(sim, a, v)) continue;
      const float d = dist({a.x, a.y}, {v.x, v.y});
      if (d > (oc.forges() ? kMarkNear : kPurseNear)) continue;
      const bool within = a.room >= 0 && !oc.forges();
      if (within ? v.locBuilding != a.locBuilding || v.room != a.room : v.room >= 0 && !(oc.forges() && v.loc == LOC_tavern)) continue;
      if (std::any_of(jobs.begin(), jobs.end(), [&](const Job& o) { return o.victim == (int)v.id; })) continue;
      const float score = std::min(v.coin, 25.f) * (0.4f + hashFloat((int)a.id, (int)v.id, (uint64_t)m + 9714)) / (15.f + (oc.forges() ? 0.1f * d : d));
      if (score > most) most = score, best = &v;
    }
    if (!best) return false;
    j.how = lies ? Job::Con : Job::Purse;
    j.victim = (int)best->id, j.victimWas = best->person;
    j.building = best->room >= 0 ? best->locBuilding : -1, j.room = best->room;
    const int floor = sim.floorOf(*best);
    j.stand = {best->x, best->y};
    for (int k = 0; k < 12; ++k) {
      const float ang = best->yaw + 3.1416f + 0.524f * (float)(k % 2 ? -(k + 1) / 2 : k / 2);  // rather behind them
      const Vec2 p{best->x + std::cos(ang) * 0.7f, best->y + std::sin(ang) * 0.7f};
      int r = -1;
      if (j.room >= 0 ? w.insideOf(p.x, p.y, &r, floor) == j.building && r == j.room && !w.blocked(p.x, p.y, 0.28f, true, floor) : !w.blocked(p.x, p.y, 0.3f)) {
        j.stand = p;
        break;
      }
    }
  }
  a.fetching = true;
  a.pries = j.room;
  walkTo(sim, a, j.stand, j.building);
  jobs.push_back(j);
  ++tally.tries;
  return true;
}

bool Thefts::rob(Sim& sim, Job& j) {
  Agent& a = sim.agents[(size_t)j.agent];
  const Occupation& oc = sim.jobs.occ(a.occ);
  const int32_t m = sim.minute();
  const Vec2 here = j.stand;
  if (j.there < 0) {
    j.there = m, j.until = m + (j.how == Job::Ambush ? kInWait : rules.patience);
    if (j.room >= 0) a.room = j.room, a.lying = false;
    a.x = here.x, a.y = here.y;
  }
  a.activity = ACT_idle;
  auto off = [&] {
    ++tally.gaveUp;
    release(a);
    return false;
  };
  Agent* v = nullptr;
  if (j.how == Job::Ambush) {
    float best = rules.passes;
    for (Agent& o : sim.agents) {
      if (o.room >= 0 || !o.alive) continue;
      const float d = dist({o.x, o.y}, here);
      if (d < kWatchNear && lawful(sim, o) && sim.onShift(o)) return m < j.until || off();
      if (d < best && worthRobbing(sim, a, o)) best = d, v = &o;
    }
    if (!v) return m < j.until || off();
  } else {
    v = &sim.agents[(size_t)j.victim];
    if (v->person != j.victimWas || v->moving || v->room != j.room || (j.room >= 0 && v->locBuilding != j.building) || dist({v->x, v->y}, here) > 3.f || !worthRobbing(sim, a, *v)) return off();
  }
  a.yaw = std::atan2(v->y - a.y, v->x - a.x);
  if (j.how != Job::Ambush && m < j.there + rules.bodies) return true;
  std::vector<Eye> eyes;
  if (j.how != Job::Con) {
    eyes = watching(sim, j.agent, a.person, here, sim.floorOf(a), nullptr);
    eyes.erase(std::remove_if(eyes.begin(), eyes.end(), [&](const Eye& e) { return e.agent == (int)v->id; }), eyes.end());
  }
  if (j.how == Job::Purse) {  // not while somebody looks
    const bool noticed = std::any_of(eyes.begin(), eyes.end(), [&](const Eye& e) { return hashFloat(e.agent, m, (uint64_t)j.agent + 9705) >= rules.misses * (1.2f - a.skill / 100.f); });
    if (noticed && m < j.until) return true;
    if (noticed && hashFloat(j.agent, m, 9706) >= rules.desperate * (a.coin < 4.f ? 2.f : 1.f)) return off();
  }
  if (j.how == Job::Ambush || (j.how == Job::Purse && hashFloat((int)v->id, m, 9715) < rules.feels * (1.2f - a.skill / 100.f))) eyes.push_back({(int)v->id, {v->x, v->y}, v->yaw, sim.floorOf(*v)});
  Theft t;
  t.id = ++last_, t.thief = j.agent, t.who = a.person, t.town = a.settlement, t.building = j.building;
  t.thing.kind = belongings::Thing::Coin, t.thing.owner = (int)v->id, t.thing.there = true, t.from = v->person;
  t.ware.qty = std::min(v->coin * rules.purse, oc.loot * (0.7f + 0.6f * hashFloat(j.agent, m, 9716)) * (oc.forges() ? a.forged : 1.f));
  t.tags.fence(v->name, v->person);
  t.tags.steal(a.name, a.person);
  t.at = here, t.floor = sim.floorOf(a), t.when = m;
  v->coin -= t.ware.qty;
  a.coin += t.ware.qty, a.earned += t.ware.qty;
  a.forged = 0;
  ++tally.purses, tally.coin += t.ware.qty;
  ++(j.how == Job::Ambush ? tally.waylaid : j.how == Job::Con ? tally.swindled : tally.robbed);
  if (j.how == Job::Con && hashFloat((int)v->id, m, 9717) < rules.wiser) sim.grudges.bear(v->person, a.person, Grudges::Theft, sim.day(), rules.least);
  const Seen seen = react(sim, t, eyes);
  if (j.how == Job::Ambush ? seen.watch : seen.witnesses > 0) lowUntil_[a.person] = sim.day() + rules.layLow;  // out in the wilds nobody comes after them
  thefts.push_back(std::move(t));
  release(a);
  if (seen.witnesses && !a.inCombat) sim.startMove(a, LOC_home, a.homeB);
  return false;
}

bool Thefts::step(Sim& sim, Job& j) {
  Agent& a = sim.agents[(size_t)j.agent];
  const int32_t m = sim.minute();
  if (!a.alive || a.person != j.was) {
    if (a.person == j.was) a.fetching = false, a.pries = -1;
    return false;
  }
  const bool home = j.room >= 0;
  if (a.inCombat || a.spell || !a.fetching || (j.there < 0 && m > j.until)) {
    if (a.fetching) release(a);
    a.pries = -1;
    return false;
  }
  if (a.moving) return true;
  if (a.loc != LOC_errand) {  // held up on the way
    walkTo(sim, a, j.stand, home ? j.building : -1);
    return true;
  }
  if (j.how != Job::Thing) {
    const bool on = rob(sim, j);
    if (!on) a.pries = -1;
    return on;
  }
  const Building& b = sim.world.buildings[(size_t)j.building];
  const Vec2 it = j.cargo ? a.pitch : b.kind == BK_stall ? Vec2{b.x, b.y} : b.toWorld(j.thing.u, j.thing.v);
  if (j.there < 0) {
    j.there = m, j.until = m + rules.patience;
    if (home) a.room = j.room, a.lying = false;
    a.x = j.stand.x, a.y = j.stand.y;
    a.yaw = std::atan2(it.y - a.y, it.x - a.x);
  }
  a.activity = ACT_idle;
  if (m < j.there + rules.bodies) return true;
  int noticed = 0;
  for (const Eye& e : watching(sim, j.agent, a.person, {a.x, a.y}, sim.floorOf(a), nullptr))
    noticed += hashFloat(e.agent, m, (uint64_t)j.agent + 9705) >= rules.misses * (1.2f - a.skill / 100.f);
  if (noticed) {
    if (m < j.until) return true;
    if (hashFloat(j.agent, m, 9706) >= rules.desperate * (a.coin < 4.f ? 2.f : 1.f)) {
      ++tally.gaveUp;
      release(a);
      return false;
    }
  }
  belongings::Tags tags = belongings::tagsOf(sim, j.building, j.thing);  // of cargo, as long as no dealer has bought it: the market
  int dealer = -1;
  Ware got = j.cargo ? sim.harbour.pilfer(sim, a.settlement, rules.armful, &dealer) : belongings::take(sim, j.building, j.thing);
  if (dealer >= 0) tags.fence(sim.agents[(size_t)dealer].name, sim.personOf(dealer));
  else if (j.cargo) tags.fence("the market of " + sim.world.settlements[a.settlement].name, kNoPerson);
  if (got.qty > 0.f && j.thing.kind == belongings::Thing::Coin) {  // not the last coin in the house
    const float most = std::min(got.qty * rules.purse, 2.f * sim.jobs.occ(a.occ).loot);
    sim.agents[(size_t)j.thing.owner].coin += got.qty - most, got.qty = most;
    a.coin += most, a.earned += most;
    ++tally.robbed, ++tally.purses, tally.coin += most;
  }
  if (got.qty > 0.f) {
    if (j.cargo) j.thing.res = (int16_t)got.res, ++tally.cargo;
    const Seen seen = byVillager(sim, j.agent, j.building, j.thing, got, tags, j.cargo ? 0 : unlist(sim, j.building, j.thing));
    release(a);
    if (seen.witnesses && !a.inCombat) sim.startMove(a, LOC_home, a.homeB);  // they run
  } else release(a);
  return false;
}

// ============================================================ the watch

bool Thefts::chase(Sim& sim, Call& c) {
  Agent& g = sim.agents[(size_t)c.guard];
  Theft* t = find(c.theft);
  if (!g.alive || g.person != c.was) {
    if (g.person == c.was) g.fetching = false;
    return false;
  }
  if (g.inCombat) {  // they have found them, or somebody else
    g.fetching = false;
    return false;
  }
  if (!t || t->over || sim.minute() >= c.until || (t->thief == kPlayer && sim.player.bounty < 1.f)) {
    release(g);
    return false;
  }
  if (t->thief == kPlayer) {  // Skirmish sees to it when they meet; until then they look where the player was seen
    if (!g.moving && g.loc != LOC_errand) walkTo(sim, g, t->at, sim.world.insideOf(t->at.x, t->at.y, nullptr, t->floor));
    return true;
  }
  const Agent& a = sim.agents[(size_t)t->thief];
  if (!a.alive || a.person != t->who) {
    release(g);
    return false;
  }
  if (g.moving) return true;
  const bool here = a.room >= 0 ? g.locBuilding == a.locBuilding && g.room >= 0 : dist({a.x, a.y}, {g.x, g.y}) < kCatch;
  if (here && !a.inCombat) {
    arrest(sim, *t, c.guard);
    release(g);
    return false;
  }
  if (dist({a.x, a.y}, {g.x, g.y}) > 40.f && hashFloat(c.guard, sim.minute(), 9710) >= rules.trail) {
    release(g);  // gone
    return false;
  }
  if (!a.inCombat) walkTo(sim, g, {a.x, a.y}, a.room >= 0 ? a.locBuilding : -1);
  return true;
}

void Thefts::giveBack(Sim& sim, Theft& t) {
  if (t.over) return;
  t.over = true;
  if (t.thief != kPlayer) sim.agents[(size_t)t.thief].bought = -1;
  if (t.thief != kPlayer && t.thing.kind == belongings::Thing::Coin) {  // as much as is left of it
    Agent &a = sim.agents[(size_t)t.thief], &v = sim.agents[(size_t)t.thing.owner];
    const float back = a.person == t.who ? std::clamp(a.coin, 0.f, t.ware.qty) : 0.f;
    a.coin -= back, a.earned -= back;
    if (v.alive && v.person == t.from) v.coin += back;
    else sim.world.settlements[(size_t)t.town].treasury += back;
    return;
  }
  // to its place again; if they have found another meanwhile, or are gone, it is sold at the market
  if (!belongings::putBack(sim, t.building, t.thing, t.ware) && t.ware.res >= 0) sim.world.settlements[(size_t)t.town].marketStock[(size_t)t.ware.res] += t.ware.qty;
  relist(t.lot);
}

int Thefts::recover(Sim& sim) {
  int n = 0;
  std::vector<belongings::Taken>& has = sim.player.taken;
  for (size_t i = 0; i < has.size();) {
    if (!has[i].stolen) { ++i; continue; }
    const belongings::Taken t = has[i];
    has.erase(has.begin() + (std::ptrdiff_t)i);
    ++n;
    if (!belongings::putBack(sim, t.building, t.thing, t.ware) && t.ware.res >= 0)
      sim.world.settlements[(size_t)sim.world.buildings[(size_t)t.building].settlement].marketStock[(size_t)t.ware.res] += t.ware.qty;
    relist(t.lot);
  }
  for (Theft& t : thefts) t.over = t.over || t.thief == kPlayer;
  return n;
}

void Thefts::arrest(Sim& sim, Theft& t, int guard) {
  Agent &a = sim.agents[(size_t)t.thief], &g = sim.agents[(size_t)guard];
  Settlement& town = sim.world.settlements[(size_t)t.town];
  giveBack(sim, t);
  const float fine = std::max(0.f, a.coin) * rules.caught;
  a.coin -= fine, town.treasury += fine;
  lowUntil_[a.person] = sim.day() + rules.layLow;
  g.standing += 2.f;
  town.safety = std::min(100.f, town.safety + 0.2f);
  ++tally.caught;
  tell(0, {g.x, g.y}, false, g.name + " of the watch has caught " + a.name + " with stolen " + nameOf(sim, t) + (t.thing.kind == belongings::Thing::Coin ? ". They belong to " : ". It belongs to ") + t.tags.ownedBy + ".");
}

// ============================================================ blows

// A fight that the player does not see.
void Thefts::reckon(Sim& sim, const Attack& f) {
  Agent &w = sim.agents[(size_t)f.who], &a = sim.agents[(size_t)f.thief];
  if (!w.alive || w.person != f.whoWas || !a.alive || w.inCombat || a.inCombat) return;
  const Theft* t = find(f.theft);
  if (!t || t->who != a.person || t->over) return;  // others have dealt with it
  const int32_t m = sim.minute();
  const float theirs = strength(a), ours = 1.2f * strength(w);  // the thief did not expect it
  const bool won = hashFloat(f.who, m, 9707) < ours / (ours + theirs);
  Agent& hurt = won ? a : w;
  hurt.health = std::max(5.f, hurt.health - sim.spared(hurt) * (20.f + 35.f * hashFloat((int)hurt.id, m, 9708)));
  const bool dies = hashFloat((int)hurt.id, m, 9709) < 0.02f;
  if (won) struckDown(sim, f.thief);
  if (!dies) return;
  if (hurt.fetching) return;  // whoever sent them would look for them in vain
  sim.killAgent(hurt);
  ++tally.killed;
  sim.logEvent(1, hurt.name + " was killed in a fight over stolen " + nameOf(sim, *t) + ".");
}

void Thefts::struckDown(Sim& sim, int agent) {
  if (agent < 0) return;
  for (Theft& t : thefts)
    if (t.thief == agent && t.who == sim.agents[(size_t)agent].person && !t.over) giveBack(sim, t), ++tally.beaten;
}

// ============================================================ the clock

void Thefts::minute(Sim& sim) {
  const int32_t m = sim.minute();
  if (m % 60 == 20) plan(sim);
  for (size_t i = 0; i < jobs.size();) {
    Job j = jobs[i];  // the list of thefts and calls changes in between
    const bool on = step(sim, j);
    if (on) jobs[i++] = j;
    else jobs.erase(jobs.begin() + (std::ptrdiff_t)i);
  }
  for (size_t i = 0; i < calls.size();)
    if (chase(sim, calls[i])) ++i;
    else calls.erase(calls.begin() + (std::ptrdiff_t)i);
  // whoever was not taken over by Skirmish is not near the player
  for (size_t i = 0; i < attacks.size();) {
    if (m - attacks[i].since < 2) { ++i; continue; }
    const Attack f = attacks[i];
    attacks.erase(attacks.begin() + (std::ptrdiff_t)i);
    if (f.thief != kPlayer) reckon(sim, f);
  }
  for (auto it = cries_.begin(); it != cries_.end();) it = it->second <= m ? cries_.erase(it) : std::next(it);
  for (Theft& t : thefts)
    if (t.thief != kPlayer && !t.over && m - t.when >= kSoldAfter) sellOn(sim, t);
  for (Theft& t : thefts)  // sold from the stalls
    if (t.hawked && sim.world.settlements[(size_t)t.town].marketStock[(size_t)t.ware.res] < 0.05f) t.hawked = false;
}

// ============================================================ tags

// They lie in front: the first place on the stall is for the one hawked first. A table shows them only where no stall sells such things.
const Thefts::Theft* Thefts::lotAt(const Sim& sim, int building, const belongings::Thing& thing) const {
  if (thing.kind != belongings::Thing::OnSale || building < 0) return nullptr;
  const int town = sim.world.buildings[(size_t)building].settlement;
  int nth = 0;
  for (const Theft& t : thefts)
    if (t.hawked && t.town == town && t.ware.res == thing.res && nth++ == thing.unit) {
      for (const int s : sim.world.settlements[(size_t)town].marketStalls)
        if (sim.world.buildings[(size_t)s].stallRes == thing.res) return thing.table < 0 && s == building ? &t : nullptr;
      return &t;
    }
  return nullptr;
}

uint32_t Thefts::unlist(const Sim& sim, int building, const belongings::Thing& thing) {
  const Theft* t = lotAt(sim, building, thing);
  if (!t) return 0;
  find(t->id)->hawked = false;
  return t->id;
}

void Thefts::relist(uint32_t lot) {
  if (Theft* t = lot ? find(lot) : nullptr) t->hawked = true;
}

bool Thefts::canFence(const Sim& sim, const Agent& f, const belongings::Taken& t) const {
  return f.alive && sim.jobs.occ(f.occ).fences && t.ware.res >= 0 && t.ware.qty > 0.f && t.tags.stolen();
}

float Thefts::fencePays(const Sim& sim, const Agent& f, int town, const Ware& w) const {
  const float price = belongings::worth(sim, town, w) * rules.fence, own = std::clamp(f.coin - kFenceKeeps, 0.f, price);
  return own + std::min(price - own, (float)(std::max(0.0, sim.world.settlements[(size_t)town].marketCoin) * kFenceLent));
}

float Thefts::fence(Sim& sim, Agent& f, int town, const Ware& w, belongings::Tags& tags) {
  const float pay = fencePays(sim, f, town, w), own = std::min(pay, std::max(0.f, f.coin - kFenceKeeps)), lent = pay - own;
  f.coin -= own, f.slate += lent, sim.world.settlements[(size_t)town].marketCoin -= lent;
  f.earned -= pay;
  Sim::stow(f, w.res, w.qty);
  tags.fence(f.name, f.person);
  ++tally.fenced;
  return pay;
}

float Thefts::sellToFence(Sim& sim, int agent, size_t i) {
  Agent& f = sim.agents[(size_t)agent];
  if (i >= sim.player.taken.size() || !canFence(sim, f, sim.player.taken[i])) return -1.f;
  belongings::Taken t = sim.player.taken[i];
  sim.player.taken.erase(sim.player.taken.begin() + (std::ptrdiff_t)i);
  const float pay = fence(sim, f, f.settlement, t.ware, t.tags);
  sim.player.coin += pay;
  return pay;
}

// What they got away with goes to a fence, or, in a town without one, straight among the wares of the market.
void Thefts::sellOn(Sim& sim, Theft& t) {
  t.over = true;
  if (t.ware.res < 0) return;  // coin needs no fence
  Agent& a = sim.agents[(size_t)t.thief];
  Settlement& town = sim.world.settlements[(size_t)t.town];
  float& shelf = town.marketStock[(size_t)t.ware.res];
  if (!a.alive || a.person != t.who) {
    shelf += t.ware.qty, t.hawked = true;
    return;
  }
  Agent* buyer = nullptr;  // whoever can pay best
  for (Agent& f : sim.agents)
    if (f.alive && f.settlement == t.town && f.id != a.id && sim.jobs.occ(f.occ).fences && (!buyer || f.coin > buyer->coin)) buyer = &f;
  float pay;
  if (buyer) {
    pay = fence(sim, *buyer, t.town, t.ware, t.tags);
  } else {
    pay = (float)std::clamp((double)(worthOf(sim, t) * rules.fence), 0.0, std::max(0.0, town.marketCoin));
    town.marketCoin -= pay;
    shelf += t.ware.qty, t.hawked = true;
    ++tally.hawked;
  }
  a.coin += pay, a.earned += pay;
  if (a.bought == t.ware.res) a.bought = -1;
}

void Thefts::settle(Sim& sim) {
  const int day = sim.day();
  thefts.erase(std::remove_if(thefts.begin(), thefts.end(), [&](const Theft& t) { return day - t.when / Sim::kMinutesPerDay > kRemember; }), thefts.end());
  for (auto it = lowUntil_.begin(); it != lowUntil_.end();) it = it->second <= day ? lowUntil_.erase(it) : std::next(it);
}
