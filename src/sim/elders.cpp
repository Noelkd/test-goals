#include "sim/elders.h"

#include <algorithm>
#include <cmath>

#include "sim/sim.h"

namespace {
constexpr int kOnTheWay = 25, kLasts = 45, kDecides = 30;  // minutes
constexpr int kFewest = 5;                                 // who have to be there
constexpr int kHoped = 12;                                 // for so many they wait half an hour
constexpr float kOwn = 0.25f;                              // of the price a family has to have themselves
constexpr float kHungry = 75.f;
}  // namespace

bool Elders::isElder(PersonId who) const {
  return who && std::any_of(councils.begin(), councils.end(), [&](const Council& c) { return std::find(c.elders.begin(), c.elders.end(), who) != c.elders.end(); });
}

const Elders::Meeting* Elders::meetingOf(const Agent& a) const {
  if (a.fetching)
    for (const Council& c : councils)
      for (const Meeting& m : c.now)
        if ((m.speaker == (int)a.id && m.speakerIs == a.person) || std::find(m.who.begin(), m.who.end(), (int)a.id) != m.who.end()) return &m;
  return nullptr;
}

const Elders::Helper* Elders::helping(const Agent& a) const {
  if (a.fetching)
    for (const Helper& h : helpers)
      if (h.agent == (int)a.id && h.was == a.person) return &h;
  return nullptr;
}

double Elders::held() const {
  double sum = 0;
  for (const Council& c : councils) sum += c.chest;
  return sum;
}

float Elders::fullness(const Sim& sim, int village) const {
  int room = 0, people = 0;
  for (const Building& b : sim.world.buildings) {
    if (b.kind != BK_home || b.village != village) continue;
    room += std::max(1, b.capacity);
    for (PersonId id : sim.families.atHome(b.id)) people += sim.families.grown(id);
  }
  return room ? (float)people / (float)room : 0.f;
}

constexpr float kYounger = 10.f;  // years: somebody may be so much short of the age of an elder, if there is nobody older

// Somebody with some years left, whom hardly anybody bears a grudge.
void Elders::elect(Sim& sim, int village, bool tell) {
  Council& c = councils[(size_t)village];
  const VillageRules& r = sim.apprentices.rules;
  while ((int)c.elders.size() < r.elders) {
    const Agent* best = nullptr;
    float bestV = 0;
    for (const Agent& a : sim.agents) {
      if (!a.alive || !a.person || sim.villageOf(a) != village || isElder(a.person) || sim.families.age(a.person) < (float)r.elderAge - kYounger) continue;
      if (sim.families.person(a.person).house >= 0 || sim.jobs.at(a.job).underworld || sim.jobs.occ(a.occ).begs || a.alcoholic) continue;
      int against = 0;
      for (auto& [id, g] : sim.grudges.all()) against += g.against == a.person;
      const float v = (sim.families.age(a.person) < (float)r.elderAge ? sim.families.age(a.person) : 200.f - std::max(0.f, sim.families.age(a.person) - 65.f)) + 0.2f * std::min(100.f, a.standing) - 15.f * (float)against + 5.f * hashFloat((int)a.person, village, 9501);
      if (!best || v > bestV) bestV = v, best = &a;
    }
    if (!best) return;
    c.elders.push_back(best->person);
    if (!tell) continue;
    ++tally.chosen;
    c.said.push_back(best->name + " was chosen as an elder.");
    sim.logEvent(0, util::fmt("The people of %s chose %s as an elder", sim.world.villages[(size_t)village].name.c_str(), best->name.c_str()));
  }
}

void Elders::found(Sim& sim) {
  councils.assign(sim.world.villages.size(), {});
  helpers.clear(), tally = {};
  for (size_t v = 0; v < councils.size(); ++v) elect(sim, (int)v, false), councils[v].last = -(int)(v % (size_t)std::max(1, sim.apprentices.rules.every));
}

// ============================================================ the gathering

bool Elders::matters(const Sim& sim, int village) const {
  const Settlement& v = sim.world.villages[(size_t)village];
  const Council& c = councils[(size_t)village];
  return (int)c.elders.size() < sim.apprentices.rules.elders || !sim.apprentices.missing(sim, v.town, village).empty() ||
         (fullness(sim, village) > sim.apprentices.rules.full && !sim.planning.raising(village));
}

void Elders::call(Sim& sim, int village) {
  const Settlement& v = sim.world.villages[(size_t)village];
  Council& c = councils[(size_t)village];
  Meeting g;
  for (PersonId id : c.elders)
    if (const int i = sim.families.person(id).agent; i >= 0 && g.speaker < 0 && sim.contracts.free(sim, sim.agents[(size_t)i])) g.speaker = i, g.speakerIs = id;
  std::vector<int> can;
  for (const Agent& a : sim.agents)
    if (a.alive && a.settlement == v.town && (int)a.id != g.speaker && sim.villageOf(a) == village && a.hunger < kHungry && !sim.onDuty(a, sim.hour()) && sim.contracts.free(sim, a)) can.push_back((int)a.id);
  if (g.speaker < 0 && c.elders.empty() && !can.empty()) g.speaker = can.back(), g.speakerIs = sim.agents[(size_t)can.back()].person, can.pop_back();  // somebody has to open it
  if (g.speaker < 0 || (int)can.size() < (sim.minute() % 60 < 30 ? kHoped : kFewest)) return;  // in a while, or tomorrow
  // the other elders first, then the young who might be sent, and whoever else has the time
  auto first = [&](int i) { return isElder(sim.agents[(size_t)i].person) ? 0.f : (sim.families.age(sim.agents[(size_t)i].person) < sim.apprentices.rules.oldest ? 1.f : 1.5f) + hashFloat(i, sim.day(), 9502); };
  std::sort(can.begin(), can.end(), [&](int a, int b) { return first(a) < first(b); });
  // where there is room for the most of them, on the green or near it
  std::vector<Vec2> seats;
  for (int k = 0; k < 24; ++k) {
    const float ang = 2.4f * (float)k, r = 1.6f * std::sqrt((float)k) + (k ? 2.f : 0.f);
    const Vec2 p{v.plaza.x + std::cos(ang) * r, v.plaza.y + std::sin(ang) * r};
    if (sim.world.blocked(p.x, p.y, 0.5f)) continue;
    const float yaw = Shows::arrange(sim.world, p, seats);
    if (seats.size() > g.seats.size()) g.seats = seats, g.at = p, g.yaw = yaw;
  }
  const size_t n = std::min({can.size(), g.seats.size(), (size_t)sim.apprentices.rules.comers});
  if ((int)n < kFewest) return;
  g.who.assign(can.begin(), can.begin() + (std::ptrdiff_t)n);
  g.from = sim.minute() + kOnTheWay, g.until = g.from + kLasts;
  auto send = [&](int i, Vec2 to) {
    Agent& a = sim.agents[(size_t)i];
    a.fetching = true, a.listening = -1, a.seated = false, a.errandAt = to;
    sim.sendOff(a, -1);
  };
  send(g.speaker, g.at);
  for (size_t i = 0; i < n; ++i) g.were.push_back(sim.agents[(size_t)g.who[i]].person), send(g.who[i], g.seats[i]);
  c.last = sim.day();
  c.now = {std::move(g)};
}

void Elders::release(Sim& sim, int agent, PersonId was) {
  Agent& a = sim.agents[(size_t)agent];
  if (a.person != was || !a.alive) return;
  if (a.moving && a.moveTo == LOC_errand) a.moving = false, a.path.clear(), a.pathIdx = 0;
  if (!a.moving) a.loc = LOC_none, a.locBuilding = -1, a.room = -1, a.activity = ACT_idle;
  a.fetching = false, a.busyUntil = std::min(a.busyUntil, sim.minute());
}

void Elders::letGo(Sim& sim, Meeting& m) {
  release(sim, m.speaker, m.speakerIs);
  for (size_t i = 0; i < m.who.size(); ++i) release(sim, m.who[i], m.were[i]);
}

// A couple from one of the fullest homes who have the money for their part.
bool Elders::giveHome(Sim& sim, int village) {
  const Settlement& v = sim.world.villages[(size_t)village];
  const double price = sim.planning.priceAmongNeighbours(sim, v.town);
  Council& c = councils[(size_t)village];
  PersonId best = kNoPerson;
  int most = 3;  // a couple alone have no reason to move
  for (const Building& b : sim.world.buildings) {
    if (b.kind != BK_home || b.village != village) continue;
    int grown = 0;
    for (PersonId id : sim.families.atHome(b.id)) grown += sim.families.grown(id);
    if (grown <= most) continue;
    for (PersonId id : sim.families.atHome(b.id)) {
      const Person& p = sim.families.person(id);
      const PersonId with = sim.families.spouseOf(id);
      if (p.woman || !with || p.agent < 0 || p.house >= 0 || sim.families.person(with).home != b.id || sim.families.person(with).agent < 0 || sim.debts.of(id) || sim.apprentices.of(id)) continue;
      const double have = std::max(0.f, sim.agents[(size_t)p.agent].coin - 15.f) + std::max(0.f, sim.agents[(size_t)sim.families.person(with).agent].coin - 15.f) + std::min(c.chest, 0.1 * price);
      if (have < kOwn * price + 1.0 || (sim.planning.ownerOf(b.id) && sim.planning.ownerOf(b.id)->person == id)) continue;
      best = id, most = grown;
      break;
    }
  }
  if (!best) return ++tally.noFamily, false;
  // they put their money together, and the chest adds what is missing
  Agent &a = sim.agents[(size_t)sim.families.person(best).agent], &w = sim.agents[(size_t)sim.families.person(sim.families.spouseOf(best)).agent];
  const double need = kOwn * price + 16.0;
  if (a.coin < need) {
    const float hers = std::min((float)need - a.coin, std::max(0.f, w.coin - 15.f));
    w.coin -= hers, a.coin += hers;
    const float gift = (float)std::clamp(need - a.coin, 0.0, std::min(c.chest, 0.1 * price));
    c.chest -= gift, a.coin += gift;
  }
  if (sim.planning.eldersAsk(sim, v.town, village, best) != Planning::Reply::Yes) return false;
  ++tally.homes;
  c.said.push_back("The family of " + a.name + " gets a plot for a house of their own, and the neighbours will help to build it.");
  return true;
}

void Elders::decide(Sim& sim, int village) {
  const Settlement& v = sim.world.villages[(size_t)village];
  Council& c = councils[(size_t)village];
  c.said.clear();
  elect(sim, village, true);
  PersonId who = kNoPerson;
  if (const int occ = sim.apprentices.send(sim, v.town, village, &who); occ >= 0) {
    const Apprentices::Training* t = sim.apprentices.of(who);
    const std::string trade = util::lower(sim.jobs.occ(occ).name);
    c.said.push_back(sim.families.person(who).name() + " goes to " + sim.world.settlements[(size_t)t->at].name + " to learn the trade of a " + trade + " from " + sim.families.person(t->master).name() + ".");
    sim.logEvent(0, util::fmt("The elders of %s chose %s to learn the trade of a %s", v.name.c_str(), sim.families.person(who).name().c_str(), trade.c_str()));
  }
  if (fullness(sim, village) > sim.apprentices.rules.full && !sim.planning.raising(village)) giveHome(sim, village);
}

// ============================================================ neighbours who build

void Elders::help(Sim& sim) {
  const VillageRules& r = sim.apprentices.rules;
  const bool time = sim.hour() >= r.helpFrom && sim.hour() < r.helpUntil;
  for (size_t i = 0; i < helpers.size();) {
    const Helper h = helpers[i];
    Agent& a = sim.agents[(size_t)h.agent];
    const bool same = a.alive && a.person == h.was;
    if (!same || !time || a.hunger > kHungry || a.inCombat || !sim.planning.raising(sim.world.buildings[(size_t)h.building].village)) {
      if (same) release(sim, h.agent, h.was);
      helpers[i] = helpers.back(), helpers.pop_back();
      continue;
    }
    ++i;
    if (a.moving) continue;
    if (a.loc != LOC_errand || a.locBuilding != h.building) {
      sim.sendOff(a, h.building);
      continue;
    }
    a.activity = ACT_work, a.busyUntil = sim.minute() + 2;
    a.belonging = std::min(100.f, a.belonging + 0.05f);
    tally.help += sim.planning.lendAHand(h.building, 1.f / 480.f);
  }
  if (!time || sim.hour() + 1 >= r.helpUntil || sim.minute() % 15) return;
  for (size_t v = 0; v < councils.size(); ++v) {
    const Planning::Works* k = sim.planning.raising((int)v);
    if (!k || k->progress() >= 0.999f || !councils[v].now.empty()) continue;
    int n = (int)std::count_if(helpers.begin(), helpers.end(), [&](const Helper& h) { return h.building == k->building; });
    const uint32_t first = (uint32_t)hash2(sim.day(), (int)v, 9503) % (uint32_t)sim.agents.size();
    auto ask = [&](Agent& a) {
      if (!a.alive || a.settlement != k->town || sim.villageOf(a) != (int)v || a.hunger > 50.f || a.fatigue > 75.f || sim.onDuty(a, sim.hour()) || sim.families.age(a.person) > 60.f || !sim.contracts.free(sim, a)) return;
      if (a.person != k->person && sim.grudges.refuses(a.person, k->person, Grudges::Building)) return;
      a.fetching = true, a.listening = -1, a.seated = false;
      sim.sendOff(a, k->building);
      helpers.push_back({(int)a.id, k->building, a.person});
      ++n;
    };
    if (const int own = sim.families.person(k->person).agent; own >= 0 && n < r.helpers) ask(sim.agents[(size_t)own]);
    for (size_t i = 0; i < sim.agents.size() && n < r.helpers; ++i) ask(sim.agents[(first + i) % sim.agents.size()]);
  }
}

// ============================================================ day and night

void Elders::minute(Sim& sim) {
  const int32_t m = sim.minute();
  const VillageRules& r = sim.apprentices.rules;
  if (m % 10 == 0 && sim.hour() == r.hour)
    for (size_t v = 0; v < councils.size(); ++v)
      if (councils[v].now.empty() && sim.day() - councils[v].last >= r.every && matters(sim, (int)v)) call(sim, (int)v);
  for (size_t v = 0; v < councils.size(); ++v) {
    if (councils[v].now.empty()) continue;
    Meeting& g = councils[v].now[0];
    const bool lost = !sim.agents[(size_t)g.speaker].alive || sim.agents[(size_t)g.speaker].person != g.speakerIs || sim.agents[(size_t)g.speaker].inCombat;
    if (lost || m >= g.until || m < g.from - kOnTheWay) {
      if (lost && !g.decided) councils[v].last = sim.day() - r.every + 1;  // tomorrow, then
      letGo(sim, g);
      councils[v].now.clear();
      continue;
    }
    int here = 0;
    auto stand = [&](int i, uint8_t does, Vec2 at, float yaw) {
      Agent& a = sim.agents[(size_t)i];
      if (a.moving || a.loc != LOC_errand || a.inCombat) return;
      a.x = at.x, a.y = at.y, a.yaw = yaw, a.activity = does, a.busyUntil = m + 2;
      a.belonging = std::min(100.f, a.belonging + 0.3f);
      ++here;
    };
    for (size_t i = 0; i < g.who.size(); ++i)
      if (sim.agents[(size_t)g.who[i]].person == g.were[i]) stand(g.who[i], ACT_listen, g.seats[i], std::atan2(g.at.y - g.seats[i].y, g.at.x - g.seats[i].x));
    stand(g.speaker, ACT_social, g.at, g.yaw);
    if (g.decided || m < g.from + kDecides) continue;
    g.decided = true;
    if (here <= kFewest) {
      ++tally.tooFew, councils[v].last = sim.day() - r.every + 1;
      continue;
    }
    ++tally.gatherings, tally.comers += here;
    decide(sim, (int)v);
  }
  help(sim);
}

void Elders::settle(Sim& sim) {
  for (Council& c : councils) {
    for (Meeting& m : c.now) letGo(sim, m);
    c.now.clear();
  }
  for (const Helper& h : helpers) release(sim, h.agent, h.was);
  helpers.clear();
}

void Elders::night(Sim& sim) {
  for (size_t v = 0; v < councils.size(); ++v) {
    std::vector<PersonId>& e = councils[v].elders;  // those who have died, or moved away
    e.erase(std::remove_if(e.begin(), e.end(), [&](PersonId id) {
      const Person& p = sim.families.person(id);
      return !p.alive() || p.agent < 0 || p.home < 0 || sim.world.buildings[(size_t)p.home].village != (int)v;
    }), e.end());
  }
}

std::string Elders::text(const Sim& sim, const Agent& a) const {
  if (const Helper* h = helping(a)) {
    const Planning::Works* k = sim.planning.siteAt(h->building);
    return k && k->person != a.person ? "helping " + sim.planning.clientName(sim, *k) + " to build a house" : "building a house of their own";
  }
  if (const Meeting* m = meetingOf(a)) return m->speaker == (int)a.id ? "leading the gathering of the village" : "at the gathering of the village";
  return {};
}

std::string Elders::villageText(const Sim& sim, int village) const {
  if (village < 0 || village >= (int)councils.size()) return {};
  const Council& c = councils[(size_t)village];
  std::string s;
  for (PersonId id : c.elders) s += (s.empty() ? "Elders: " : ", ") + sim.families.person(id).name();
  if (s.empty()) s = "No elders";
  s += ".";
  if (!c.said.empty()) s += util::fmt(" At the gathering on day %d: ", c.last + 1);
  for (size_t i = 0; i < c.said.size(); ++i) s += (i ? " " : "") + c.said[i];
  return s;
}
