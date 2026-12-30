#include "sim/debts.h"

#include <algorithm>
#include <cmath>

#include "sim/sim.h"

namespace {
constexpr int kCallMinutes = 15;     // a visit lasts
constexpr int kLastCall = 15;        // o'clock, after which nobody sets off
constexpr int kLongest = 420;        // minutes a round may take
constexpr int kMostTries = 6;
constexpr int kForWarrant = 1440;    // minutes to wait for one
constexpr float kReach = 6.f;        // metres
constexpr float kEarshot = 25.f;     // of a beggar
constexpr int kBegEvery = 15;        // minutes

// Can be found and talked to just now.
bool reachable(const Sim& sim, const Agent& d) {
  return d.alive && !d.aboard && !d.inCombat && !d.spell && !d.fetching && !d.onStage && d.travelPhase == 0 && !sim.feuds.prisoner(d);
}

Agent* agentOf(Sim& sim, PersonId who) {
  const int i = sim.families.person(who).agent;
  return i >= 0 && sim.agents[(size_t)i].alive ? &sim.agents[(size_t)i] : nullptr;
}

bool hasRooms(const Sim& sim, int b) { return b >= 0 && !sim.world.buildings[(size_t)b].rooms.empty(); }
}  // namespace

// ============================================================ the books

Debts::Debt* Debts::find(PersonId who) {
  const auto it = std::find_if(debts.begin(), debts.end(), [&](const Debt& d) { return d.who == who; });
  return it == debts.end() ? nullptr : &*it;
}

const Debts::Debt* Debts::of(PersonId who) const { return who ? const_cast<Debts*>(this)->find(who) : nullptr; }

float Debts::lentIn(int town) const {
  float sum = 0;
  for (const Debt& d : debts)
    if (d.town == town) sum += d.left / (1.f + rules.interest);
  return sum;
}

void Debts::found(Sim& sim) {
  debts.clear(), rounds.clear(), fallen.clear(), noLoanUntil_.clear();
  earned_.assign(sim.world.settlements.size(), 0.0);
  tally = {};
}

bool Debts::mayLend(const Sim& sim, const Agent& a, float coin, double promised) const {
  if (!a.person || of(a.person) || coin <= 0 || a.settlement >= sim.planning.banks.size()) return false;
  if (const auto it = noLoanUntil_.find(a.person); it != noLoanUntil_.end() && sim.day() < it->second) return false;
  const Planning::Vault& v = sim.planning.banks[a.settlement];
  const double sum = coin + sim.contracts.rules.kinds[Contracts::Loan].fee + promised, out = lentIn(a.settlement);
  return v.coin - sum >= sim.planning.rules.reserve * v.saved && out + sum <= rules.part * (v.coin + v.lent + out);
}

bool Debts::lend(Sim& sim, Agent& a, Purpose why, float coin, int writer, bool haveSheet) {
  coin = std::ceil(std::min(coin, rules.most));
  if (!mayLend(sim, a, coin, 0)) return false;
  const float fee = sim.contracts.rules.kinds[Contracts::Loan].fee;
  Contracts::Contract c;
  c.kind = Contracts::Loan, c.purpose = why, c.town = a.settlement, c.a = a.person, c.sum = coin + fee;
  const uint32_t note = sim.contracts.write(sim, c, writer, fee, haveSheet);
  if (!note) return false;
  Planning::Vault& v = sim.planning.banks[a.settlement];
  v.coin -= fee;
  Debt d;
  d.who = a.person, d.town = a.settlement, d.purpose = why, d.given = sim.day();
  d.note = note;
  d.lent = coin + fee, d.left = d.lent * (1.f + rules.interest), d.part = d.left / (float)rules.payments;
  debts.push_back(d);
  v.coin -= coin, a.coin += coin;
  ++tally.lent, tally.lentCoin += coin;
  return true;
}

bool Debts::warranted(Sim& sim, PersonId who, int town, int writer, int second) {
  Debt* d = find(who);
  if (!d || d->warrant) return false;
  const float fee = sim.contracts.rules.kinds[Contracts::Warrant].fee;
  Contracts::Contract c;
  c.kind = Contracts::Warrant, c.town = town, c.a = who, c.about = d->note;
  d->lent += fee, d->left += fee * (1.f + rules.interest), d->overdue += fee * (1.f + rules.interest);  // the bank lays it out
  c.sum = d->left;
  if (second >= 0) c.second = sim.agents[(size_t)second].person;
  d->warrant = sim.contracts.write(sim, c, writer, fee, true);
  sim.planning.banks[(size_t)d->town].coin -= fee;
  return true;
}

void Debts::pay(Debt& d, float coin) {
  coin = std::min(coin, d.left);
  d.left = std::max(0.f, d.left - coin);
  d.overdue = std::min(d.left, std::max(0.f, d.overdue - coin));
  if (d.overdue < 0.01f) d.overdue = 0;
  earned_[(size_t)d.town] += coin * rules.interest / (1.f + rules.interest);
}

void Debts::close(Sim& sim, size_t i) {
  sim.contracts.end(debts[i].note, sim.day()), sim.contracts.end(debts[i].warrant, sim.day());
  if (debts[i].left > 0.01f) tally.lost += debts[i].left / (1.f + rules.interest);
  else ++tally.repaid;
  debts.erase(debts.begin() + (std::ptrdiff_t)i);
}

float Debts::settleEstate(Sim& sim, PersonId who, float coin) {
  Debt* d = find(who);
  if (!d) return coin;
  const float out = std::min(std::max(0.f, coin), d->left);
  sim.planning.banks[(size_t)d->town].coin += out;
  pay(*d, out);
  close(sim, (size_t)(d - debts.data()));
  return coin - out;
}

void Debts::night(Sim& sim) {
  const int day = sim.day();
  for (size_t i = 0; i < debts.size();) {
    Debt& d = debts[i];
    if (!sim.families.person(d.who).alive()) {
      close(sim, i);
      continue;
    }
    Agent* a = agentOf(sim, d.who);
    if (a && d.left > 0.01f && day > d.given && (day - d.given) % rules.payEvery == 0) {
      const float due = std::min(d.left, d.overdue + d.part);
      if (a->coin >= due + rules.keeps) {
        a->coin -= due, sim.planning.banks[(size_t)d.town].coin += due;
        pay(d, due);
        d.visits = 0;
      } else {  // tomorrow a collector has the name
        ++tally.missed;
        if (d.overdue <= 0) d.nextVisit = day;
        d.overdue = due;
      }
    }
    if (d.left <= 0.01f) close(sim, i);
    else ++i;
  }
  for (size_t t = 0; t < earned_.size(); ++t) sim.planning.shareInterest((int)t, earned_[t]), earned_[t] = 0;

  // ---- who asks for a loan
  const size_t n = sim.agents.size(), first = n ? (size_t)(hash64((uint64_t)day * 6151u + 9u) % n) : 0;
  for (size_t k = 0; k < n; ++k) {
    Agent& a = sim.agents[(first + k) % n];
    const Occupation& oc = sim.jobs.occ(a.occ);
    const JobDef& g = sim.jobs.at(a.job);
    if (!a.alive || !a.person || g.closed || g.underworld || a.spell || a.travelPhase != 0 || sim.feuds.prisoner(a) || of(a.person)) continue;
    const float mats = sim.materialsCost(a);
    Purpose why = BadMonth;
    float sum = 0;
    if (oc.tool >= 0 && a.toolWear >= 1.f && a.coin < sim.priceOf(a.settlement, oc.tool) + 1.f) why = Tool, sum = sim.priceOf(a.settlement, oc.tool) + 2.f;
    else if (mats > 0 && (a.shortOf || a.slate > 0) && a.coin < 3.f + mats) why = Materials, sum = std::max(rules.badMonth * 0.5f, rules.materialDays * mats);
    else if (a.coin < rules.keeps && a.larder < 2.f * sim.econ.mealFoodUnits) sum = rules.badMonth;
    if (sum <= 0 || hashFloat((int)a.id, day, 6152) >= rules.chance) continue;
    sum = std::min(sum, rules.most);
    const float living = sim.salaried(oc) ? sim.postWage(a) * 480.f : a.income;
    if (living < rules.living + 2.f * sum * (1.f + rules.interest) / (float)(rules.payEvery * rules.payments)) continue;
    sum = std::ceil(sum);
    // agreed tonight; the coin is paid out when the note is signed, on one of the next days
    if (!sim.contracts.asked(Contracts::Loan, a.person) && mayLend(sim, a, sum, sim.contracts.promised(a.settlement))) sim.contracts.askLoan(sim, a, why, sum);
  }

  // ---- beggars who have taken up a trade again find a roof
  for (size_t i = 0; i < fallen.size();) {
    const Fallen f = fallen[i];
    const Person& p = sim.families.person(f.who);
    Agent* a = agentOf(sim, f.who);
    if (p.alive() && (!a || sim.jobs.occ(a->occ).begs)) {
      ++i;
      continue;
    }
    if (a) {
      if (p.home < 0 || sim.world.buildings[(size_t)p.home].kind != BK_home) {
        const PersonId with = sim.families.spouseOf(f.who);
        int home = with ? sim.families.person(with).home : -1;
        if (home < 0 || sim.families.person(with).town != p.town || sim.world.buildings[(size_t)home].kind != BK_home) home = sim.roomiestHome(p.town);
        if (home >= 0) sim.setHome(f.who, home);
      }
      ++tally.risen;
      sim.logEvent(0, a->name + " begs no more, and works as " + util::lower(sim.jobs.occ(a->occ).name));
    }
    fallen.erase(fallen.begin() + (std::ptrdiff_t)i);
  }
}

// ============================================================ home and trade

bool Debts::mayFall(const Sim& sim, const Agent& a) const {
  const JobDef& g = sim.jobs.at(a.job);
  const Person& p = sim.families.person(a.person);
  if (g.appointed || g.closed || p.house >= 0 || a.boat >= 0 || sim.jobs.occ(a.occ).begs) return false;  // the town, the lord or the crew needs them
  if (p.spouse == sim.player.person && p.spouse) return false;
  return sim.world.settlements[a.settlement].occCounts[a.occ] > 1;  // the last of a craft keeps it going
}

void Debts::putOut(Sim& sim, Agent& a) {
  const int begs = sim.jobs.begging();
  if (begs < 0) return;
  const PersonId who = a.person;
  Fallen f;
  f.who = who, f.day = sim.day(), f.trade = a.occ;
  const std::string was = util::lower(sim.jobs.occ(a.occ).name);
  sim.changeTrade(a, begs);
  // the temple lets them sleep on its floor. Husband or wife keeps the house, and the children with it
  if (const Building* temple = sim.world.findPublic(a.settlement, "temple")) {
    const int home = sim.families.person(who).home;
    const PersonId with = sim.families.spouseOf(who);
    const bool stays = with && sim.families.person(with).home == home;
    sim.setHome(who, temple->id);
    if (stays) sim.families.moveHome(with, home), sim.makeBeds(home);
  }
  noLoanUntil_[who] = sim.day() + rules.noTrust;
  fallen.push_back(f);
  ++tally.fallen;
  sim.logEvent(1, a.name + ", " + was + " of " + sim.world.settlements[a.settlement].name + ", lost home and trade over a debt");
}

// ============================================================ the collectors

bool Debts::collects(const Sim& sim, const Agent& a) { return sim.jobs.occ(a.occ).collects; }

const Debts::Fallen* Debts::fellOn(PersonId who) const {
  for (const Fallen& f : fallen)
    if (f.who == who) return &f;
  return nullptr;
}

const Debts::Round* Debts::roundOf(int collector) const {
  for (const Round& r : rounds)
    if (r.collector == collector) return &r;
  return nullptr;
}

const Debts::Round* Debts::visitTo(PersonId debtor) const {
  for (const Round& r : rounds)
    if (r.debtor == debtor && r.stage == Round::Talk) return &r;
  return nullptr;
}

std::string Debts::roundText(const Sim& sim, const Agent& collector) const {
  const Round* r = roundOf((int)collector.id);
  if (!r) return {};
  const std::string name = sim.families.person(r->debtor).name();
  const Debt* d = of(r->debtor);
  if (r->stage == Round::Seek) return "looking for " + name + (d ? util::fmt(", who is %.0f coins behind", std::ceil(d->overdue)) : std::string()) + (r->warrant ? ", with a warrant" : "");
  if (r->stage == Round::Talk) return r->warrant ? "showing " + name + " the warrant" : "asking " + name + " for what is owed";
  if (!r->goods.empty()) return "taking belongings of " + name + " to the town hall";
  return r->coin > 0 ? util::fmt("bringing %.0f coins from ", std::max(1.f, r->coin)) + name + " to the town hall" : "coming back from " + name + " with nothing";
}

std::string Debts::debtText(const Agent& a) const {
  static const char* const kFor[] = {" for a tool", " for materials", " from a bad month"};
  const Debt* d = of(a.person);
  if (!d) return {};
  return util::fmt("Owes the bank %.0f coins%s", std::ceil(d->left), kFor[d->purpose]) + (d->overdue > 0 ? util::fmt(", %.0f overdue", std::ceil(d->overdue)) : std::string());
}

// Every free collector gets the nearest debtor of the town who is behind.
void Debts::dispatch(Sim& sim) {
  const int day = sim.day(), h = sim.hour();
  std::vector<Debt*> late;
  for (Debt& d : debts) {
    if (d.overdue <= 0 || d.nextVisit > day || std::any_of(rounds.begin(), rounds.end(), [&](const Round& r) { return r.debtor == d.who; })) continue;
    if (needsWarrant(d) && !d.warrant && sim.contracts.proven(d.note)) {  // no note, no warrant
      int32_t since = sim.minute();
      const bool asked = sim.contracts.asked(Contracts::Warrant, d.who, &since);
      if (const Agent* a = agentOf(sim, d.who); a && !asked) sim.contracts.askWarrant(sim, d.who, a->settlement, d.note, d.left);
      if (sim.minute() - since < kForWarrant) continue;  // it takes too long: they go and ask for money once more
    }
    late.push_back(&d);
  }
  if (late.empty()) return;
  for (Agent& c : sim.agents) {
    if (late.empty()) return;
    if (!collects(sim, c) || !c.alive || c.fetching || c.moving || c.hallDay || c.inCombat || c.spell || c.travelPhase != 0 || c.busyUntil > sim.minute() || !sim.inShift(c, h) || sim.feuds.prisoner(c)) continue;
    size_t best = late.size();
    float bd = 1e30f;
    for (size_t i = 0; i < late.size(); ++i) {
      const Agent* a = agentOf(sim, late[i]->who);
      if (!a || a == &c || a->settlement != c.settlement || !reachable(sim, *a)) continue;
      if (const float d = dist2({a->x, a->y}, {c.x, c.y}); d < bd) bd = d, best = i;
    }
    if (best == late.size()) continue;
    Round r;
    r.collector = (int)c.id, r.collectorWas = c.person, r.debtor = late[best]->who, r.town = late[best]->town, r.began = sim.minute();
    c.fetching = true;
    if (needsWarrant(*late[best]) && sim.contracts.proven(late[best]->warrant)) r.warrant = late[best]->warrant, sim.contracts.carry(r.warrant, c.person);
    late.erase(late.begin() + (std::ptrdiff_t)best);
    rounds.push_back(r);
    walk(sim, rounds.back(), c);
  }
}

// To where the debtor is, or is going.
void Debts::walk(Sim& sim, Round& r, Agent& c) {
  const Agent* d = agentOf(sim, r.debtor);
  if (!d) return;
  const bool on = d->moving && !d->path.empty();
  int b = on ? d->moveBuilding : (d->room >= 0 ? d->locBuilding : -1);
  if (!hasRooms(sim, b) || (on && d->moveTo == LOC_plaza)) b = -1;
  c.errandAt = on ? d->path.back() : Vec2{d->x, d->y};
  c.errandAt.x += 1.1f;
  if (c.loc == LOC_errand) c.loc = LOC_none;
  c.busyUntil = sim.minute();
  sim.startMove(c, LOC_errand, b);
}

void Debts::bringBack(Sim& sim, Round& r, Agent& c) {
  r.stage = Round::Carry;
  const int hall = sim.townHall(c.settlement);
  if (hall < 0) return;
  if (c.loc == LOC_errand) c.loc = LOC_none;
  c.busyUntil = sim.minute();
  sim.startMove(c, LOC_errand, hall);
}

void Debts::collect(Sim& sim, Round& r, Agent& a) {
  Debt* d = find(a.person);
  if (!d || d->overdue <= 0) return;
  ++tally.visits, ++d->visits;
  const bool warrant = r.warrant && r.warrant == d->warrant;
  if (!warrant && d->visits >= rules.takesGoods) d->visits = rules.takesGoods - 1, ++tally.unwarranted;  // no more than asking for money
  const int visit = d->visits;
  d->nextVisit = sim.day() + rules.visitAgain;
  if (visit >= rules.callsIn) tally.called += visit == rules.callsIn, d->overdue = d->left;  // the bank has waited long enough, and wants all of it
  float due = d->overdue;
  auto take = [&](Agent& from, float most) {
    const float coin = std::clamp(most, 0.f, due);
    from.coin -= coin, r.coin += coin, due -= coin;
    tally.collected += coin;
    pay(*d, coin);
  };
  take(a, a.coin - rules.keeps);
  if (due > 0.01f)
    if (const PersonId with = sim.families.spouseOf(a.person))  // husband or wife helps out
      if (Agent* s = agentOf(sim, with); s && sim.families.person(with).home == sim.families.person(a.person).home) take(*s, (s->coin - rules.keeps) * 0.5f);
  if (due <= 0.01f || visit < rules.takesGoods) return;

  // ---- belongings: unsold wares and materials first, then things out of the house, and the tool of the trade last
  const float before = r.worth;
  float room = rules.sack;
  auto seize = [&](int res, float qty, float worth) {
    r.goods.push_back({res, qty});
    r.worth += worth, due -= worth, room -= worth;
  };
  std::sort(a.store.begin(), a.store.end(), [&](const Ware& x, const Ware& y) { return x.qty * sim.priceOf(a.settlement, x.res) > y.qty * sim.priceOf(a.settlement, y.res); });
  for (Ware& w : a.store) {
    const float price = sim.priceOf(a.settlement, w.res) * rules.wareWorth;
    if (due <= 0.01f || room <= 0.01f || w.qty * price < 0.05f) break;
    const float q = std::min({w.qty, due / price, room / price});
    w.qty -= q;
    seize(w.res, q, q * price);
  }
  const std::vector<int>& wants = sim.econ.wants();
  std::vector<std::pair<float, size_t>> things;
  for (size_t k = 0; k < wants.size() && k < a.wear.size(); ++k) {
    const ResourceDef& rd = sim.econ.def(wants[k]);
    if (rd.service || rd.larder > 0 || rd.lifeDays < 200.f || a.wear[k] == 0 || a.wear[k] == Agent::kNoUse) continue;
    things.push_back({sim.priceOf(a.settlement, a.secondHand && rd.second >= 0 ? rd.second : wants[k]) * rules.usedWorth * (float)a.wear[k] / 250.f, k});
  }
  std::sort(things.begin(), things.end(), std::greater<>());
  for (auto& [worth, k] : things) {
    if (due <= 0.01f || worth < 0.1f) break;
    if (worth > room) continue;
    seize(a.secondHand && sim.econ.def(wants[k]).second >= 0 ? sim.econ.def(wants[k]).second : wants[k], (float)a.wear[k] / 250.f, worth);
    a.wear[k] = 0;
    sim.world.settlements[a.settlement].demandToday[(size_t)wants[k]] += 1.f;
  }
  if (const int tool = sim.jobs.occ(a.occ).tool; tool >= 0 && due > 0.01f && room > 0.01f && a.toolWear < 0.9f) {
    seize(tool, 1.f - a.toolWear, sim.priceOf(a.settlement, tool) * rules.usedWorth * (1.f - a.toolWear));
    a.toolWear = 1.f;
  }
  if (const float worth = r.worth - before; worth > 0) {
    ++tally.seizures, tally.goodsWorth += worth;
    a.coin += std::max(0.f, worth - d->left);  // the collector gives change
    r.coin -= std::max(0.f, worth - d->left);
    pay(*d, worth);
  }
  if (due > 0.01f && visit >= rules.takesHome && mayFall(sim, a)) {
    putOut(sim, a);
    close(sim, (size_t)(d - debts.data()));
  }
}

// The bank gets the coin, and the market buys the goods from it for what the tills allow.
void Debts::deposit(Sim& sim, Round& r) {
  Planning::Vault& v = sim.planning.banks[(size_t)r.town];
  v.coin += r.coin;
  const Agent& c = sim.agents[(size_t)r.collector];
  Settlement& s = sim.world.settlements[c.settlement];
  for (const Ware& w : r.goods) s.marketStock[(size_t)w.res] += w.qty;
  const double paid = std::min((double)r.worth, std::max(0.0, s.marketCoin) * 0.25);
  s.marketCoin -= paid, v.coin += paid;
  r.coin = r.worth = 0;
  r.goods.clear();
}

void Debts::release(Sim& sim, Round& r) {
  deposit(sim, r);
  if (r.warrant) sim.contracts.putBack(r.warrant);
  Agent& c = sim.agents[(size_t)r.collector];
  if (c.person != r.collectorWas) return;
  if (c.moving && c.moveTo == LOC_errand) c.moving = false, c.path.clear(), c.pathIdx = 0, c.loc = LOC_none, c.activity = ACT_idle;
  if (c.loc == LOC_errand) c.loc = LOC_none, c.activity = ACT_idle;
  c.fetching = false;
}

void Debts::settleRounds(Sim& sim) {
  for (Round& r : rounds) release(sim, r);
  rounds.clear();
}

void Debts::minute(Sim& sim) {
  const int32_t m = sim.minute();
  if (m % 10 == 0 && sim.hour() < kLastCall && !debts.empty()) dispatch(sim);
  if (m % kBegEvery == 0) beg(sim);
  for (size_t i = 0; i < rounds.size();) {
    Round& r = rounds[i];
    Agent& c = sim.agents[(size_t)r.collector];
    if (!c.alive || c.person != r.collectorWas || m < r.began || m - r.began > kLongest) {  // or the clock was set
      release(sim, r);
      rounds.erase(rounds.begin() + (std::ptrdiff_t)i);
      continue;
    }
    if (!sim.onCall(c, sim.hour())) {  // on call they are paid anyway
      const float wage = sim.postWage(c);
      c.coin += wage, sim.world.settlements[c.settlement].treasury -= wage;
    }
    ++i;
    if (c.inCombat || c.spell || c.moving || (c.chatWith == 0 && c.chatUntil > m)) continue;  // or the player is talking to them
    Agent* d = agentOf(sim, r.debtor);
    if (r.stage == Round::Seek) {
      if (const Debt* owes = of(r.debtor); !d || !owes || d->settlement != c.settlement || r.tries >= kMostTries) {
        ++tally.notFound;
        if (Debt* o = find(r.debtor)) o->nextVisit = sim.day() + 1;
        bringBack(sim, r, c);
        continue;
      }
      const bool here = !d->moving && c.loc == LOC_errand && ((d->room >= 0 && c.locBuilding == d->locBuilding) || (d->room < 0 && dist2({c.x, c.y}, {d->x, d->y}) < kReach * kReach));
      if (here && reachable(sim, *d)) {
        r.stage = Round::Talk;
        r.until = m + kCallMinutes;
        for (Agent* a : {&c, d}) a->busyUntil = std::max(a->busyUntil, r.until), a->calledOn = r.until, a->chatUntil = r.until, a->activity = ACT_social, a->lying = false;
        c.chatWith = d->id, d->chatWith = c.id;
        d->listening = -1, d->seated = false;
        c.yaw = c.chatYaw = std::atan2(d->y - c.y, d->x - c.x);
        d->yaw = d->chatYaw = std::atan2(c.y - d->y, c.x - d->x);
      } else {
        const Vec2 there = c.errandAt;
        const int in = c.locBuilding;
        if (c.loc == LOC_errand && d->moving && !d->path.empty() && (in >= 0 ? d->moveBuilding == in : dist2(d->path.back(), there) < kReach * kReach)) continue;  // they were stopped for a talk on their way here
        ++r.tries;
        walk(sim, r, c);
      }
    } else if (r.stage == Round::Talk) {
      if (m < r.until) continue;
      if (d) collect(sim, r, *d);
      bringBack(sim, r, c);
    } else {
      const int hall = sim.townHall(c.settlement);
      if (hall >= 0 && !(c.loc == LOC_errand && c.locBuilding == hall)) {
        bringBack(sim, r, c);
        if (c.moving) continue;
      }
      release(sim, r);
      rounds.erase(rounds.begin() + (std::ptrdiff_t)--i);
    }
  }
}

// ============================================================ beggars

// Those who pass by, and have a little to spare, drop a coin now and then.
void Debts::beg(Sim& sim) {
  std::vector<std::vector<Agent*>> out(sim.world.settlements.size());
  bool any = false;
  for (Agent& a : sim.agents)
    if (a.alive && sim.jobs.occ(a.occ).begs && a.loc == LOC_work && !a.moving && a.room < 0) out[a.settlement].push_back(&a), any = true;
  if (!any) return;
  for (Agent& a : sim.agents) {
    if (!a.alive || a.room >= 0 || a.coin < rules.giveFrom || out[a.settlement].empty() || sim.jobs.occ(a.occ).begs || hashFloat((int)a.id, sim.minute(), 6153) >= rules.giveChance) continue;
    Agent* to = nullptr;
    float best = kEarshot * kEarshot;
    for (Agent* b : out[a.settlement])
      if (const float d = dist2({a.x, a.y}, {b->x, b->y}); d < best) best = d, to = b;
    if (!to || sim.grudges.refuses(a.person, to->person, Grudges::Alms)) continue;
    a.coin -= rules.gift, to->coin += rules.gift, to->earned += rules.gift;
    tally.alms += rules.gift;
  }
}
