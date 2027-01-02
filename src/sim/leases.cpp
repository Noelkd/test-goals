#include "sim/leases.h"

#include <algorithm>
#include <cmath>

#include "sim/sim.h"

namespace {
Agent* agentOf(Sim& sim, PersonId who) {
  const int i = who ? sim.families.person(who).agent : -1;
  return i >= 0 && sim.agents[(size_t)i].alive ? &sim.agents[(size_t)i] : nullptr;
}

std::string coins(float c) { return util::fmt("%.2g coins", c); }
}  // namespace

const Leases::Lease* Leases::at(int building) const {
  const auto it = index_.find(building);
  return it == index_.end() ? nullptr : &leases[it->second];
}

bool Leases::letHere(const Sim& sim, int building) const {
  if (building < 0 || building >= (int)sim.world.buildings.size()) return false;
  const Building& b = sim.world.buildings[(size_t)building];
  return b.kind == BK_home && b.village < 0 && !sim.planning.ownerOf(building) && !titled_.count(building);
}

// In whose name the lease is: the same as before, or else whoever of the household is closest to them, or the eldest.
PersonId Leases::headOf(const Sim& sim, int building, PersonId before) const {
  PersonId eldest = kNoPerson, kin = kNoPerson;
  for (PersonId id : sim.families.atHome(building)) {
    const Person& p = sim.families.person(id);
    if (!p.alive() || !sim.families.grown(id) || p.house >= 0 || id == sim.player.person) continue;
    if (id == before) return id;
    if (before && (p.spouse == before || !sim.families.kinship(before, id).empty()) && (!kin || p.spouse == before || (sim.families.person(kin).spouse != before && p.born < sim.families.person(kin).born))) kin = id;
    if (!eldest || p.born < sim.families.person(eldest).born) eldest = id;
  }
  return kin ? kin : eldest;
}

void Leases::written(int building, uint32_t paper) {
  if (const auto it = index_.find(building); it != index_.end()) leases[it->second].paper = paper;
}

void Leases::begin(Sim& sim, int building, PersonId tenant, float rent) {
  const Building& b = sim.world.buildings[(size_t)building];
  Lease l;
  l.building = building, l.town = b.settlement, l.tenant = tenant, l.rent = rent;
  l.from = sim.day(), l.until = l.from + sim.nobility.rules.leases.days;
  index_[building] = leases.size();
  leases.push_back(l);
  sim.contracts.askLease(sim, tenant, l.town, building, rent, l.until);
}

void Leases::found(Sim& sim) {
  leases.clear(), index_.clear(), titled_.clear();
  tally = {};
  rents_.assign(sim.world.settlements.size(), 0.0);
  const LeaseRules& r = sim.nobility.rules.leases;
  if (r.rent <= 0.f) return;
  for (const Building& b : sim.world.buildings) {
    if (!letHere(sim, b.id)) continue;
    const PersonId who = headOf(sim, b.id, kNoPerson);
    if (!who) continue;
    Lease l;
    l.building = b.id, l.town = b.settlement, l.tenant = who, l.rent = r.rent * (float)std::max(1, b.capacity);
    l.until = 1 + (int)(hashFloat(b.id, 11, 9301) * (float)r.days), l.from = l.until - r.days;
    l.paper = sim.contracts.foundLease(sim, who, l.town, b.id, l.rent, l.until);
    index_[b.id] = leases.size();
    leases.push_back(l);
  }
}

// Rent day. Everybody who earns something puts in a part of what they can spare.
void Leases::collect(Sim& sim, Lease& l) {
  const LeaseRules& r = sim.nobility.rules.leases;
  std::vector<Agent*> pay;
  double spare = 0;
  for (PersonId id : sim.families.atHome(l.building))
    if (Agent* a = agentOf(sim, id); a && a->coin > r.keeps) pay.push_back(a), spare += a->coin - r.keeps;
  const double paid = std::min(l.owed, spare);
  if (paid > 0)
    for (Agent* a : pay) a->coin -= (float)(paid * (a->coin - r.keeps) / spare);
  l.owed -= paid;
  l.late |= l.owed > l.rent * (float)r.every;
  tally.paid += paid, tally.tax += paid * r.tax;
  sim.world.settlements[(size_t)l.town].treasury += paid * r.tax;
  rents_[(size_t)l.town] += paid * (1.0 - r.tax);
}

// Couples with their children, and those on their own, each to wherever there is most room. The most crowded home of the
// town sends a couple into the empty one.
void Leases::putOut(Sim& sim, Lease& l) {
  const std::vector<PersonId> all = sim.families.atHome(l.building);
  const Building& was = sim.world.buildings[(size_t)l.building];
  for (PersonId id : all) {
    const Person& p = sim.families.person(id);
    if (p.home != l.building || !sim.families.grown(id)) continue;
    int to = -1, room = -1000;
    for (const Building& b : sim.world.buildings) {
      if (b.kind != BK_home || b.settlement != was.settlement || b.id == l.building) continue;
      bool noble = false;
      for (PersonId q : sim.families.atHome(b.id)) noble |= sim.families.person(q).house >= 0;
      if (const int n = noble ? -1000 : sim.roomIn(b.id); n > room) room = n, to = b.id;
    }
    if (to < 0) return;
    const PersonId with = sim.families.spouseOf(id);
    sim.setHome(id, to);
    if (with && sim.families.person(with).home == l.building) sim.setHome(with, to);
  }
  sim.logEvent(1, util::fmt("The %s household of %s had to leave their home: the rent was not paid", sim.families.person(l.tenant).surname.c_str(), sim.world.settlements[(size_t)l.town].name.c_str()));
  ++tally.putOut;
  sim.planning.moveIn(sim, l.town, -1, l.building, all);  // others, even if the home they went to is the most crowded now
}

// For what was built in a town after the story began. The holder may be a guild or the town itself, which pay nothing.
void Leases::tithes(Sim& sim) {
  const LeaseRules& r = sim.nobility.rules.leases;
  for (Planning::Works& k : sim.planning.works) {
    if (k.stage != Planning::Standing || k.village >= 0 || (k.client != Planning::Villager && k.client != Planning::Player)) continue;
    const PersonId holder = k.client == Planning::Player ? sim.player.person : k.person;
    if (r.tithe > 0.f && titled_.insert(k.building).second) sim.contracts.askTitle(sim, holder, k.town, k.building, false), ++tally.titles;
    const double due = k.guild < 0 ? r.tithe : r.titheShop;
    if (due <= 0 || sim.planning.available(sim, k) < due) continue;
    sim.planning.charge(sim, k, due);
    tally.tithes += due, tally.tax += due * r.tax;
    sim.world.settlements[(size_t)k.town].treasury += due * r.tax;
    rents_[(size_t)k.town] += due * (1.0 - r.tax);
  }
}

void Leases::night(Sim& sim) {
  const LeaseRules& r = sim.nobility.rules.leases;
  std::fill(rents_.begin(), rents_.end(), 0.0);
  const int day = sim.day();
  tithes(sim);
  // ---- who lives there now
  for (Lease& l : leases) {
    const PersonId head = letHere(sim, l.building) && r.rent > 0.f ? headOf(sim, l.building, l.tenant) : kNoPerson;
    if (head == l.tenant) continue;
    const bool kin = head && (sim.families.person(head).spouse == l.tenant || !sim.families.kinship(l.tenant, head).empty());
    if (kin) {  // the name on it is changed, and everything else stays as it was
      if (l.paper) sim.contracts.passOn(l.paper, head);
      else sim.contracts.askLease(sim, head, l.town, l.building, l.rent, l.until);
      l.tenant = head;
      ++tally.passed;
      continue;
    }
    if (l.paper) sim.contracts.end(l.paper, day);
    tally.lost += l.owed;
    ++tally.ended;
    l.tenant = kNoPerson;
  }
  // ---- the rent, and leases that run out
  for (Lease& l : leases) {
    if (!l.tenant) continue;
    l.owed += l.rent, tally.due += l.rent;
    if ((day + l.building) % std::max(1, r.every) == 0) collect(sim, l);
    if (l.out >= 0 && l.owed <= l.rent * r.behind) l.out = -1;  // paid up in time
    if (l.out >= 0 && day >= l.out) {
      if (l.paper) sim.contracts.end(l.paper, day);
      tally.lost += l.owed;
      putOut(sim, l);
      l.tenant = kNoPerson;
      continue;
    }
    if (day < l.until || l.out >= 0) continue;
    if (l.owed > l.rent * r.behind) {
      l.out = day + r.notice;
      continue;
    }
    const float places = (float)std::max(1, sim.world.buildings[(size_t)l.building].capacity);
    if (l.paper) sim.contracts.end(l.paper, day);
    if (!l.late) l.rent = std::max(l.rent, std::min(l.rent * (1.f + r.rise), r.most * places));
    l.from = day, l.until = day + r.days, l.paper = 0, l.late = false;
    sim.contracts.askLease(sim, l.tenant, l.town, l.building, l.rent, l.until);
    ++tally.renewed;
  }
  leases.erase(std::remove_if(leases.begin(), leases.end(), [](const Lease& l) { return !l.tenant; }), leases.end());
  index_.clear();
  for (size_t i = 0; i < leases.size(); ++i) index_[leases[i].building] = i;
  // ---- homes somebody has moved into
  if (r.rent <= 0.f) return;
  for (const Building& b : sim.world.buildings) {
    if (b.kind != BK_home || b.village >= 0 || index_.count(b.id) || !letHere(sim, b.id)) continue;
    if (const PersonId who = headOf(sim, b.id, kNoPerson)) begin(sim, b.id, who, r.rent * (float)std::max(1, b.capacity)), ++tally.made;
  }
}

std::string Leases::text(const Sim& sim, int building) const {
  if (const Lease* l = at(building)) {
    const int h = l->town < (int)sim.nobility.seats.size() ? sim.nobility.seats[(size_t)l->town].house : -1;
    std::string s = "Let by " + (h >= 0 ? "House " + sim.nobility.houses[(size_t)h].name : std::string("the town")) + " to " + sim.families.person(l->tenant).name() + " for " + coins(l->rent) + " a day";
    s += l->out >= 0 ? util::fmt(". They have to leave by day %d", l->out + 1) : util::fmt(", until day %d", l->until + 1);
    if (l->owed > l->rent * (float)sim.nobility.rules.leases.every) s += util::fmt(". %.0f coins are owed", std::ceil(l->owed));
    return s;
  }
  const Building& b = sim.world.buildings[(size_t)building];
  if (const Planning::Works* k = sim.planning.ownerOf(building); k && b.village < 0 && titled_.count(building))
    return "Held for good by " + sim.planning.clientName(sim, *k) + ", for a tithe of " + coins(k->guild < 0 ? sim.nobility.rules.leases.tithe : sim.nobility.rules.leases.titheShop) + " a day";
  if (b.kind == BK_home && b.village >= 0) return "Freehold: it belongs to those who live here";
  return {};
}
