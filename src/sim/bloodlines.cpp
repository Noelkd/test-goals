// Where Families meets the villagers: homes, trades, inheritance, and who takes the place of the dead.
#include <algorithm>
#include <cmath>

#include "sim/sim.h"

std::string Sim::householdName(int homeB) const { return families.householdName(homeB); }

bool Sim::suits(const Person& p, int occ) const {
  const Occupation& o = jobs.occ(occ);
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
    if (!a.alive || a.travelPhase != 0 || a.inCombat || a.spell || !tooOldFor(a.person, a.occ)) continue;
    for (int k = 0; k < 200; ++k) {
      Agent& b = agents[(size_t)(r.next() % agents.size())];
      const JobDef& g = jobs.at(b.job);
      if (!b.alive || b.settlement != a.settlement || b.travelPhase != 0 || b.inCombat || b.spell || g.appointed || g.underworld || tooOldFor(a.person, b.occ)) continue;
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
  int best = -1, bestRoom = -1000;
  for (auto& b : world.buildings) {
    if (b.kind != BK_home || b.settlement != town) continue;
    int in = 0;
    bool noble = false;
    for (PersonId id : families.atHome(b.id)) in += families.grown(id), noble |= families.person(id).house >= 0;
    if (!noble && std::max(1, b.capacity) - in > bestRoom) bestRoom = std::max(1, b.capacity) - in, best = b.id;
  }
  return best;
}

// Newly-weds live with his or her family if there is room, else in the emptiest house of the town.
void Sim::settleCouple(PersonId stays, PersonId comes) {
  const Person &a = families.person(stays), &b = families.person(comes);
  auto room = [&](int home) {
    if (home < 0) return false;
    int in = 0;
    for (PersonId id : families.atHome(home)) in += id != stays && id != comes && families.grown(id);
    return in + 2 <= std::max(1, world.buildings[(size_t)home].capacity);
  };
  int home = a.home;
  if (a.house < 0 && b.house < 0 && !room(home)) {
    home = room(b.home) ? b.home : roomiestHome(a.town);
    if (home < 0) home = a.home;
  } else if (a.house < 0 && b.house >= 0) {
    home = b.home;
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
    for (PersonId id : people)
      if (unitOf[id] < 0 && families.spouseOf(id)) unit(id);
    for (PersonId id : people) {
      if (unitOf[id] >= 0) continue;
      int with = -1;
      bool young = false;
      for (PersonId c : families.childrenOf(id)) {
        young |= unitOf[c] < 0;
        if (unitOf[c] >= 0 && units[(size_t)unitOf[c]].size() < 5 && with < 0) with = unitOf[c];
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
    for (int i : slots) {
      const Occupation& o = jobs.occ(agents[(size_t)i].occ);
      if (o.sex < 0 && !o.celibate) {
        rest.push_back(i);
        continue;
      }
      size_t k = rng.next() % open.size();
      for (size_t t = 0; t < open.size() && !suits(families.person(open[k]), agents[(size_t)i].occ); ++t) k = (k + 1) % open.size();
      employ(i, open[k]);
      open.erase(open.begin() + (long)k);
    }
    for (int i : rest) byOcc[agents[(size_t)i].occ].push_back(i);
    size_t cursor = 0;
    for (PersonId id : open) {  // oldest first, so that parents come before their children
      const Person& p = families.person(id);
      int slot = -1;
      for (PersonId parent : {p.father, p.mother}) {
        const int t = families.person(parent).trade;
        if (t >= 0 && tooOldFor(id, t)) continue;
        if (slot >= 0 || t < 0 || !rng.chance(0.6f)) continue;
        auto& v = byOcc[(size_t)t];
        while (!v.empty() && agents[(size_t)v.back()].person != kNoPerson) v.pop_back();
        if (!v.empty()) slot = v.back();
      }
      while (cursor < rest.size() && agents[(size_t)rest[cursor]].person != kNoPerson) ++cursor;
      if (slot < 0) {
        slot = rest[cursor];
        for (size_t k = cursor; k < std::min(rest.size(), cursor + 12) && families.age(id) < 28.f && agents[(size_t)slot].rank >= 2; ++k)  // masters are not boys
          if (agents[(size_t)rest[k]].person == kNoPerson) slot = rest[k];
        for (size_t k = cursor; k < std::min(rest.size(), cursor + 60) && tooOldFor(id, agents[(size_t)slot].occ); ++k)
          if (agents[(size_t)rest[k]].person == kNoPerson) slot = rest[k];
      }
      employ(slot, id);
    }

    for (size_t i = first; i < last; ++i) {
      Agent& a = agents[i];
      const Person& p = families.person(a.person);
      a.name = p.name();
      a.homeB = p.home;
      setWorkplace(a);
    }
    for (int h : homes) makeBeds(h);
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

// ============================================================ every night

void Sim::vacate(int agent, int32_t day) {
  Agent& a = agents[(size_t)agent];
  if (a.alive) aliveCount_.fetch_sub(1);
  a.alive = false;
  a.moving = a.lying = false;
  a.spell = Agent::Free;
  a.room = -1;
  a.chatUntil = 0;
  a.coin = a.larder = 0;
  a.vacantSince = day;
  feuds.release(*this, agent);  // whoever dies a prisoner is missed at home, not where they were held
  if (Person& p = families.person(a.person); p.agent == agent) p.agent = -1;
}

// The widow or widower has a third, the children share the rest. Without children it goes to the next of kin, and
// without kin to the town.
void Sim::bequeath(PersonId id, float coin, float larder) {
  auto give = [&](PersonId to, float c, float l) {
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
    const float coin = a.coin, larder = a.larder;
    vacate((int)i, day);
    bequeath(a.person, coin, larder);
  }
  for (auto& n : news) {
    if (n.kind == FamilyNews::Birth) ++d.births, ++world.settlements[(size_t)n.town].births;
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
  fillPlaces(day);
  retire();
  for (auto& n : families.news()) d.arrivals += n.kind == FamilyNews::Arrival, d.departures += n.kind == FamilyNews::Departure;
  for (auto& s : world.settlements)
    for (PersonId id : families.living(s.id)) d.children += !families.grown(id);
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
    if (jobs.occ(left).id == "lord") left = jobs.occIndex("noble");  // a seat goes to the next of the household, not to a newcomer
    const Settlement& s = world.settlements[(size_t)town];
    // a noble's post goes to their children; other grown children take a common trade, and the lord picks somebody
    // who has earned it (Nobility::fillPosts)
    const bool ok = suits(p, left) && nobility.mayFollow(*this, p, left);
    if (ok && (jobs.at(jobs.occ(left).guild).appointed || s.occCounts[(size_t)left] <= 1)) return left;  // posts and rare crafts are kept up
    Rng r = Rng::fromSeed(p.id, 6062);
    for (PersonId parent : {p.father, p.mother}) {
      const int t = families.person(parent).trade;
      if (t >= 0 && suits(p, t) && !jobs.occ(t).celibate && !jobs.at(jobs.occ(t).guild).appointed && r.chance(0.6f)) return t;
    }
    if (ok) return left;
    for (int k = 0; k < 400; ++k) {  // any common trade of the town
      const int o = (int)(r.next() % (uint64_t)jobs.occCount());
      const JobDef& g = jobs.at(jobs.occ(o).guild);
      if (s.occCounts[(size_t)o] > 0 && !g.appointed && !g.underworld && !jobs.occ(o).celibate && suits(p, o)) return o;
    }
    return left;
  };
  auto fill = [&](size_t t, PersonId id) {
    // the first place whose trade suits them; else the first
    auto& v = places[t];
    size_t k = 0;
    while (k < v.size() && !suits(families.person(id), agents[(size_t)v[k]].occ)) ++k;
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
      }
    }
  for (size_t t = 0; t < T; ++t) {  // many empty places draw strangers from over the sea
    Rng r = Rng::fromSeed(world.params.seed + (uint64_t)day * 131u, 6063 + t);
    for (int k = (int)places[t].size() - size[t] / 50; k > 0; --k) {
      const PersonId id = families.arrive((int)t, r.chance(0.5f), r.range(17.f, 35.f), day);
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
  if (p.home < 0) families.moveHome(id, roomiestHome(a.settlement));
  n.homeB = p.home;
  // the eldest at home shares the first tools and clothes of a new household
  n.wear.resize(econ.wants().size());
  for (size_t k = 0; k < n.wear.size(); ++k) {
    const int res = econ.wants()[k];
    n.wear[k] = hashFloat((int)id, res, world.params.seed + 77u) < econ.def(res).want ? (uint8_t)(1 + n.rng.next() % 250u) : Agent::kNoUse;
  }
  n.toolWear = n.rng.f() * 0.95f;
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
  for (PersonId parent : {p.father, p.mother}) {  // something to start with
    const Person& q = families.person(parent);
    if (!q.alive() || q.agent < 0 || n.coin >= 12.f) continue;
    Agent& from = agents[(size_t)q.agent];
    const float gift = std::min(12.f - n.coin, from.coin * 0.25f);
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
  n.prog = programs_[n.job];
  n.B = n.prog->beliefs;
  n.G = n.prog->goals;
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
