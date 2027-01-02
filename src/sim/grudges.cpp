#include "sim/grudges.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kHungry = 60.f, kNoCoin = 2.f;
}

float Grudges::temper(PersonId who) { return hashFloat((int)who, 17, 9201); }

const char* Grudges::overText(uint8_t over) {
  static const char* const kOver[] = {"a careless word", "money", "whose work is better", "a game of dice at the tavern", "a theft"};
  return kOver[std::min<int>(over, Theft)];
}

const char* Grudges::askName(uint8_t ask) {
  static const char* const kAsk[ASK_COUNT] = {"goods", "carrying", "beasts", "building", "alms", "marriage", "a talk", "guarding"};
  return ask < ASK_COUNT ? kAsk[ask] : "?";
}

void Grudges::found() {
  held_.clear(), quarrels.clear();
  tally = {};
}

bool Grudges::talk(const Sim& sim, const Agent& a, const Agent& b, int32_t until, bool business) {
  if (!a.person || !b.person || a.homeB == b.homeB) return false;
  ++tally.talks;
  const int32_t m = sim.minute();
  const bool tavern = !business && a.loc == LOC_tavern && !a.moving;
  auto broke = [&](const Agent& x) { return x.coin < kNoCoin; };
  auto worried = [&](const Agent& x) { return x.hunger >= kHungry || broke(x); };
  const float ta = temper(a.person), tb = temper(b.person);
  const float chance = rules.falling * (ta + tb) * (tavern ? rules.drink : 1.f) * (business ? rules.haggling : 1.f) * (worried(a) || worried(b) ? rules.worry : 1.f) * sim.comforts.quarrelsome(a.settlement);
  if (hashFloat((int)a.person, (int)b.person, hash64((uint64_t)m + 9202)) >= chance || sim.families.related(a.person, b.person)) return false;
  ++tally.quarrels, tally.business += business;
  quarrels.push_back({a.person, b.person, m, until});
  const uint8_t over = tavern ? Drink : (business || broke(a) || broke(b) ? Coin : (a.job == b.job ? Craft : Words));
  for (const auto& [who, whom, t] : {std::tuple{a.person, b.person, ta}, std::tuple{b.person, a.person, tb}}) {
    if (hashFloat((int)who, (int)whom, hash64((uint64_t)m + 9203)) >= rules.bears * (0.5f + t)) continue;
    const float deep = 0.5f * t + 0.5f * hashFloat((int)who, (int)whom, hash64((uint64_t)m + 9204));
    bear(who, whom, over, sim.day(), rules.least + (int)std::lround(deep * (float)(rules.most - rules.least)));
  }
  return true;
}

void Grudges::bear(PersonId who, PersonId against, uint8_t over, int day, int days) {
  if (!who || !against || who == against) return;
  const auto [it, fresh] = held_.try_emplace(key(who, against));
  Grudge& g = it->second;
  if (fresh) g.who = who, g.against = against, g.since = day, ++tally.grudges;
  g.over = over;
  g.until = std::max(g.until, day + days);
}

void Grudges::minute(int32_t m) {
  quarrels.erase(std::remove_if(quarrels.begin(), quarrels.end(), [&](const Quarrel& q) { return q.until <= m || q.began > m; }), quarrels.end());
}

void Grudges::night(const Sim& sim) {
  const int day = sim.day();
  for (auto it = held_.begin(); it != held_.end();) {
    Grudge& g = it->second;
    if (day - g.since >= 3 && ((uint32_t)day + g.who) % 2 == 0)  // the first days nobody wants to hear of forgiving
      if (const int i = sim.families.person(g.who).agent; i >= 0 && sim.agents[(size_t)i].person == g.who && sim.comforts.prays(sim.agents[(size_t)i])) --g.until, ++tally.prayed;
    const bool faded = day >= g.until;
    if (!faded && sim.families.person(g.who).alive() && sim.families.person(g.against).alive()) {
      ++it;
      continue;
    }
    tally.faded += faded;
    it = held_.erase(it);
  }
}

bool Grudges::soothe(PersonId who, PersonId against, int day, int days) {
  const auto it = held_.find(key(who, against));
  if (it == held_.end() || it->second.soothed == day) return false;
  it->second.until -= days, it->second.soothed = day, ++tally.soothed;
  if (it->second.until <= day) held_.erase(it), ++tally.faded;
  return true;
}

const Grudges::Grudge* Grudges::against(const Sim& sim, PersonId whom, int town) const {
  const Grudge* worst = nullptr;
  for (const auto& [id, g] : held_) {
    if (g.against != whom || (worst && g.until <= worst->until)) continue;
    if (const Person& p = sim.families.person(g.who); p.alive() && p.town == town) worst = &g;
  }
  return worst;
}

bool Grudges::refuses(PersonId who, PersonId by, Ask what) {
  const auto it = held_.find(key(who, by));
  if (it == held_.end()) return false;
  ++it->second.refused, ++tally.refused[what];
  return true;
}

void Grudges::passBy(PersonId a, PersonId b, int32_t m) {
  for (const auto& [who, by] : {std::pair{a, b}, std::pair{b, a}}) {
    const auto it = held_.find(key(who, by));
    if (it == held_.end()) continue;
    if (m - it->second.met >= 60) refuses(who, by, Talking);  // a meeting lasts more than a minute
    it->second.met = m;
  }
}

const Grudges::Grudge* Grudges::of(PersonId who, int* count) const {
  const Grudge* worst = nullptr;
  int n = 0;
  for (auto it = held_.lower_bound(key(who, 0)); it != held_.end() && it->second.who == who; ++it, ++n)
    if (!worst || it->second.until > worst->until) worst = &it->second;
  if (count) *count = n;
  return worst;
}

std::string Grudges::text(const Sim& sim, PersonId who) const {
  int n = 0;
  const Grudge* g = of(who, &n);
  if (!g) return {};
  return "Bears " + (g->against == sim.player.person ? std::string("you") : sim.families.person(g->against).name()) + (n > 1 ? util::fmt(" and %d more", n - 1) : std::string()) + " a grudge" + (n > 1 ? "" : std::string(", over ") + (g->over == Craft ? "work" : g->over == Drink ? "dice" : overText(g->over)));
}
