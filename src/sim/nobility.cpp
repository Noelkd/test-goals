#include "sim/nobility.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/util.h"
#include "core/xml.h"
#include "sim/sim.h"

namespace {
// First guesses, meant to be tuned by playing.
constexpr int kLetters = 2;  // a day, under the seal of the house
constexpr int kPromiseDays = 14;      // how long a lord keeps a promise made to the player
constexpr int kPleaEvery = 3;         // days between two requests to the same lord
constexpr int kRiotEvery = 10;        // days before people have the heart to riot again
constexpr float kHungryTown = 12.f;   // days of food under which a lord buys in more
constexpr float kPlentyTown = 20.f;   // and what the town it is bought from must have
constexpr int kSeatWaits = 10;        // days an empty seat waits before somebody from the town takes it
constexpr size_t kNewsKept = 200;

}  // namespace

std::string Nobility::perHundred(float tax) {
  const float v = std::round(tax * 200.f) * 0.5f;
  return util::fmt(v == std::floor(v) ? "%.0f" : "%.1f", v) + (v == 1.f ? " coin" : " coins");
}

bool NobleRules::load(const std::string& assetsDir, std::string& err) {
  const std::string path = util::pathJoin(assetsDir, "nobility/houses.xml");
  xml::Node root;
  if (!xml::parseFile(path, root, err)) return false;
  *this = NobleRules{};
  if (const xml::Node* r = root.child("rule")) {
    auto num = [&](const char* key, float& v) {
      if (r->has(key)) v = std::strtof(r->attr(key).c_str(), nullptr);
    };
    num("tax-level", taxLevel), num("tax-min", taxMin), num("tax-max", taxMax), num("tax-free", taxFree), num("house-share", houseShare);
    num("crown-share", crownShare), num("upkeep", upkeep), num("watch-cost", watchCost), num("feast-cost", feastCost);
    num("alms", alms), num("riot-below", riotBelow);
    float every = (float)feastEvery;
    num("feast-every", every);
    feastEvery = std::max(1, (int)every);
    num("war-cost", warCost), num("war-fund", warFund), num("ransom-lord", ransomLord), num("ransom-noble", ransomNoble);
    auto days = [&](const char* key, int& v) {
      float f = (float)v;
      num(key, f);
      v = std::max(1, (int)f);
    };
    days("battle-every", battleEvery), days("war-days", warDays), days("truce-days", truceDays);
    wars = r->attr("wars", "true") == "true";
  }
  if (const xml::Node* n = root.child("leases")) {
    bool good = true;
    auto num = [&](const char* key, float& v, float least, float most) {
      if (!n->has(key)) return;
      v = std::strtof(n->attr(key).c_str(), nullptr);
      if (!(v >= least && v <= most)) good = false, err = path + ": bad value for " + key + " in <leases>";
    };
    auto days = [&](const char* key, int& v) {
      float f = (float)v;
      num(key, f, 1, 10000);
      v = (int)f;
    };
    num("rent", leases.rent, 0, 100), num("most", leases.most, 0, 100), num("rise", leases.rise, 0, 1), num("behind", leases.behind, 0, 10000);
    num("keeps", leases.keeps, 0, 10000), num("tax", leases.tax, 0, 1), num("tithe", leases.tithe, 0, 100), num("tithe-shop", leases.titheShop, 0, 100);
    days("days", leases.days), days("every", leases.every), days("notice", leases.notice);
    if (!good) return false;
  }
  if (!(taxLevel > 0.f)) {
    err = path + ": tax-level must be above 0";
    return false;
  }
  if (!(taxMin >= 0.f && taxMin <= taxMax && taxMax <= 0.5f)) {
    err = path + ": tax-min and tax-max must be in order, between 0 and 0.5";
    return false;
  }
  if (!(houseShare >= 0.f && houseShare <= 1.f && crownShare >= 0.f && crownShare <= 1.f)) {
    err = path + ": house-share and crown-share must be between 0 and 1";
    return false;
  }
  for (auto* h : root.childrenOf("house")) {
    const std::string c = h->attr("colour", "#808080");
    HouseDef d{h->attr("name"), c.size() == 7 ? (uint32_t)std::strtoul(c.c_str() + 1, nullptr, 16) : 0x808080u};
    if (d.name.empty()) {
      err = util::fmt("%s:%d: a house needs a name", path.c_str(), h->line);
      return false;
    }
    houses.push_back(std::move(d));
  }
  if (houses.empty()) {
    err = path + ": no <house> in the file";
    return false;
  }
  return true;
}

// ============================================================ who is who

int Nobility::seatOf(int agent) const {
  for (size_t s = 0; s < seats.size(); ++s)
    if (agent >= 0 && seats[s].ruler == agent) return (int)s;
  return -1;
}

int Nobility::houseOf(const Sim& sim, const Agent& a) const {
  if (guild_ < 0 || a.job != guild_ || a.settlement >= seats.size()) return -1;
  const Feuds::Prisoner* p = sim.feuds.prisoner(a);
  return seats[p ? (size_t)p->home : a.settlement].house;
}

bool Nobility::isNoble(const Agent& a) const { return guild_ >= 0 && a.job == guild_ && (a.occ == lord_ || a.occ == noble_); }

std::string Nobility::title(const Sim& sim, const Agent& a) const {
  if (guild_ < 0 || a.job != guild_) return {};
  const bool she = sim.families.person(a.person).woman;
  const int seat = seatOf((int)a.id);
  if (seat >= 0) return sim.world.settlements[(size_t)seat].isCity ? (she ? "Queen" : "King") : (she ? "Baroness" : "Baron");
  if (isNoble(a)) return she ? "Lady" : "Lord";
  if (a.occ == knight_) return she ? "Dame" : "Sir";
  return {};
}

std::string Nobility::styled(const Sim& sim, const Agent& a) const {
  const std::string t = title(sim, a);
  return t.empty() ? a.name : t + " " + a.name;
}

std::string Nobility::manorName(int seat) const {
  return seat >= 0 && seat < (int)houses.size() ? houses[(size_t)seat].name + " Manor" : std::string("Manor");
}

Nobility::Character Nobility::character(const Sim& sim, uint32_t agent) const {
  const uint64_t seed = sim.world.params.seed;
  const int who = (int)sim.agents[agent].person;
  return {hashFloat(who, 1, seed + 4001u), hashFloat(who, 2, seed + 4001u), hashFloat(who, 3, seed + 4001u)};
}

const char* Nobility::mood(int seat) const {
  if (seat < 0 || seat >= (int)seats.size()) return "indifferent";
  const float l = seats[(size_t)seat].loyalty;
  return l < rules.riotBelow ? "ready to riot" : (l < 38.f ? "angry" : (l < 52.f ? "grumbling" : (l < 70.f ? "content" : "devoted")));
}

bool Nobility::inHousehold(const Sim& sim, const Agent& a, int seat) const {
  return a.alive && a.job == guild_ && a.settlement == seat && !sim.feuds.prisoner(a);
}

void Nobility::tell(const Sim& sim, int seat, int level, const std::string& text) {
  news.push_back({sim.minute(), seat, level, text});
  if (news.size() > kNewsKept) news.erase(news.begin(), news.begin() + (std::ptrdiff_t)(news.size() - kNewsKept));
}

// ============================================================ founding and succession

void Nobility::raise(Sim& sim) {
  houses.clear(), seats.clear(), news.clear(), household_.clear();
  guild_ = sim.jobs.index("nobility");
  lord_ = sim.jobs.occIndex("lord"), noble_ = sim.jobs.occIndex("noble");
  steward_ = sim.jobs.occIndex("house_steward"), knight_ = sim.jobs.occIndex("house_knight");
  if (guild_ < 0 || lord_ < 0 || noble_ < 0 || rules.houses.empty()) return;  // a game without nobles
  const size_t n = sim.world.settlements.size(), H = rules.houses.size();
  const size_t first = (size_t)(hash64(sim.world.params.seed * 77u + 5u) % H);
  for (size_t s = 0; s < n; ++s) {
    Settlement& town = sim.world.settlements[s];
    const HouseDef& d = rules.houses[(first + s) % H];
    House h;
    h.name = s < H ? d.name : d.name + " the Younger";
    h.colour = d.colour;
    h.manor = (size_t)guild_ < town.guildHall.size() ? town.guildHall[(size_t)guild_] : -1;
    houses.push_back(h);
    if (h.manor >= 0) {
      sim.world.buildings[(size_t)h.manor].name = manorName((int)s);
      sim.world.buildings[(size_t)h.manor].livery = h.colour;
    }
    Seat seat;
    seat.house = (int)s;
    seat.coffer = 3.0 * town.population;
    seat.lastFeast = -(int)(hash64(sim.world.params.seed + s * 131u) % (uint64_t)rules.feastEvery);  // not all on one day
    seats.push_back(seat);
  }
}

void Nobility::found(Sim& sim) {
  if (seats.empty()) return;
  for (Agent& a : sim.agents) {
    if (a.job != guild_) continue;
    const bool blood = a.occ == lord_ || a.occ == noble_;
    a.rank = a.occ == lord_ ? 2 : (blood ? 1 : 0);
    a.coin = a.occ == lord_ ? 400.f : (blood ? 200.f : 50.f);
    a.skill = std::max(a.skill, 45.f);
    a.standing = 0;
    a.patrolDuty = false;
    if (a.occ == lord_ && seats[a.settlement].ruler < 0) seats[a.settlement].ruler = (int)a.id, seats[a.settlement].person = a.person;
  }
  for (Seat& s : seats)
    if (s.ruler >= 0) {
      const Character c = character(sim, (uint32_t)s.ruler);
      s.tax = std::clamp(std::round(rules.taxLevel * (0.012f + 0.058f * c.greed) / rules.taxStep()) * rules.taxStep(), rules.taxMin, rules.taxMax);
      s.loyalty = 55.f + 10.f * c.mercy;
    }
  gather(sim);
}

void Nobility::gather(const Sim& sim) {
  std::vector<std::vector<Member>> now(seats.size());
  std::vector<int> train(seats.size(), 1);
  for (const Agent& a : sim.agents) {
    if (a.settlement >= seats.size() || !inHousehold(sim, a, a.settlement)) continue;
    const size_t s = a.settlement;
    Member m;
    m.agent = (int)a.id;
    // the knights ride along, and one of the family who is learning how to rule
    if (seats[s].ruler == (int)a.id) m.place = 0;
    else if (a.occ == knight_) m.place = train[s]++;
    else if (a.occ == noble_ && std::none_of(now[s].begin(), now[s].end(), [&](const Member& o) { return o.place > 0 && sim.agents[(size_t)o.agent].occ == noble_; })) m.place = train[s]++;
    else m.place = -1;
    if (s < household_.size())
      for (const Member& old : household_[s])
        if (old.agent == m.agent && (old.place < 0) == (m.place < 0)) m.sentTo = old.sentTo;
    now[s].push_back(m);
  }
  household_ = std::move(now);
}

PersonId Nobility::heir(const Sim& sim, int seat) const {
  const Seat& s = seats[(size_t)seat];
  const PersonId of = s.person ? s.person : s.last;
  if (!of) return kNoPerson;
  const Families& f = sim.families;
  auto near = [&](const Person& p) {  // of those who left the house only children, grandchildren, brothers and sisters are called back
    const Person& o = f.person(of);
    for (PersonId q : {p.father, p.mother})
      if (q && (q == of || q == o.father || q == o.mother || f.person(q).father == of || f.person(q).mother == of)) return true;
    return false;
  };
  auto fit = [&](const Person& p) {
    if (p.id == of || p.id == sim.player.person || !f.grown(p.id) || (p.house >= 0 && (p.house != s.house || p.town != seat))) return false;  // or they belong to another house now
    if (p.house < 0 && p.id != f.spouseOf(of) && !near(p)) return false;
    return p.agent < 0 || (sim.agents[(size_t)p.agent].alive && !sim.feuds.prisoner(sim.agents[(size_t)p.agent]));
  };
  PersonId next = f.heirOf(of, fit);
  const PersonId spouse = f.spouseOf(of);
  if (!next)  // no kin at all: the eldest of those who were taken into the house
    for (PersonId id : f.living(seat))
      if (const Person& p = f.person(id); p.house == s.house && fit(p) && (!next || p.born < f.person(next).born)) next = id;
  if (!next || !spouse || next == spouse || !fit(f.person(spouse))) return next;
  const auto kids = f.childrenOf(of);
  const bool small = std::any_of(kids.begin(), kids.end(), [&](PersonId k) { return !f.grown(k); });
  const bool line = std::any_of(kids.begin(), kids.end(), [&](PersonId k) { return fit(f.person(k)); });
  return small && !line ? spouse : next;
}

void Nobility::crown(Sim& sim, int seat, int agent) {
  Seat& s = seats[(size_t)seat];
  Agent& a = sim.agents[(size_t)agent];
  Settlement& town = sim.world.settlements[(size_t)seat];
  if (a.occ != lord_) {
    town.occCounts[a.occ]--;
    town.occCounts[(size_t)lord_]++;
    a.occ = (uint16_t)lord_;
    sim.families.person(a.person).trade = lord_;
  }
  a.rank = 2;
  s.ruler = agent;
  s.person = a.person;
  s.last = kNoPerson;
  s.rulesSince = sim.day();
  s.taxPromise = s.almsPromise = s.watchPromise = -1;  // promises die with those who made them
  s.feastPromise = false;
  s.loyalty += (55.f - s.loyalty) * 0.5f;              // a fresh start, half way
}

void Nobility::checkRulers(Sim& sim, bool tonight) {
  const int32_t now = sim.minute();
  for (size_t i = 0; i < seats.size(); ++i) {
    Seat& s = seats[i];
    if (s.playerRules) continue;
    std::string text;
    if (s.ruler >= 0) {
      const Agent& old = sim.agents[(size_t)s.ruler];
      if (old.person == s.person && old.alive && old.occ == lord_ && (s.captive || inHousehold(sim, old, (int)i))) continue;
      text = styled(sim, old) + " of " + sim.world.settlements[i].name + " is dead.";
      s.last = s.person;
      s.ruler = -1, s.person = kNoPerson;
      s.captive = false;
    } else if (!s.last || (!tonight && now % 60)) {
      continue;
    }
    const bool died = !text.empty();
    const PersonId next = heir(sim, (int)i);
    if (!next) {  // small children of the house may still grow into the seat
      if (died) tell(sim, (int)i, 2, text + " Nobody of House " + houses[(size_t)s.house].name + " is left to take the seat.");
      if (died) gather(sim);
      continue;
    }
    const Person& p = sim.families.person(next);
    const bool here = p.town == (int)i && p.agent >= 0;
    if (here ? sim.agents[(size_t)p.agent].travelPhase == 0 && !sim.agents[(size_t)p.agent].inCombat && !sim.agents[(size_t)p.agent].spell : tonight || now % Sim::kMinutesPerDay == 0 || (p.town == (int)i && p.house < 0)) {
      if (p.house != s.house) sim.joinHouse(next, (int)i, true);
      if (here) crown(sim, (int)i, p.agent);
    }
    if (s.ruler >= 0) tell(sim, (int)i, 2, (died ? text + " " : std::string()) + styled(sim, sim.agents[(size_t)s.ruler]) + (died ? " rules now." : " rules " + sim.world.settlements[i].name + " now."));
    else if (died) tell(sim, (int)i, 2, text + " " + p.name() + " is called to the seat.");
    gather(sim);
  }
}

// ============================================================ rising into the nobility

int Nobility::freePosts(const Sim& sim, int seat, int occ) const {
  if (seat < 0 || seat >= (int)seats.size() || occ < 0) return 0;
  const Occupation& o = sim.jobs.occ(occ);
  int n = sim.world.settlements[(size_t)seat].isCity ? o.perCity : o.perTown;
  if (occ == noble_) {  // grown children who wait for a place of their own count, and so do those held prisoner
    for (PersonId id : sim.families.living(seat)) {
      const Person& p = sim.families.person(id);
      n -= p.house >= 0 && id != seats[(size_t)seat].person && sim.families.grown(id) && (p.agent < 0 || sim.agents[(size_t)p.agent].alive);
    }
    return std::max(0, n - (sim.player.nobleOf == seat));
  }
  for (const Agent& a : sim.agents) n -= a.alive && (int)a.occ == occ && a.settlement == seat;
  return std::max(0, n);
}

bool Nobility::mayFollow(const Person& p, int occ) const {
  if (occ == noble_ || occ == lord_) return p.house >= 0;
  return occ != knight_;  // knights are picked from the soldiers
}

int Nobility::worthiest(const Sim& sim, int seat, bool soldier) const {
  const int army = sim.jobs.index("army");
  int best = -1;
  float most = 0;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.settlement != seat || a.job == guild_ || a.travelPhase != 0 || a.inCombat) continue;
    if (soldier ? (int)a.job != army : sim.jobs.at(a.job).underworld) continue;
    const float worth = a.skill + 0.5f * std::min(a.standing, 200.f) + 15.f * a.rank + std::min(a.coin, 6000.f) / 100.f;
    if (worth > most) most = worth, best = (int)a.id;
  }
  return best;
}

void Nobility::ennoble(Sim& sim, int agent, int occ) {
  Agent& a = sim.agents[(size_t)agent];
  const int seat = a.settlement;
  if (houses[(size_t)seat].manor < 0) return;
  const bool blood = occ == lord_ || occ == noble_;
  if (blood) sim.joinHouse(a.person, seat, true);  // husband or wife and small children too; they take its name
  if (a.occ != occ && !sim.changeTrade(a, occ)) return;
  a.rank = occ == lord_ ? 2 : (occ == noble_ ? 1 : 0);
  a.standing = 0;
  a.patrolDuty = false;
  a.skill = std::max(a.skill, 45.f);
  const int manor = houses[(size_t)seat].manor;
  if (!sim.families.spouseOf(a.person)) sim.setHome(a.person, manor);  // a married knight sleeps at home
  a.workB = manor;
  gather(sim);
}

void Nobility::foundHouse(Sim& sim, int seat, int agent) {
  Seat& s = seats[(size_t)seat];
  Agent& a = sim.agents[(size_t)agent];
  const std::string trade = util::lower(sim.jobs.occ(a.occ).name), full = a.name;
  House& h = houses[(size_t)s.house];
  if (h.manor < 0) return;  // nowhere to live
  const std::vector<PersonId> town_ = sim.families.living(seat);
  for (PersonId id : town_)  // small children of the old house go to live in the town
    if (sim.families.person(id).house == s.house) sim.leaveHouse(id);
  h.name = sim.families.person(a.person).surname;
  if (h.manor >= 0) sim.world.buildings[(size_t)h.manor].name = manorName(s.house);
  ennoble(sim, agent, lord_);
  crown(sim, seat, agent);
  s.freeSince = -1;
  gather(sim);
  const Settlement& town = sim.world.settlements[(size_t)seat];
  tell(sim, seat, 2, full + ", once a " + trade + ", took the empty seat of " + town.name + ". " + styled(sim, a) + " founds House " + h.name + ".");
}

void Nobility::fillPosts(Sim& sim) {
  for (size_t i = 0; i < seats.size(); ++i) {
    Seat& s = seats[i];
    Rng rng = Rng::fromSeed(hash2(sim.day(), (int)i, sim.world.params.seed), 808);
    if (s.ruler < 0 && !s.playerRules) {
      if (s.freeSince < 0) s.freeSince = sim.day();
      bool kin = s.last && heir(sim, (int)i);  // on the way, or held prisoner
      for (PersonId id : sim.families.living((int)i)) kin |= sim.families.person(id).house == s.house && sim.families.grown(id);
      const int who = !kin && sim.day() - s.freeSince >= kSeatWaits ? worthiest(sim, (int)i, false) : -1;
      if (who >= 0) foundHouse(sim, (int)i, who);
      continue;
    }
    if (!governs((int)i) && !s.playerRules) continue;
    const std::string town = sim.world.settlements[i].name;
    for (int occ : {noble_, knight_}) {
      if (occ < 0 || !rng.chance(occ == noble_ ? 0.05f : 0.15f) || freePosts(sim, (int)i, occ) == 0) continue;
      const int who = worthiest(sim, (int)i, occ == knight_);
      if (who < 0) continue;
      const std::string was = sim.agents[(size_t)who].name, trade = util::lower(sim.jobs.occ(sim.agents[(size_t)who].occ).name);
      ennoble(sim, who, occ);
      if ((int)sim.agents[(size_t)who].occ == occ)
        tell(sim, (int)i, 0, occ == noble_ ? was + ", a " + trade + " of " + town + ", was raised to the nobility and is now " + styled(sim, sim.agents[(size_t)who]) + "." : was + " of " + town + " was knighted.");
    }
  }
}

double Nobility::seatPrice(const Sim& sim, int seat) const { return sim.player.nobleOf == seat ? 0.0 : 5.0 * sim.world.settlements[(size_t)seat].population; }

bool Nobility::playerTakesSeat(Sim& sim, int seat) {
  if (seat < 0 || seat >= (int)seats.size()) return false;
  Seat& s = seats[(size_t)seat];
  const double price = seatPrice(sim, seat);
  if (s.ruler >= 0 || s.playerRules || sim.player.coin < price) return false;
  for (const Seat& o : seats)
    if (o.playerRules) return false;  // one town is enough for anybody
  sim.player.coin -= price;
  s.coffer += price;
  s.playerRules = true;
  s.freeSince = -1;
  s.last = kNoPerson;
  s.rulesSince = sim.day();
  s.taxPromise = s.almsPromise = s.watchPromise = -1;
  s.feastPromise = false;
  s.loyalty += (55.f - s.loyalty) * 0.5f;
  sim.playerJoinsHouse(seat);
  tell(sim, seat, 2, "A stranger from over the sea rules " + sim.world.settlements[(size_t)seat].name + " now.");
  return true;
}

std::string Nobility::lordName(const Sim& sim, int seat) const {
  if (rulerOf(seat) >= 0) return styled(sim, sim.agents[(size_t)rulerOf(seat)]);
  return seat >= 0 && seat < (int)seats.size() && seats[(size_t)seat].playerRules ? "The stranger who rules " + sim.world.settlements[(size_t)seat].name : std::string("Nobody");
}

// ============================================================ the day

Nobility::Duty Nobility::dutyAt(int hour) {
  if (hour >= 8 && hour < 11) return HoldsCourt;
  if (hour >= 11 && hour < 13) return WalksMarket;
  if (hour >= 13 && hour < 15) return MakesRounds;
  return AtManor;
}

void Nobility::minute(Sim& sim) {
  if (seats.empty()) return;
  const int32_t now = sim.minute();
  checkRulers(sim);
  const Duty duty = dutyAt((now / 60) % 24);
  const int day = now / Sim::kMinutesPerDay, court = sim.jobs.index("government");
  for (size_t i = 0; i < seats.size(); ++i) {
    const Settlement& town = sim.world.settlements[i];
    const int manor = houses[i].manor, hall = court >= 0 ? town.guildHall[(size_t)court] : -1;
    if (governs((int)i) && hall >= 0) {
      const Agent& lord = sim.agents[(size_t)seats[i].ruler];
      if (duty == HoldsCourt && lord.activity == ACT_work && lord.locBuilding == hall) seats[i].courtHeld = true;
    }
    for (Member& m : household_[i]) {
      Agent& a = sim.agents[(size_t)m.agent];
      const Duty d = m.place < 0 || !governs((int)i) ? AtManor : duty;
      if (m.sentTo == (int)d || a.moving || a.inCombat || a.travelPhase != 0 || a.chatUntil > now) continue;
      m.sentTo = d;
      int building = manor >= 0 ? manor : a.homeB;
      Vec2 at;
      bool outdoors = false;
      if (d == HoldsCourt && hall >= 0) building = hall;
      if (d == WalksMarket) {
        outdoors = true;
        at = town.plaza;
      }
      if (d == MakesRounds) {  // a different guild hall every day
        std::vector<int> halls;
        for (int h : town.guildHall)
          if (h >= 0 && h != manor && h != hall) halls.push_back(h);
        if (!halls.empty()) {
          const Building& b = sim.world.buildings[(size_t)halls[(size_t)(hash64((uint64_t)day * 31u + i) % halls.size())]];
          outdoors = true;
          at = {b.doorX + std::cos(b.rot) * 2.f, b.doorY + std::sin(b.rot) * 2.f};
        }
      }
      if (outdoors) {  // the train stands round its lord
        Vec2 best = at;
        for (int k = 0; k < 24; ++k) {
          const float ang = 2.4f * (float)(k + m.place * 3), r = (m.place == 0 ? 0.f : 1.7f) + 0.5f * (float)k;
          const Vec2 p{at.x + std::cos(ang) * r, at.y + std::sin(ang) * r};
          if (sim.world.blocked(p.x, p.y, 0.5f) || sim.world.insideOf(p.x, p.y) >= 0) continue;
          best = p;
          break;
        }
        a.workB = -1;
        a.pitch = best;
      } else {
        a.workB = building;
      }
      if (a.loc == LOC_work) a.loc = LOC_none;  // walk there from here
    }
  }
}

// ============================================================ the night

double Nobility::feastPrice(const Sim& sim, int seat) const { return (double)rules.feastCost * sim.world.settlements[(size_t)seat].population; }

void Nobility::night(Sim& sim) {
  if (seats.empty()) return;
  checkRulers(sim, true);  // some have died this very night
  fillPosts(sim);
  gather(sim);
  const int day = sim.day();
  int crownSeat = -1;
  for (size_t i = 0; i < seats.size(); ++i) {
    seats[i].taxed = seats[i].spent = 0;
    if (sim.world.settlements[i].isCity) crownSeat = (int)i;
  }
  std::vector<double> took;  // by every coffer tonight
  for (const Seat& s : seats) took.push_back(s.coffer);
  // ---- taxes, from everybody but the households themselves
  std::vector<std::vector<int>> poor(seats.size()), watch(seats.size()), rogues(seats.size());
  for (Agent& a : sim.agents) {
    if (!a.alive || a.job == guild_) continue;
    Seat& s = seats[a.settlement];
    const float due = std::max(0.f, a.coin - rules.taxFree) * s.tax;
    a.coin -= due;
    s.taxed += due;
    if (a.coin < 4.f) poor[a.settlement].push_back((int)a.id);
    const JobDef& g = sim.jobs.at(a.job);
    if (g.id == "police") watch[a.settlement].push_back((int)a.id);
    if (g.underworld) rogues[a.settlement].push_back((int)a.id);
  }
  for (size_t i = 0; i < seats.size(); ++i) {
    Seat& s = seats[i];
    Settlement& town = sim.world.settlements[i];
    const double rents = sim.leases.rents((int)i);
    double kept = std::max(rents, s.taxed * rules.houseShare);  // it lives on its rents, and the taxes make up what they fall short of
    town.treasury += s.taxed - (kept - rents);  // wages of the watch, the clerks and the farms
    town.taxRevenue += s.taxed;
    if (crownSeat >= 0 && (int)i != crownSeat) {
      seats[(size_t)crownSeat].coffer += kept * rules.crownShare;
      kept *= 1.0 - rules.crownShare;
    }
    s.coffer += kept;
  }
  for (size_t i = 0; i < seats.size(); ++i) {
    Seat& s = seats[i];
    Settlement& town = sim.world.settlements[i];
    const double before = s.coffer;
    took[i] = before - took[i];
    // ---- the household is kept
    for (const Member& m : household_[i]) {
      const double pay = std::min<double>(rules.upkeep, s.coffer);
      sim.agents[(size_t)m.agent].coin += (float)pay;
      s.coffer -= pay;
    }
    float target = 62.f - 1200.f * (s.tax / rules.taxLevel - 0.03f) + 0.25f * (town.safety - 60.f) + s.glow;
    s.glow *= 0.85f;
    const float food = sim.foodDays((int)i);
    if (food < 15.f) target -= 1.7f * (15.f - food);
    if (sim.player.nobleOf == (int)i) {  // a member of the house lives on it, wherever they sleep
      const double pay = std::min<double>(3.0 * rules.upkeep, s.coffer);
      sim.player.coin += pay;
      s.coffer -= pay;
    }
    for (int letters = 0; letters < kLetters && (governs((int)i) || s.playerRules) && s.coffer >= 10.0; ++letters)
      if (const double seal = sim.contracts.takeSeal(sim, (int)i); seal > 0) s.coffer -= seal;
    if (!governs((int)i) && !s.playerRules) {  // nobody to decide anything
      s.tax = std::max(rules.taxMin, s.tax - rules.taxStep());
      target = std::min(target, 45.f);
    } else {
      // the player decides at the manor; their orders are kept like promises, and nothing is done unasked
      const bool own = s.playerRules;
      const Character c = own ? Character{} : character(sim, (uint32_t)s.ruler);
      const std::string who = lordName(sim, (int)i);
      Rng rng = Rng::fromSeed(hash2(day, (int)i, sim.world.params.seed), 606);
      target += 10.f * (c.mercy - 0.5f);
      // ---- justice: a town whose lord sits in court is a quieter one
      if (!own) target += s.courtHeld ? 3.f : -5.f;
      if (s.courtHeld) {
        town.safety = std::min(100.f, town.safety + 0.8f);
        if (!rogues[i].empty() && rng.chance(0.06f + 0.12f * c.valour)) {
          Agent& r = sim.agents[(size_t)rogues[i][(size_t)(rng.next() % rogues[i].size())]];
          const float fine = std::floor(r.coin * (0.6f - 0.4f * c.mercy));
          if (fine >= 5.f) {
            r.coin -= fine;
            town.treasury += fine;
            town.safety = std::min(100.f, town.safety + 1.f);
            tell(sim, (int)i, 0, util::fmt("%s fined %s %.0f coins in court.", who.c_str(), r.name.c_str(), fine));
          }
        }
      }
      // ---- defence: extra watch when the streets are unsafe
      const double guard = (double)rules.watchCost * town.population;
      if (((!own && town.safety < 45.f + 25.f * c.valour) || day <= s.watchPromise) && s.coffer >= guard && !watch[i].empty()) {
        s.coffer -= guard;
        for (int w : watch[i]) sim.agents[(size_t)w].coin += (float)(guard / (double)watch[i].size());
        town.safety = std::min(100.f, town.safety + 1.8f);
      }
      // ---- alms
      const bool generous = day <= s.almsPromise;
      if (generous || (!own && c.mercy > 0.25f)) {
        double purse = generous ? s.coffer : std::min(s.coffer, took[i] * 0.6 * c.mercy);  // unasked, only a part of the tax
        const size_t first = poor[i].empty() ? 0 : rng.next() % poor[i].size();
        for (size_t k = 0; k < poor[i].size(); ++k) {
          const int p = poor[i][(first + k) % poor[i].size()];
          const float gift = rules.alms * (generous ? 2.f : 1.f);
          if (purse < gift) break;
          s.coffer -= gift, purse -= gift;
          sim.agents[(size_t)p].coin += gift;
        }
      }
      if (generous) target += 5.f;
      // ---- bread: a hungry town is fed from the best stocked one
      if (food < kHungryTown) {  // even for the player: the steward sees to it
        int from = -1;
        for (size_t k = 0; k < seats.size(); ++k)
          if (k != i && sim.foodDays((int)k) > kPlentyTown && (from < 0 || sim.foodDays((int)k) > sim.foodDays(from))) from = (int)k;
        if (from >= 0) {
          Settlement& other = sim.world.settlements[(size_t)from];
          double paid = 0;
          for (int f : sim.econ.foods()) {
            const float price = sim.priceOf(from, f);
            const float q = std::min({(float)town.population * 0.5f, other.marketStock[(size_t)f] * 0.1f, (float)(s.coffer * 0.5) / std::max(0.1f, price)});
            other.marketStock[(size_t)f] -= q;
            town.marketStock[(size_t)f] += q;
            s.coffer -= (double)q * price;
            other.marketCoin += (double)q * price;
            paid += (double)q * price;
          }
          if (paid > 10.0) tell(sim, (int)i, 0, util::fmt("%s bought food for %s from %s.", who.c_str(), town.name.c_str(), other.name.c_str()));
        }
      }
      const double price = feastPrice(sim, (int)i);
      const bool due = day - s.lastFeast >= (int)((float)rules.feastEvery * (1.7f - c.mercy));
      if (s.coffer >= price && (s.feastPromise || (!own && due && s.coffer >= 1.5 * price))) feast(sim, (int)i);
      if (!own && day % 7 == (int)i % 7) decree(sim, (int)i);
    }
    s.courtHeld = false;
    s.loyalty = std::clamp(s.loyalty + (target - s.loyalty) * 0.08f, 0.f, 100.f);
    town.safety = std::clamp(town.safety + std::clamp((s.loyalty - 50.f) * 0.03f, -1.2f, 0.6f), 0.f, 100.f);
    if (s.loyalty < rules.riotBelow && day - s.lastRiot >= kRiotEvery) riot(sim, (int)i);
    s.spent = std::max(0.0, before - s.coffer);
  }
}

// Once a week the lord thinks about the tax.
void Nobility::decree(Sim& sim, int seat) {
  Seat& s = seats[(size_t)seat];
  const Settlement& town = sim.world.settlements[(size_t)seat];
  const Agent& lord = sim.agents[(size_t)s.ruler];
  const Character c = character(sim, lord.id);
  float want = 0.012f + 0.058f * c.greed;
  if (s.coffer < 0.4 * town.population) want += 0.01f;                       // the coffer is low
  if (s.coffer > 6.0 * town.population) want -= 0.01f * (1.f + c.mercy);    // or overflowing
  if (s.loyalty < 40.f) want -= 0.02f * (0.4f + c.mercy);                    // some listen to the grumbling
  const float step = rules.taxStep();
  want *= rules.taxLevel;
  if (sim.day() <= s.taxPromise) want = std::min(want, s.tax);
  want = std::clamp(std::clamp(want, s.tax - 3.f * step, s.tax + 3.f * step), rules.taxMin, rules.taxMax);
  want = std::round(want / step) * step;
  if (std::fabs(want - s.tax) < 0.98f * step) return;
  const bool up = want > s.tax;
  s.tax = want;
  tell(sim, seat, up ? 1 : 0, util::fmt("%s %s the tax in %s to %s in 100.", styled(sim, lord).c_str(), up ? "raised" : "lowered", town.name.c_str(), perHundred(want).c_str()));
}

void Nobility::feast(Sim& sim, int seat) {
  Seat& s = seats[(size_t)seat];
  Settlement& town = sim.world.settlements[(size_t)seat];
  // Bought at the market like anything else, by the head: as much as the lord will pay for, and as the town can spare.
  struct Dish { const char* id; float each, share; };
  constexpr Dish kTable[] = {{"ale", 0.4f, 0.5f}, {"bread", 0.2f, 0.3f}, {"meat", 0.05f, 0.3f}};
  constexpr double kCooks = 0.1;  // of what is on the table, for those who cook it
  const float heads = (float)town.population;
  double asked = 0, spent = 0;
  for (const Dish& d : kTable)
    if (const int r = sim.econ.index(d.id); r >= 0) asked += (double)(d.each * heads) * sim.priceOf(seat, r);
  const float part = (float)std::min(1.0, feastPrice(sim, seat) / std::max(1.0, asked * (1.0 + kCooks)));
  float full = 0, food = 0;  // 0 .. 1, and food units
  for (const Dish& d : kTable) {
    const int r = sim.econ.index(d.id);
    if (r < 0) continue;
    float& stock = town.marketStock[(size_t)r];
    const float q = std::min(part * d.each * heads, d.share * stock);
    stock -= q, town.demandToday[(size_t)r] += part * d.each * heads;
    spent += (double)q * sim.priceOf(seat, r);
    sim.retail_[(size_t)seat * (size_t)sim.econ.count() + (size_t)r] += q;  // the stallkeepers write it down, and the barrels go back (Sim::returnBarrels)
    full += q / std::max(1e-3f, d.each * heads) / (float)std::size(kTable);
    if (sim.econ.def(r).food) food += q * sim.econ.def(r).nutrition;
  }
  town.marketCoin += spent, s.coffer -= spent;
  std::vector<Agent*> cooks;
  const int meals = sim.econ.index("hot_meals");
  for (Agent& a : sim.agents)
    if (a.alive && a.settlement == seat && !a.spell)
      for (auto& out : sim.jobs.occ(a.occ).outputs)
        if (out.res == meals && meals >= 0) cooks.push_back(&a);
  for (Agent* a : cooks) {
    const float pay = (float)(spent * kCooks / (double)cooks.size());
    a->coin += pay, a->earned += pay, s.coffer -= pay;
  }
  const float eaten = heads > 0 ? food / heads : 0.f;  // by each
  sim.dayFoodCons_ += food;
  for (Agent& a : sim.agents)
    if (a.alive && a.settlement == seat) a.belonging = std::min(100.f, a.belonging + 12.f * full), a.hunger = std::max(0.f, a.hunger - sim.econ.hungerPerMeal * eaten / sim.econ.mealFoodUnits);
  ++feastTally.feasts, feastTally.food += food, feastTally.coin += spent, feastTally.full += full;
  s.glow = 12.f * full;
  s.lastFeast = sim.day();
  s.feastPromise = false;
  tell(sim, seat, 0, util::fmt("%s gave a feast for all of %s.", lordName(sim, seat).c_str(), town.name.c_str()));
}

void Nobility::riot(Sim& sim, int seat) {
  Seat& s = seats[(size_t)seat];
  Settlement& town = sim.world.settlements[(size_t)seat];
  s.lastRiot = sim.day();
  town.safety = std::max(0.f, town.safety - 12.f);
  const double loot = s.coffer * 0.15;  // the manor's gate did not hold
  s.coffer -= loot;
  town.marketCoin += loot;
  std::string text = "People rioted in " + town.name;
  if (governs(seat)) {
    const Agent& lord = sim.agents[(size_t)s.ruler];
    const Character c = character(sim, lord.id);
    if (c.valour > 0.5f && c.mercy < 0.45f) {
      town.safety = std::min(100.f, town.safety + 9.f);
      for (Agent& a : sim.agents)
        if (a.alive && a.settlement == seat && a.job != guild_) a.belonging = std::max(0.f, a.belonging - 8.f);
      text += ", and " + styled(sim, lord) + " put it down with the sword.";
    } else {
      s.tax = std::max(rules.taxMin, s.tax - 4.f * rules.taxStep());
      s.loyalty = std::min(100.f, s.loyalty + 12.f);
      text += ", and " + styled(sim, lord) + " gave way and cut the tax to " + perHundred(s.tax) + " in 100.";
    }
  } else {
    text += ".";
  }
  tell(sim, seat, 2, text);
}

// ============================================================ the player before the lord

Nobility::Answer Nobility::plead(Sim& sim, int seat, Plea what) {
  if (!governs(seat)) return Answer::No;
  Seat& s = seats[(size_t)seat];
  const Settlement& town = sim.world.settlements[(size_t)seat];
  const int day = sim.day();
  if (what == Plea::Nobility) {  // the offers of the house, not a favour: no limit on asking
    if (sim.player.nobleOf >= 0 || s.favour < kNobleFavour || freePosts(sim, seat, noble_) == 0) return Answer::No;
    if (sim.player.coin < kNobleGift) return Answer::NoMoney;
    sim.player.coin -= kNobleGift;
    s.coffer += kNobleGift;
    sim.playerJoinsHouse(seat);
    tell(sim, seat, 0, lordName(sim, seat) + " raised a stranger from over the sea to the nobility.");
    return Answer::Yes;
  }
  if (day - s.lastPlea < kPleaEvery) return Answer::NotAgain;
  s.lastPlea = day;
  const Character c = character(sim, (uint32_t)s.ruler);
  float will = 0.5f * s.favour / 100.f + 0.2f * hashFloat(day, seat, sim.world.params.seed + 909u);
  bool money = true;
  switch (what) {
    case Plea::LowerTax: will += 0.25f + 0.4f * c.mercy - 0.35f * c.greed + (s.loyalty < 40.f ? 0.2f : 0.f); break;
    case Plea::Alms: will += 0.1f + 0.6f * c.mercy, money = s.coffer >= town.population * 0.5; break;
    case Plea::Watch: will += 0.1f + 0.4f * c.valour + (town.safety < 60.f ? 0.25f : 0.f), money = s.coffer >= 5.0 * rules.watchCost * town.population; break;
    case Plea::Feast: will += 0.05f + 0.45f * c.mercy, money = s.coffer >= feastPrice(sim, seat); break;
    case Plea::Nobility: break;  // answered above
  }
  if (what == Plea::LowerTax && s.tax <= rules.taxMin + 1e-4f) return Answer::No;
  if (!money) return Answer::NoMoney;
  if (will < 0.4f) return Answer::No;
  switch (what) {
    case Plea::LowerTax:
      s.tax = std::max(rules.taxMin, s.tax - 3.f * rules.taxStep());
      s.taxPromise = day + kPromiseDays;
      break;
    case Plea::Alms: s.almsPromise = day + kPromiseDays; break;
    case Plea::Watch: s.watchPromise = day + kPromiseDays; break;
    case Plea::Feast: s.feastPromise = true; break;
    case Plea::Nobility: break;
  }
  return Answer::Yes;
}

bool Nobility::give(Sim& sim, int seat, float coin) {
  if (!governs(seat) || coin <= 0.f || sim.player.coin < coin) return false;
  Seat& s = seats[(size_t)seat];
  sim.player.coin -= coin;
  s.coffer += coin;
  s.favour = std::min(100.f, s.favour + coin * 0.2f);
  return true;
}
