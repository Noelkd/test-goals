// Where Families meets the villagers: homes, trades, inheritance, and who takes the place of the dead.
#include <algorithm>
#include <cmath>

#include "sim/sim.h"

std::string Sim::householdName(int homeB) const { return families.householdName(homeB); }

bool Sim::suits(const Person& p, int occ) const {
  const Occupation& o = jobs.occ(occ);
  if (o.shop) return false;  // the guild picks its keeper itself (Outfitters::assign)
  if (o.sex >= 0 && (o.sex == 1) != p.woman) return false;
  return !o.celibate || p.celibate || (p.spouse == kNoPerson && p.children.empty());
}

bool Sim::tooOldFor(PersonId id, int occ) const {
  const std::string& g = jobs.at(jobs.occ(occ).guild).id;
  return families.age(id) >= 58.f && (g == "army" || g == "police" || g == "fire" || g == "adventurer" || g == "explorer");
}

void Sim::retire() {
  Rng r = Rng::fromSeed(world.params.seed + (uint64_t)minute_, 6064);
  for (auto& a : agents) {
    if (!a.alive || a.travelPhase != 0 || a.inCombat || a.spell || expeditions.out(a) || gold.out(a) || apprentices.away(a) || !tooOldFor(a.person, a.occ)) continue;
    for (int k = 0; k < 200; ++k) {
      Agent& b = agents[(size_t)(r.next() % agents.size())];
      const JobDef& g = jobs.at(b.job);
      if (!b.alive || b.settlement != a.settlement || b.travelPhase != 0 || b.inCombat || b.spell || expeditions.out(b) || gold.out(b) || apprentices.away(b) || outfitters.hired(b) || g.appointed || g.underworld || jobs.occ(b.occ).begs || tooOldFor(a.person, b.occ)) continue;
      const Person &p = families.person(a.person), &q = families.person(b.person);
      if (families.age(q.id) < 18.f || families.age(q.id) > 35.f || q.celibate || !suits(p, b.occ) || !suits(q, a.occ)) continue;
      const int was = a.occ;
      changeTrade(a, b.occ);
      changeTrade(b, was);
      for (Agent* x : {&a, &b}) x->patrolDuty = jobs.at(x->job).id == "police" ? x->rng.f() < 0.68f : jobs.occ(x->occ).shift == SHIFT_lamps;
      break;
    }
  }
}

// ============================================================ homes

// Couples share a bed; everybody else gets one of their own while there are any.
void Sim::makeBeds(int home) {
  if (home < 0) return;
  int beds = 0;
  for (auto& f : world.buildings[(size_t)home].furniture) beds += f.type == FU_bed;
  beds = std::max(1, beds);
  std::vector<char> used((size_t)beds * 2, 0);
  std::vector<Agent*> singles;
  int next = 0;
  for (PersonId id : families.atHome(home)) {
    const Person& p = families.person(id);
    auto here = [&](const Person& q) { return q.agent >= 0 && !feuds.prisoner(agents[(size_t)q.agent]); };
    if (!here(p)) continue;
    const Person& s = families.person(families.spouseOf(id));
    const bool couple = s.id != kNoPerson && here(s) && s.home == home;
    if (!couple) singles.push_back(&agents[(size_t)p.agent]);
    else if (!p.woman && next < beds) {
      agents[(size_t)p.agent].homeSlot = (uint8_t)next;
      agents[(size_t)s.agent].homeSlot = (uint8_t)(next + beds);
      used[(size_t)next] = used[(size_t)(next + beds)] = 1;
      ++next;
    } else if (next >= beds && !p.woman) {
      singles.push_back(&agents[(size_t)p.agent]);
      singles.push_back(&agents[(size_t)s.agent]);
    }
  }
  int k = 0;
  for (Agent* a : singles) {
    while (k < beds * 2 && used[(size_t)k]) ++k;
    a->homeSlot = (uint8_t)std::min(255, k++);
  }
}

void Sim::setHome(PersonId id, int home) {
  const int was = families.person(id).home;
  if (was == home) return;
  families.moveHome(id, home);
  const int i = families.person(id).agent;
  if (i >= 0 && !feuds.prisoner(agents[(size_t)i])) {  // prisoners see the new home when they are let go
    Agent& a = agents[(size_t)i];
    a.homeB = home;
    if (a.loc == LOC_home || (a.loc == LOC_work && a.workB == was)) {  // they walk to the new house from the old one
      a.loc = LOC_none;
      a.activity = ACT_idle;
      a.busyUntil = 0;
      a.room = -1;
      a.lying = false;
    }
    if (a.workB == was) setWorkplace(a);
  }
  makeBeds(was);
  makeBeds(home);
}

int Sim::roomiestHome(int town) const {
  int best = roomiestHome(town, -1), room = best >= 0 ? roomIn(best) : -1000;
  for (auto& v : world.villages)
    if (const int h = v.town == town ? roomiestHome(town, v.id) : -1; h >= 0 && roomIn(h) > room) best = h, room = roomIn(h);
  return best;
}

int Sim::roomIn(int home) const {
  int in = 0;
  for (PersonId id : families.atHome(home)) in += families.grown(id);
  return std::max(1, world.buildings[(size_t)home].capacity) - in;
}

int Sim::roomiestHome(int town, int village) const {
  int best = -1, bestRoom = -1000;
  for (auto& b : world.buildings) {
    if (b.kind != BK_home || b.settlement != town || b.village != village) continue;
    int in = 0;
    bool noble = false;
    for (PersonId id : families.atHome(b.id)) in += families.grown(id), noble |= families.person(id).house >= 0;
    if (!noble && std::max(1, b.capacity) - in > bestRoom) bestRoom = std::max(1, b.capacity) - in, best = b.id;
  }
  return best;
}

// Who works in one place and lives in another moves when there is room for them, a few households a night: farm hands to
// the village of their farm, everybody else into the town.
void Sim::moveNearWork(int32_t day) {
  if (world.villages.empty()) return;
  constexpr int kNoMatter = -2;  // their work is in the house, or nowhere in particular
  auto wants = [&](const Agent& a) {
    if (const int v = villageOf(a); v >= 0 && (elders.isElder(a.person) || apprentices.wantedAt(a.occ))) return v;  // their neighbours need them
    if (a.workB == a.homeB || a.workAt == AT_home) return kNoMatter;
    if (a.hallDay && onFarm(a.occ)) return kNoMatter;  // back in the fields tomorrow
    return a.workB >= 0 ? world.buildings[(size_t)a.workB].village : -1;
  };
  std::vector<int> left(world.settlements.size());
  for (auto& s : world.settlements) left[(size_t)s.id] = 1 + s.population / 300;
  const size_t n = agents.size(), first = (size_t)(hash64((uint64_t)day * 7927u + 3u) % n);
  for (size_t i = 0; i < n; ++i) {
    const Agent& a = agents[(first + i) % n];
    if (!a.alive || a.fetching || left[a.settlement] <= 0 || a.homeB < 0 || jobs.at(a.job).closed || a.inCombat || a.spell || a.travelPhase != 0 || feuds.prisoner(a)) continue;
    const Person& p = families.person(a.person);
    if (p.house >= 0 || p.home != a.homeB || world.buildings[(size_t)p.home].kind != BK_home) continue;
    const int to = wants(a);
    if (to == kNoMatter || to == villageOf(a)) continue;
    const PersonId spouse = families.spouseOf(p.id);
    if (const int s = spouse ? families.person(spouse).agent : -1; s >= 0)
      if (const int w = wants(agents[(size_t)s]); agents[(size_t)s].fetching || (w != to && w != kNoMatter)) continue;  // one of them has to walk
    const int home = roomiestHome(a.settlement, to);
    if (home < 0 || roomIn(home) < (spouse ? 2 : 1)) continue;
    setHome(p.id, home);
    if (spouse) setHome(spouse, home);
    --left[a.settlement];
  }
}

// Newly-weds live with his or her family if there is room, else in the emptiest house of the village or the town.
void Sim::settleCouple(PersonId stays, PersonId comes) {
  const Person &a = families.person(stays), &b = families.person(comes);
  auto room = [&](int home) {
    if (home < 0 || world.buildings[(size_t)home].kind == BK_guildhall) return false;  // married servants do not live in the manor
    int in = 0;
    for (PersonId id : families.atHome(home)) in += id != stays && id != comes && families.grown(id);
    return in + 2 <= std::max(1, world.buildings[(size_t)home].capacity);
  };
  int home = a.home;
  if (a.house < 0 && b.house < 0 && !room(home)) {
    home = room(b.home) ? b.home : roomiestHome(a.town, a.home >= 0 ? world.buildings[(size_t)a.home].village : -1);
    if (home < 0) home = a.home;
  }
  setHome(stays, home);
  setHome(comes, home);
  for (const Person* p : {&a, &b})
    if (p->agent >= 0) agents[(size_t)p->agent].name = p->name();  // a wife takes her husband's surname
}

bool Sim::wed(PersonId a, PersonId b) {
  const int32_t day = minute_ / kMinutesPerDay;
  for (PersonId id : {a, b})  // out as a beast, fighting, or a prisoner
    if (const int i = families.person(id).agent; i >= 0 && (feuds.prisoner(agents[(size_t)i]) || agents[(size_t)i].spell == Agent::Away || agents[(size_t)i].inCombat)) return false;
  if (!families.wed(a, b, day)) return false;
  const int town = families.person(a).town;
  if (families.person(b).town != town) {
    const int i = families.person(b).agent;
    if (i >= 0) {
      sellUp(agents[(size_t)i]);
      heirlooms.pack(*this, agents[(size_t)i]);
      families.person(b).purse += agents[(size_t)i].coin;
      vacate(i, day);
    }
    families.moveTown(b, town);
    families.moveHome(b, families.person(a).home);
    movers_.push_back(b);
  } else {
    settleCouple(a, b);
  }
  return true;
}

// ============================================================ the player's own family

// First guesses, meant to be tuned by playing.
constexpr double kWeddingFeast = 40;    // coins
constexpr float kHouseConsent = 50.f;   // what a noble house must think of the player (Seat::favour)
constexpr int kCourtshipFavours = 2;    // done for them, as for a friend
constexpr float kAgeGap = 16.f;

bool Sim::playerMayCourt(const Agent& a) const {
  return a.alive && a.spell == Agent::Free && !feuds.prisoner(a) && families.age(a.person) >= 18.f && families.canWed(player.person, a.person);
}

Sim::Courted Sim::playerPropose(uint32_t agent) {
  if (agent >= agents.size() || !playerMayCourt(agents[agent])) return Courted::No;
  Agent& a = agents[agent];
  const PersonId id = a.person;
  const int seat = a.settlement, house = families.person(id).house;
  const auto known = player.known.find(agent);
  if (known == player.known.end() || known->second.favours < kCourtshipFavours) return Courted::TooSoon;
  if (std::fabs(families.age(player.person) - families.age(id)) > kAgeGap) return Courted::TooOld;
  // a lady of a noble house needs its consent; she who rules gives it herself
  if (house >= 0 && nobility.seats[(size_t)seat].favour < kHouseConsent) return Courted::TooHigh;
  const int own = player.nobleOf;  // the player's own house, if they have one: then she comes to it
  if (own >= 0 && own != seat && nobility.seats[(size_t)seat].person == id) return Courted::TooHigh;  // she will not leave her seat
  if (player.coin < kWeddingFeast) return Courted::NoMoney;
  if (!families.wed(player.person, id, minute_ / kMinutesPerDay)) return Courted::No;
  player.coin -= kWeddingFeast;
  world.settlements[(size_t)seat].marketCoin += kWeddingFeast;
  a.belonging = std::min(100.f, a.belonging + 25.f);
  if (own >= 0) {
    joinHouse(id, own, true);
    return Courted::Yes;
  }
  Person& me = families.person(player.person);
  me.town = seat;
  me.house = house;
  if (house >= 0) player.nobleOf = seat;
  if (house >= 0) me.surname = families.person(id).surname = nobility.houses[(size_t)house].name;  // the name of the house goes on
  a.name = families.person(id).name();
  return Courted::Yes;
}

// ============================================================ the beginning

// The agents have a trade, a town and a home with a number of places, but are nobody yet. The families the island's
// history has produced move into those homes together, and take up the trades.
void Sim::foundFamilies() {
  std::vector<int> grown;
  for (auto& s : world.settlements) grown.push_back((int)std::count_if(agents.begin(), agents.end(), [&](const Agent& a) { return a.settlement == s.id; }));
  families.found(world.params.seed, grown);
  movers_.clear();
  Rng rng = Rng::fromSeed(world.params.seed, 6061);
  auto shuffle = [&](auto& v) {
    for (size_t i = v.size(); i > 1; --i) std::swap(v[i - 1], v[(size_t)(rng.next() % i)]);
  };
  size_t first = 0;
  for (auto& s : world.settlements) {
    size_t last = first;
    while (last < agents.size() && agents[last].settlement == s.id) ++last;
    const size_t n = last - first;
    if (n == 0) continue;
    // as many grown people as there are places
    std::vector<PersonId> people;
    for (PersonId id : families.living(s.id))
      if (families.grown(id)) people.push_back(id);
    while (people.size() < n) people.push_back(families.arrive(s.id, rng.chance(0.5f), rng.range(18.f, 40.f), 0));
    std::sort(people.begin(), people.end(), [&](PersonId a, PersonId b) { return families.person(a).born < families.person(b).born || (families.person(a).born == families.person(b).born && a < b); });
    std::vector<char> waits(families.count() + 1, 0);  // the youngest have to wait until somebody makes room; too many, and some leave
    for (size_t i = people.size(), over = people.size() - n; i-- > 0 && over > 0;)
      if (!families.spouseOf(people[i])) {
        --over;
        if (over < n / 100) waits[people[i]] = 1;
        else families.depart(people[i], 0), people.erase(people.begin() + (long)i);
      }

    // the noble house lives in the manor, whatever its size
    std::vector<int> nobleSlots;
    for (size_t i = first; i < last; ++i)
      if (jobs.occ(agents[i].occ).id == "lord" || jobs.occ(agents[i].occ).id == "noble") nobleSlots.push_back((int)i);
    const int manor = (size_t)s.id < nobility.houses.size() ? nobility.houses[(size_t)s.id].manor : -1;
    std::vector<PersonId> resident;
    for (PersonId id : people)
      if (!waits[id]) resident.push_back(id);
    const std::vector<PersonId> nobles = chooseHouse(s, resident, (int)nobleSlots.size());

    // households: a couple or a widowed parent with the grown children still unmarried, and old parents left alone
    std::vector<std::vector<PersonId>> units;
    std::vector<int> unitOf(families.count() + 1, -1);
    auto join = [&](PersonId id, int u) {
      if (unitOf[id] >= 0 || !families.person(id).alive() || families.person(id).town != s.id || !families.grown(id)) return;
      unitOf[id] = u;
      units[(size_t)u].push_back(id);
    };
    auto unit = [&](PersonId head) {
      units.emplace_back();
      const int u = (int)units.size() - 1;
      join(head, u);
      const PersonId spouse = families.spouseOf(head);
      join(spouse, u);
      for (PersonId parent : {head, spouse})
        for (PersonId c : families.childrenOf(parent))
          if (!families.spouseOf(c) && families.childrenOf(c).empty() && units[(size_t)u].size() < 5) join(c, u);
    };
    if (manor >= 0)
      for (PersonId id : nobles) unitOf[id] = 0, families.moveHome(id, manor);
    if (manor >= 0) units.emplace_back();  // unit 0 stays empty: they are housed
    for (PersonId id : people)
      if (unitOf[id] < 0 && families.spouseOf(id)) unit(id);
    for (PersonId id : people) {
      if (unitOf[id] >= 0) continue;
      int with = -1;
      bool young = false;
      for (PersonId c : families.childrenOf(id)) {
        young |= unitOf[c] < 0;
        if (unitOf[c] >= 0 && families.person(c).house < 0 && units[(size_t)unitOf[c]].size() < 5 && with < 0) with = unitOf[c];
      }
      if (with >= 0 && !young) join(id, with);
      else if (!families.childrenOf(id).empty()) unit(id);
    }
    for (PersonId id : people)
      if (unitOf[id] < 0) unit(id);

    // into the houses, large families first
    std::vector<int> homes, places(world.buildings.size(), 0);
    for (size_t i = first; i < last; ++i)
      if (places[(size_t)agents[i].homeB]++ == 0) homes.push_back(agents[i].homeB);
    shuffle(homes);
    auto size = [&](const std::vector<PersonId>& u) { return (int)std::count_if(u.begin(), u.end(), [&](PersonId id) { return !waits[id]; }); };
    std::stable_sort(units.begin(), units.end(), [&](const auto& a, const auto& b) { return size(a) > size(b); });
    for (auto& u : units) {
      const int need = size(u);
      int best = -1;
      for (int h : homes) {  // the tightest fit; if there is none, the most room
        const int room = places[(size_t)h], old = best >= 0 ? places[(size_t)best] : 0;
        if (best < 0 || (room >= need ? old < need || room < old : old < need && room > old)) best = h;
        if (places[(size_t)best] == need) break;
      }
      places[(size_t)best] -= need;
      for (PersonId id : u) families.moveHome(id, best);
    }
    families.houseOrphans(s.id);

    // The people of the villages take the places on the farms, and those of the town the others.
    auto side = [&](int home) { return (size_t)(home >= 0 && world.buildings[(size_t)home].village >= 0); };
    std::vector<size_t> sideOf(n);
    for (size_t i = first; i < last; ++i) sideOf[i - first] = side(agents[i].homeB);

    // trades: first those only men or women do, then many follow a parent, the rest take what is left
    std::vector<int> slots;
    for (size_t i = first; i < last; ++i) slots.push_back((int)i);
    shuffle(slots);
    std::vector<PersonId> open;
    for (PersonId id : people)
      if (!waits[id]) open.push_back(id);
    std::vector<std::vector<int>> byOcc((size_t)jobs.occCount());
    auto employ = [&](int slot, PersonId id) {
      Agent& a = agents[(size_t)slot];
      Person& p = families.person(id);
      a.person = id;
      p.agent = slot;
      p.trade = a.occ;
      p.celibate = jobs.occ(a.occ).celibate;
    };
    std::vector<int> rest;
    for (size_t k = 0; k < nobleSlots.size(); ++k) {  // the lord comes first in both lists
      const int i = nobleSlots[k];
      if (k < nobles.size()) {
        employ(i, nobles[k]);
        open.erase(std::find(open.begin(), open.end(), nobles[k]));
        continue;
      }
      Rng r = Rng::fromSeed(world.params.seed + (uint64_t)i, 6065);  // the family is smaller than that
      const int o = commonTrade(Person{}, s.id, r);
      if (o < 0) continue;
      Agent& a = agents[(size_t)i];
      s.occCounts[a.occ]--, s.occCounts[(size_t)o]++;
      s.jobCounts[a.job]--, s.jobCounts[(size_t)jobs.occ(o).guild]++;
      a.occ = (uint16_t)o, a.job = (uint16_t)jobs.occ(o).guild, a.rank = 0;
      a.program = a.job, minds.begin(a.id, programs_[a.job]->beliefs, programs_[a.job]->goals);
    }
    for (int i : slots) {
      if (agents[(size_t)i].person != kNoPerson) continue;
      const Occupation& o = jobs.occ(agents[(size_t)i].occ);
      if (jobs.at(o.guild).closed) {  // servants and knights of the house live in: somebody without a family
        auto alone = [&](PersonId id) { return !families.spouseOf(id) && families.childrenOf(id).empty() && families.age(id) >= 17.f && families.age(id) < 45.f; };
        auto k = std::find_if(open.begin() + (long)(rng.next() % open.size()), open.end(), [&](PersonId id) { return alone(id) && !side(families.person(id).home); });
        if (k == open.end()) k = std::find_if(open.begin(), open.end(), alone);
        if (k == open.end()) k = open.begin();
        employ(i, *k);
        if (manor >= 0 && alone(*k)) families.moveHome(*k, manor);
        open.erase(k);
        continue;
      }
      if (o.sex < 0 && !o.celibate) {
        rest.push_back(i);
        continue;
      }
      size_t k = rng.next() % open.size(), t = 0;
      auto fits = [&](PersonId id) { return suits(families.person(id), agents[(size_t)i].occ); };
      for (; t < open.size() && !(fits(open[k]) && side(families.person(open[k]).home) == sideOf[(size_t)i - first]); ++t) k = (k + 1) % open.size();
      for (t = t < open.size() ? open.size() : 0; t < open.size() && !fits(open[k]); ++t) k = (k + 1) % open.size();
      employ(i, open[k]);
      open.erase(open.begin() + (long)k);
    }
    std::vector<int> all[2];
    for (int i : rest) byOcc[agents[(size_t)i].occ].push_back(i), all[sideOf[(size_t)i - first]].push_back(i);
    size_t cursors[2] = {0, 0};
    auto skip = [&](size_t s) {
      while (cursors[s] < all[s].size() && agents[(size_t)all[s][cursors[s]]].person != kNoPerson) ++cursors[s];
      return cursors[s] < all[s].size();
    };
    for (PersonId id : open) {  // oldest first, so that parents come before their children
      const Person& p = families.person(id);
      int slot = -1;
      for (PersonId parent : {p.father, p.mother}) {
        const int t = families.person(parent).trade;
        if (t >= 0 && tooOldFor(id, t)) continue;
        if (slot >= 0 || t < 0 || !rng.chance(0.6f)) continue;
        auto& v = byOcc[(size_t)t];
        while (!v.empty() && agents[(size_t)v.back()].person != kNoPerson) v.pop_back();
        if (!v.empty() && sideOf[(size_t)v.back() - first] == side(p.home)) slot = v.back();
      }
      const size_t from = skip(side(p.home)) ? side(p.home) : 1 - side(p.home);
      skip(from);
      const std::vector<int>& rest = all[from];
      const size_t cursor = cursors[from];
      if (slot < 0) {
        slot = rest[cursor];
        for (size_t k = cursor; k < std::min(rest.size(), cursor + 12) && families.age(id) < 28.f && agents[(size_t)slot].rank >= 2; ++k)  // masters are not boys
          if (agents[(size_t)rest[k]].person == kNoPerson) slot = rest[k];
        for (size_t k = cursor; k < std::min(rest.size(), cursor + 60) && tooOldFor(id, agents[(size_t)slot].occ); ++k)
          if (agents[(size_t)rest[k]].person == kNoPerson) slot = rest[k];
      }
      employ(slot, id);
    }

    for (size_t i = first; i < last; ++i)  // everybody gives up their place of work, and finds one near their home
      if (int& post = agents[i].postB; post >= 0) --posts_[(size_t)post], post = -1;
    for (size_t i = first; i < last; ++i) {
      Agent& a = agents[i];
      const Person& p = families.person(a.person);
      a.name = p.name();
      a.homeB = p.home;
      setWorkplace(a);
    }
    for (int h : homes) makeBeds(h);
    makeBeds(manor);
    for (size_t i = first; i < last; ++i) {
      Agent& a = agents[i];
      const Building& hb = world.buildings[(size_t)a.homeB];
      a.x = hb.doorX + a.rng.range(-3.f, 3.f);
      a.y = hb.doorY + a.rng.range(-3.f, 3.f);
      a.loc = LOC_home;
      a.locBuilding = a.homeB;
      a.yaw = a.rng.range(0.f, 6.283f);
      placeIndoors(a);
    }
    first = last;
  }
}

// ============================================================ the noble houses

// The living members of one family of the town, the head first, to fill so many places: the family that comes closest to
// that number. The whole line takes the name of the house; those there is no place for stay among the common people.
std::vector<PersonId> Sim::chooseHouse(const Settlement& s, const std::vector<PersonId>& people, int places) {
  std::vector<PersonId> out;
  if (places <= 0 || (size_t)s.id >= nobility.houses.size()) return out;
  std::vector<char> here(families.count() + 1, 0), seen(families.count() + 1, 0);
  for (PersonId id : people) here[id] = 1;
  // a line runs from father to child; daughters belong to it until they marry
  auto lineFrom = [&](PersonId root) {
    std::vector<PersonId> line{root};
    for (size_t i = 0; i < line.size(); ++i)
      if (!families.person(line[i]).woman)
        for (PersonId c : families.person(line[i]).children) line.push_back(c);
    return line;
  };
  auto member = [&](PersonId id) { return here[id] && (!families.person(id).woman || !families.spouseOf(id)); };
  auto marriageable = [&](PersonId id) {
    const Person& p = families.person(id);
    return p.woman && !p.spouse && p.children.empty() && families.age(id) >= 17.f && families.age(id) < 28.f;
  };
  int bestScore = 1 << 30;
  std::vector<PersonId> best;
  for (PersonId id : people) {
    PersonId root = id;
    while (families.person(root).father) root = families.person(root).father;
    if (seen[root]) continue;
    seen[root] = 1;
    std::vector<PersonId> line = lineFrom(root);
    int n = 0;
    for (PersonId m : line)
      if (member(m)) n += 1 + (here[families.spouseOf(m)] != 0);
    const bool daughter = std::any_of(line.begin(), line.end(), [&](PersonId m) { return member(m) && marriageable(m); });
    const int score = (n >= places ? n - places : 1000 + places - n) + (daughter ? 0 : 6);  // a house with a daughter to give away makes more of a story
    if (n > 0 && score < bestScore) bestScore = score, best = std::move(line);
  }
  if (best.empty()) return out;
  const std::string& name = nobility.houses[(size_t)s.id].name;
  for (PersonId m : best) {
    Person& p = families.person(m);
    if (p.surname == p.maiden) p.surname = name;
    p.maiden = name;
    if (!p.woman && p.spouse) families.person(p.spouse).surname = name;
    if (!p.woman)
      for (PersonId c : p.children) families.person(families.person(c).mother).surname = name;  // earlier wives
  }
  auto take = [&](PersonId id) {
    if (!member(id) || std::find(out.begin(), out.end(), id) != out.end()) return;
    const PersonId spouse = families.spouseOf(id);
    if ((spouse && !here[spouse]) || (int)out.size() + (spouse ? 2 : 1) > places) return;
    for (PersonId m : {id, spouse}) {
      if (!m) continue;
      out.push_back(m);
      families.person(m).house = s.id;
    }
    for (PersonId c : families.childrenOf(id))
      if (!families.grown(c)) families.person(c).house = s.id;
  };
  for (int pass = 0; pass < 2 && out.empty(); ++pass)  // the head is of the eldest line, and married if possible
    for (PersonId m : best)
      if (out.empty() && (pass == 1 || (families.spouseOf(m) && !families.childrenOf(m).empty()))) take(m);
  if (out.empty()) return out;
  for (PersonId m : best)
    if (marriageable(m) && std::none_of(out.begin(), out.end(), marriageable)) take(m);
  for (PersonId c : families.childrenOf(out[0])) take(c);
  for (PersonId b : families.siblingsOf(out[0])) take(b);
  for (PersonId m : best) take(m);
  return out;
}

void Sim::joinHouse(PersonId id, int seat, bool children) {
  const int house = nobility.seats[(size_t)seat].house, manor = nobility.houses[(size_t)house].manor;
  std::vector<PersonId> all{id};
  if (children) {
    if (const PersonId s = families.spouseOf(id)) all.push_back(s);
    for (PersonId c : families.childrenOf(id))
      if (!families.grown(c)) families.person(c).house = house, families.person(c).surname = nobility.houses[(size_t)house].name;
  }
  const int32_t day = minute_ / kMinutesPerDay;
  for (PersonId m : all) {
    Person& p = families.person(m);
    p.house = house;
    if (children) p.surname = nobility.houses[(size_t)house].name;  // an heir takes the name with the seat
    if (m == player.person) {  // lives where they like
      p.town = seat;
      player.nobleOf = seat;
      continue;
    }
    if (p.agent >= 0) agents[(size_t)p.agent].name = p.name();
    if (p.town != seat) {
      if (p.agent >= 0) {
        sellUp(agents[(size_t)p.agent]);
        heirlooms.pack(*this, agents[(size_t)p.agent]);
        p.purse += agents[(size_t)p.agent].coin;
        vacate(p.agent, day);
      }
      families.moveTown(m, seat);
      families.moveHome(m, manor >= 0 ? manor : roomiestHome(seat));
    } else if (manor >= 0) {
      setHome(m, manor);
    }
    if (p.agent >= 0) {
      Agent& a = agents[(size_t)p.agent];
      changeTrade(a, nobleOcc());
      a.rank = 1;
      a.patrolDuty = false;
    } else {
      movers_.push_back(m);  // the next free place is theirs
    }
  }
}

void Sim::playerJoinsHouse(int seat) {
  if (const PersonId wife = families.spouseOf(player.person)) return joinHouse(wife, seat, true);  // the player with her
  joinHouse(player.person, seat, true);
}
void Sim::leaveHouse(PersonId id) {
  Person& p = families.person(id);
  p.house = -1;
  for (PersonId c : families.childrenOf(id))
    if (!families.grown(c)) families.person(c).house = -1;
  setHome(id, roomiestHome(p.town));
  if (p.agent < 0) return;
  Rng r = Rng::fromSeed(p.id, 6066);
  if (const int o = commonTrade(p, p.town, r); o >= 0) changeTrade(agents[(size_t)p.agent], o);
}

int Sim::commonTrade(const Person& p, int town, Rng& r) const {
  const Settlement& s = world.settlements[(size_t)town];
  for (int k = 0; k < 400; ++k) {
    const int o = (int)(r.next() % (uint64_t)jobs.occCount());
    const JobDef& g = jobs.at(jobs.occ(o).guild);
    if (s.occCounts[(size_t)o] > 0 && !g.appointed && !g.underworld && !jobs.occ(o).celibate && heirlooms.toolToHand(*this, town, o) && (p.id == kNoPerson ? jobs.occ(o).sex < 0 : suits(p, o))) return o;
  }
  return -1;
}

// The houses marry among each other when they can, and whoever does not rule or inherit moves to the other's manor.
// Heirs who find nobody take the best match in their town; younger children who marry a commoner become one.
void Sim::nobleNight(DayStats& d) {
  const size_t S = nobility.seats.size();
  if (S == 0) return;
  const int32_t day = minute_ / kMinutesPerDay;
  Rng r = Rng::fromSeed(world.params.seed + (uint64_t)day * 131u, 6067);
  std::vector<PersonId> heirs(S, kNoPerson), singles;
  std::vector<int> size(S, 0);
  auto bound = [&](PersonId id) {  // to their seat
    for (size_t s = 0; s < S; ++s)
      if (id == nobility.seats[s].person || id == heirs[s]) return true;
    return false;
  };
  for (size_t s = 0; s < S; ++s) {
    heirs[s] = nobility.heir(*this, (int)s);
    for (PersonId id : families.living((int)s)) {
      const Person& p = families.person(id);
      if (p.house < 0 || !families.grown(id)) continue;
      ++size[s];
      const float a = families.age(id);
      if (!p.celibate && !families.spouseOf(id) && a >= (p.woman ? families.rules.marryWomen : families.rules.marryMen) && a < (p.woman ? 48.f : 60.f) &&
          (p.agent < 0 || (agents[(size_t)p.agent].alive && !feuds.prisoner(agents[(size_t)p.agent]) && !agents[(size_t)p.agent].inCombat && agents[(size_t)p.agent].spell != Agent::Away)))
        singles.push_back(id);
    }
  }
  auto gap = [&](PersonId a, PersonId b) {
    const Person &p = families.person(a), &q = families.person(b);
    return std::fabs((p.woman ? p.born - q.born : q.born - p.born) - 3.f);
  };
  for (PersonId id : singles) {
    const Person& p = families.person(id);
    if (p.house < 0 || families.spouseOf(id) || !r.chance(std::min(1.f, (p.woman && !bound(id) && families.age(id) < 30.f ? 0.4f : 1.5f) * families.rules.wedding / families.rules.daysPerYear))) continue;  // daughters are in no hurry
    const int seat = p.town;
    PersonId best = kNoPerson;
    float bestGap = 14.f;
    for (PersonId o : singles)
      if (families.person(o).town != seat && families.person(o).house != p.house && families.person(o).house >= 0 && !(bound(id) && bound(o)) && gap(id, o) < bestGap && families.canWed(id, o) && !grudges.refuses(o, id, Grudges::Marriage))
        best = o, bestGap = gap(id, o);
    PersonId host = id, guest = best;
    if (best) {
      if (bound(best) || (!bound(id) && p.woman)) std::swap(host, guest);
      ++size[(size_t)families.person(host).town], --size[(size_t)families.person(guest).town];
      families.person(guest).house = families.person(host).house;
      for (PersonId c : families.childrenOf(guest))
        if (!families.grown(c)) families.person(c).house = families.person(host).house;
      if (!wed(host, guest)) continue;
    } else {
      float most = -1;
      const auto& town = families.living(seat);
      for (int k = 0; k < 40; ++k) {
        const PersonId o = town[(size_t)(r.next() % town.size())];
        const Person& q = families.person(o);
        const float has = q.agent >= 0 ? agents[(size_t)q.agent].coin + q.purse : q.purse;
        if (q.house >= 0 || q.agent < 0 || !agents[(size_t)q.agent].alive || agents[(size_t)q.agent].inCombat || agents[(size_t)q.agent].spell == Agent::Away || agents[(size_t)q.agent].travelPhase != 0 || families.age(o) < 17.f || gap(id, o) > 12.f || has <= most || !families.canWed(id, o) || grudges.refuses(o, id, Grudges::Marriage)) continue;
        most = has, best = o;
      }
      if (!best) continue;
      if (bound(id)) joinHouse(best, seat, false), ++size[(size_t)seat];
      else leaveHouse(id), --size[(size_t)seat];
      if (!wed(id, best)) continue;
    }
    ++d.weddings;
    // a lady who rules keeps the name of her house, and gives it to her husband and children
    Person &a = families.person(host), &b = families.person(best == host ? id : best);
    if (a.house >= 0)
      for (Person* q : {&a, &b}) {
        q->surname = nobility.houses[(size_t)a.house].name;
        if (q->agent >= 0) agents[(size_t)q->agent].name = q->name();
      }
  }
  // younger children nobody has a place for go and learn a trade
  for (size_t s = 0; s < S; ++s) {
    const std::vector<PersonId> town = families.living((int)s);
    for (PersonId id : town) {
      const Person& p = families.person(id);
      if (p.house >= 0 && p.agent < 0 && !families.spouseOf(id) && families.age(id) > families.rules.grown + 3.f && size[s] > noblePlaces((int)s) && !bound(id)) leaveHouse(id), --size[s];
    }
  }
}

int Sim::noblePlaces(int town) const {
  int n = 0;
  for (const char* id : {"lord", "noble"})
    if (const int o = jobs.occIndex(id); o >= 0) n += world.settlements[(size_t)town].isCity ? jobs.occ(o).perCity : jobs.occ(o).perTown;
  return n;
}

// ============================================================ every night

void Sim::vacate(int agent, int32_t day) {
  Agent& a = agents[(size_t)agent];
  if (a.alive) aliveCount_.fetch_sub(1);
  a.alive = false;
  a.moving = a.lying = false;
  a.spell = Agent::Free;
  a.room = -1;
  a.chatUntil = 0;
  a.coin = a.larder = 0, a.bought = -1;
  a.vacantSince = day;
  feuds.release(*this, agent);  // whoever dies a prisoner is missed at home, not where they were held
  if (Person& p = families.person(a.person); p.agent == agent) p.agent = -1;
}

// The widow or widower has a third, the children share the rest. Without children it goes to the next of kin, and
// without kin to the town.
void Sim::bequeath(PersonId id, float coin, float larder) {
  auto give = [&](PersonId to, float c, float l) {
    if (to == player.person) {
      player.coin += c;
      player.meals += (int)l;
      return;
    }
    Person& p = families.person(to);
    if (p.agent >= 0) agents[(size_t)p.agent].coin += c, agents[(size_t)p.agent].larder += l;
    else p.purse += c;
  };
  const Person& p = families.person(id);
  const PersonId spouse = families.spouseOf(id);
  std::vector<PersonId> heirs;
  for (PersonId c : p.children) {
    if (families.person(c).alive()) heirs.push_back(c);
    else if (const auto grand = families.childrenOf(c); !grand.empty()) heirs.push_back(grand[0]);  // in their parent's place
  }
  if (heirs.empty() && !spouse)
    if (const PersonId h = families.heirOf(id)) heirs.push_back(h);
  if (heirs.empty() && !spouse) {
    world.settlements[(size_t)p.town].treasury += coin;
    return;
  }
  const float dower = !spouse ? 0.f : (heirs.empty() ? coin : coin / 3.f);
  if (spouse) give(spouse, dower, larder);
  for (size_t i = 0; i < heirs.size(); ++i) give(heirs[i], (coin - dower) / (float)heirs.size(), !spouse && i == 0 ? larder : 0.f);
}

void Sim::familyNight(DayStats& d) {
  const int32_t day = minute_ / kMinutesPerDay;
  families.newDay(day);
  for (auto& a : agents)  // those who died during the day
    if (!a.alive && a.vacantSince < 0) families.die(a.person, a.fate, day);
  families.pass(1.f / families.rules.daysPerYear, day, [&](const Person& p) { return p.agent >= 0 && (agents[(size_t)p.agent].inCombat || agents[(size_t)p.agent].spell == Agent::Away); });

  const std::vector<FamilyNews> news = families.news();  // weddings may add to it
  for (size_t i = 0; i < agents.size(); ++i) {
    Agent& a = agents[i];
    if (a.vacantSince >= 0 || families.person(a.person).alive()) continue;
    if (a.alive) ++dayDeaths_, ++world.settlements[a.settlement].deaths;
    a.fate = families.person(a.person).cause;
    hoards.bury(*this, a);
    sellUp(a);
    heirlooms.leave(*this, a);
    const float coin = debts.settleEstate(*this, a.person, a.coin + (float)planning.closeSavings(a.person)), larder = a.larder;
    vacate((int)i, day);
    bequeath(a.person, coin, larder);
  }
  for (auto& n : news) {
    if (n.kind == FamilyNews::Birth) ++d.births, ++world.settlements[(size_t)n.town].births;
    if (n.kind == FamilyNews::Death) heirlooms.leave(*this, n.who);  // who had no place of their own yet
    if (n.kind == FamilyNews::Death && families.person(n.who).purse > 0) {
      const float purse = families.person(n.who).purse;
      families.person(n.who).purse = 0;
      bequeath(n.who, purse, 0);
    }
    if (n.kind == FamilyNews::Wedding) {
      ++d.weddings;
      if (families.person(n.who).alive() && families.person(n.other).alive()) settleCouple(n.who, n.other);
    }
  }
  nobleNight(d);
  fillPlaces(day);
  moveNearWork(day);
  retire();
  for (auto& n : families.news()) d.arrivals += n.kind == FamilyNews::Arrival, d.departures += n.kind == FamilyNews::Departure;
  for (auto& s : world.settlements)
    for (PersonId id : families.living(s.id)) d.children += !families.grown(id);
  feedChildren();
}

// The day's meals of the children, from the fullest larder of their home. Nobody grown goes without a meal for it: the
// larder is filled at the market again the next day, and a bare one means a thin supper.
void Sim::feedChildren() {
  for (auto& s : world.settlements)
    for (PersonId id : families.living(s.id)) {
      const Person& p = families.person(id);
      if (families.grown(id) || p.agent >= 0 || p.home < 0) continue;
      Agent* from = nullptr;
      for (PersonId o : families.atHome(p.home))
        if (const int i = families.person(o).agent; i >= 0 && agents[(size_t)i].alive && agents[(size_t)i].homeB == p.home && (!from || agents[(size_t)i].larder > from->larder)) from = &agents[(size_t)i];
      if (!from) continue;
      const float eats = std::min(families.rules.childFood * (0.5f + families.age(id) / families.rules.grown), std::max(0.f, from->larder - econ.mealFoodUnits));
      from->larder -= eats;
      s.foodConsumedToday += eats;
      dayFoodCons_ += eats;
    }
}

// Grown children take the places the dead have left, usually with a parent's trade.
void Sim::fillPlaces(int32_t day) {
  const size_t T = world.settlements.size();
  std::vector<std::vector<int>> places(T);
  std::vector<int> size(T, 0);
  const Errand& e = player.errand;
  for (size_t i = 0; i < agents.size(); ++i) {
    const Agent& a = agents[i];
    ++size[a.settlement];
    // from the next night on, so that whoever still knows the dead by this index can notice first
    if (a.alive || a.vacantSince < 0 || a.vacantSince >= day || (e.kind != Errand::None && (e.giver == a.id || e.target == a.id))) continue;
    places[a.settlement].push_back((int)i);
  }
  std::vector<std::vector<PersonId>> waiting(T);
  for (size_t t = 0; t < T; ++t) {
    auto& w = waiting[t];
    for (PersonId id : families.living((int)t))
      if (families.person(id).agent < 0 && families.grown(id)) w.push_back(id);
    auto mover = [&](PersonId id) { return std::find(movers_.begin(), movers_.end(), id) != movers_.end(); };
    std::stable_sort(w.begin(), w.end(), [&](PersonId a, PersonId b) {
      const bool ma = mover(a), mb = mover(b);
      return ma != mb ? ma : families.person(a).born < families.person(b).born;
    });
  }
  auto tradeFor = [&](const Person& p, int town, int left) {  // left: the trade of the dead
    const Settlement& s = world.settlements[(size_t)town];
    if (p.house >= 0) return nobleOcc();
    const JobDef& was = jobs.at(jobs.occ(left).guild);
    if (was.closed)  // the houses find a new steward; other posts stay free until the lord raises somebody who has earned it (Nobility::fillPosts)
      for (int o = 0; o < jobs.occCount(); ++o) {
        const Occupation& oc = jobs.occ(o);
        if (oc.guild == jobs.occ(left).guild && nobility.mayFollow(p, o) && s.occCounts[(size_t)o] - (o == left) < (s.isCity ? oc.perCity : oc.perTown) && families.age(p.id) < 45.f) return o;
      }
    const bool ok = suits(p, left) && !was.closed && !jobs.occ(left).begs;
    if (ok && (was.appointed || s.occCounts[(size_t)left] <= 1)) return left;  // posts and rare crafts are kept up
    Rng r = Rng::fromSeed(p.id, 6062);
    for (PersonId parent : {p.father, p.mother}) {
      const int t = families.person(parent).trade;
      if (t >= 0 && !jobs.occ(t).begs && suits(p, t) && !jobs.occ(t).celibate && !jobs.at(jobs.occ(t).guild).appointed && heirlooms.toolToHand(*this, town, t) && r.chance(0.6f)) return t;
    }
    if (ok && heirlooms.toolToHand(*this, town, left)) return left;
    const int o = commonTrade(p, town, r);
    return o >= 0 ? o : left;
  };
  auto fill = [&](size_t t, PersonId id) {
    // the first place whose trade suits them; else the first
    auto& v = places[t];
    size_t k = 0;
    const bool noble = families.person(id).house >= 0;  // these leave the posts of others alone
    auto fits = [&](int i) {
      const JobDef& g = jobs.at(agents[(size_t)i].job);
      return noble ? !g.appointed || g.closed : suits(families.person(id), agents[(size_t)i].occ);
    };
    while (k < v.size() && !fits(v[k])) ++k;
    if (k == v.size()) k = 0;
    const int slot = v[k];
    v.erase(v.begin() + (long)k);
    takeSlot(slot, id, tradeFor(families.person(id), (int)t, agents[(size_t)slot].occ));
  };
  for (size_t t = 0; t < T; ++t) {
    size_t k = 0;
    while (k < waiting[t].size() && !places[t].empty()) fill(t, waiting[t][k++]);
    waiting[t].erase(waiting[t].begin(), waiting[t].begin() + (long)k);
  }
  for (size_t t = 0; t < T; ++t)
    for (PersonId id : waiting[t]) {  // those who have waited for years look elsewhere
      const Person& p = families.person(id);
      if (p.house >= 0 || families.spouseOf(id) || !families.childrenOf(id).empty() || families.age(id) < families.rules.grown + 3.f) continue;
      size_t to = T;
      for (size_t o = 0; o < T; ++o)
        if (!places[o].empty() && (to == T || places[o].size() > places[to].size())) to = o;
      if (to < T) {
        families.moveTown(id, (int)to);
        families.moveHome(id, roomiestHome((int)to));
        fill(to, id);
      } else if (families.age(id) >= families.rules.grown + 6.f) {
        families.depart(id, day);
        heirlooms.gone(id);
      }
    }
  for (size_t t = 0; t < T; ++t) {  // many empty places draw strangers from over the sea
    Rng r = Rng::fromSeed(world.params.seed + (uint64_t)day * 131u, 6063 + t);
    for (int k = (int)places[t].size() - size[t] / 50; k > 0; --k) {
      const PersonId id = families.arrive((int)t, r.chance(0.5f), r.range(17.f, 35.f), day);
      heirlooms.landed(*this, id);
      families.moveHome(id, roomiestHome((int)t));
      fill(t, id);
    }
  }
  movers_.erase(std::remove_if(movers_.begin(), movers_.end(), [&](PersonId id) { return families.person(id).agent >= 0 || !families.person(id).alive(); }), movers_.end());
}

void Sim::takeSlot(int slot, PersonId id, int occ) {
  Agent& a = agents[(size_t)slot];
  Person& p = families.person(id);
  Settlement& s = world.settlements[a.settlement];
  const int oldOcc = a.occ, day = minute_ / kMinutesPerDay;
  arms.handIn(*this, a);  // what the last one wore
  s.occCounts[(size_t)oldOcc]--, s.occCounts[(size_t)occ]++;
  s.jobCounts[(size_t)jobs.occ(oldOcc).guild]--, s.jobCounts[(size_t)jobs.occ(occ).guild]++;
  Agent n;
  n.id = (uint32_t)slot;
  n.settlement = a.settlement;
  n.person = id;
  n.name = p.name();
  n.occ = (uint16_t)occ;
  n.job = (uint16_t)jobs.occ(occ).guild;
  n.rng = Rng::fromSeed(world.params.seed * 31u + id * 131u + 7u);
  n.spriteSet = (uint8_t)(n.rng.next() % 6);
  const int manor = a.settlement < nobility.houses.size() ? nobility.houses[a.settlement].manor : -1;
  const bool closed = jobs.at(jobs.occ(occ).guild).closed;
  if (manor >= 0 && p.home != manor && closed && (p.house >= 0 || (!families.spouseOf(id) && families.childrenOf(id).empty()))) families.moveHome(id, manor);  // servants live in
  if (p.home < 0 || (p.home == manor && !closed)) families.moveHome(id, roomiestHome(a.settlement));
  n.homeB = p.home;
  if (p.house >= 0) n.rank = 1;
  n.tradeSince = day;
  n.skill = 12.f + n.rng.f() * 10.f;
  float taught = 0;  // whoever grew up with the trade has learned much of it from father or mother
  for (PersonId parent : {p.father, p.mother}) {
    const Person& q = families.person(parent);
    if (q.trade == occ) taught = std::max(taught, q.agent >= 0 ? agents[(size_t)q.agent].skill * 0.6f : 24.f);
  }
  n.skill = std::max(n.skill, taught);
  n.coin = p.purse;
  p.purse = 0;
  heirlooms.settle(*this, n);
  // something to start with, and a little more for whoever still needs a tool, or a coat
  const int tool = jobs.occ(occ).tool;
  const float start = 12.f + (tool >= 0 && tool != econ.horses && n.toolWear >= 1.f ? std::min(12.f, priceOf(n.settlement, tool)) : 0.f) + (clothes.inRags(*this, n) ? 8.f : 0.f);
  for (PersonId parent : {p.father, p.mother}) {
    const Person& q = families.person(parent);
    if (!q.alive() || q.agent < 0 || n.coin >= start) continue;
    Agent& from = agents[(size_t)q.agent];
    const float gift = std::min(start - n.coin, from.coin * 0.25f);
    from.coin -= gift, n.coin += gift;
  }
  n.larder = 0;
  for (PersonId h : families.atHome(p.home)) {  // and a share of what the household has in store
    const Person& q = families.person(h);
    if (q.agent < 0 || h == id) continue;
    Agent& from = agents[(size_t)q.agent];
    const float gift = std::min(2.5f - n.larder, from.larder * 0.3f);
    from.larder -= gift, n.larder += gift;
  }
  const JobDef& job = jobs.at(n.job);
  n.patrolDuty = (job.id == "police" && n.rng.f() < 0.68f) || jobs.occ(occ).shift == SHIFT_lamps;
  giveProgram(n, true);
  a = std::move(n);
  p.agent = slot;
  p.trade = occ;
  p.celibate = jobs.occ(occ).celibate;
  setWorkplace(a);
  makeBeds(a.homeB);
  const Building& hb = world.buildings[(size_t)a.homeB];
  a.x = hb.doorX, a.y = hb.doorY;
  a.loc = LOC_home;
  a.locBuilding = a.homeB;
  placeIndoors(a);
  aliveCount_.fetch_add(1);
  player.known.erase((uint32_t)slot);
}
