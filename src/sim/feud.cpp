#include "sim/feud.h"

#include <algorithm>
#include <cmath>

#include "core/util.h"
#include "sim/sim.h"

namespace {
// First guesses, meant to be tuned by playing. The costs are in assets/nobility/houses.xml.
constexpr float kWon = 60.f;            // the score that ends a war
constexpr int kPlotEvery = 40;          // days between two plots of the same lord
constexpr float kPlotGrudge = 45.f;     // hatred enough for murder
constexpr int kHeldLong = 45;           // days after which a captor tires of an unpaid prisoner
constexpr float kFoodRent = 0.05f;      // part of a day's harvest an estate brings to a foreign holder
constexpr double kPlunderGoods = 0.12, kPlunderCoffer = 0.2;
constexpr int kPeopleWar = 18;          // days after which any war with another people ends
constexpr float kKnight = 5.f;          // a knight is worth this many soldiers
}  // namespace

Rng Feuds::dice(const Sim& sim, int salt, int a, int b) const { return Rng::fromSeed(hash2(sim.day(), a * 64 + b, sim.world.params.seed), 7000u + (uint32_t)salt); }

void Feuds::found(Sim& sim) {
  estates.clear(), wars.clear(), prisoners.clear(), plots.clear();
  slain = 0;
  n_ = sim.nobility.seats.size();
  grudge_.assign(n_ * n_, 0.f);
  truce_.assign(n_ * n_, -1);
  lastPlot_.assign(n_, 0);
  static const char* kLand[] = {"the river meadows", "the mill lands", "the high pasture", "the long acre", "the old forest", "the abbey fields", "the south hills", "the salt road"};
  for (size_t s = 0; s < n_; ++s)
    for (size_t k = 0; k < 3; ++k) {
      const size_t pick = (hash64(sim.world.params.seed + s * 17u) + k * 3u) % 8u;  // 3 and 8 share no factor: no two alike
      estates.push_back({std::string(kLand[pick]) + " of " + sim.world.settlements[s].name, (int)s, (int)s});
    }
  for (size_t a = 0; a < n_; ++a)
    for (size_t b = 0; b < n_; ++b)
      if (a != b) grudge_[a * n_ + b] = 20.f * hashFloat((int)std::min(a, b), (int)std::max(a, b), sim.world.params.seed + 71u);
}

// ============================================================ who thinks what of whom

const Feuds::War* Feuds::warOf(int seat) const {
  for (const War& w : wars)
    if (w.attacker == seat || w.defender == seat) return &w;
  return nullptr;
}

const Feuds::Prisoner* Feuds::prisoner(const Agent& a) const {
  for (const Prisoner& p : prisoners)
    if (p.person == a.person) return &p;
  return nullptr;
}

float Feuds::grudge(int seat, int other) const {
  return seat >= 0 && other >= 0 && (size_t)seat < n_ && (size_t)other < n_ ? grudge_[(size_t)seat * n_ + (size_t)other] : 0.f;
}

void Feuds::offend(int seat, int other, float much) {
  if (seat == other || seat < 0 || other < 0 || (size_t)seat >= n_ || (size_t)other >= n_) return;
  float& g = grudge_[(size_t)seat * n_ + (size_t)other];
  g = std::clamp(g + much, 0.f, 100.f);
}

int Feuds::landHeld(int seat) const {
  return (int)std::count_if(estates.begin(), estates.end(), [&](const Estate& e) { return e.holder == seat; });
}

float Feuds::power(const Sim& sim, int seat) const {
  if (seat < 0 || (size_t)seat >= n_) return 0.f;
  const int army = sim.jobs.index("army"), knight = sim.jobs.occIndex("house_knight");
  float men = 0;
  for (const Agent& a : sim.agents)
    if (a.alive && a.settlement == seat) {
      if ((int)a.occ == knight) men += kKnight * sim.arms.worth(sim, a) * a.health / 100.f;
      else if ((int)a.job == army) men += sim.arms.worth(sim, a) * a.health / 100.f;
    }
  const Nobility::Seat& s = sim.nobility.seats[(size_t)seat];
  const float lead = sim.nobility.governs(seat) ? 0.85f + 0.3f * sim.nobility.character(sim, (uint32_t)s.ruler).valour : (s.playerRules ? 1.f : 0.75f);
  const float paid = s.coffer >= sim.nobility.rules.warCost * sim.world.settlements[(size_t)seat].population ? 1.f : 0.6f;
  return men * lead * paid * (0.6f + 0.4f * s.loyalty / 100.f);
}

int Feuds::claimOf(const War& w) const {
  // their own land first, then the enemy's
  for (int own = 1; own >= 0; --own)
    for (size_t i = 0; i < estates.size(); ++i)
      if (estates[i].holder == w.defender && (estates[i].home == w.attacker) == (own == 1)) return (int)i;
  return -1;
}

std::string Feuds::aimText(const Sim& sim, const War& w) const {
  if (w.aim == Aim::Prisoner) return "to free their kin from " + sim.nobility.manorName(w.defender);
  const int e = w.aim == Aim::Land ? claimOf(w) : -1;
  return e >= 0 ? "for " + estates[(size_t)e].name : "for the stores of " + sim.world.settlements[(size_t)w.defender].name;
}

void Feuds::tellBoth(Sim& sim, int a, int b, int level, const std::string& text) {
  sim.nobility.tell(sim, a, level, text);
  if (b != a) sim.nobility.tell(sim, b, level, text);
}

void Feuds::kill(Sim& sim, Agent& a) {
  if (!a.alive) return;
  sim.killAgent(a);
  ++slain;
}

// ============================================================ war

bool Feuds::declare(Sim& sim, int attacker, int defender, Aim aim) {
  if (attacker == defender || attacker < 0 || defender < 0 || (size_t)attacker >= n_ || (size_t)defender >= n_) return false;
  if (warOf(attacker) || warOf(defender) || truce_[(size_t)attacker * n_ + (size_t)defender] >= sim.day()) return false;
  if (!sim.nobility.governs(attacker) && !sim.nobility.seats[(size_t)attacker].playerRules) return false;
  War w{attacker, defender, aim, sim.day(), 0.f};
  if (aim == Aim::Land && claimOf(w) < 0) w.aim = Aim::Stores;
  wars.push_back(w);
  offend(defender, attacker, 25.f);
  tellBoth(sim, attacker, defender, 2,
           sim.nobility.lordName(sim, attacker) + " declared war on " + sim.world.settlements[(size_t)defender].name + " " + aimText(sim, w) + ".");
  return true;
}

void Feuds::battle(Sim& sim, War& w) {
  Rng rng = dice(sim, 1, w.attacker, w.defender);
  const float pa = power(sim, w.attacker) * rng.range(0.7f, 1.3f), pd = power(sim, w.defender) * 1.15f * rng.range(0.7f, 1.3f);
  const float edge = (pa - pd) / std::max(1.f, pa + pd);  // -1..1
  const bool won = edge > 0;
  const int winner = won ? w.attacker : w.defender, loser = won ? w.defender : w.attacker;
  w.score = std::clamp(w.score + std::copysign(std::clamp(std::fabs(edge) * 130.f, 8.f, 40.f), edge), -100.f, 100.f);

  // ---- the fallen and the wounded
  const int army = sim.jobs.index("army"), knight = sim.jobs.occIndex("house_knight");
  int dead = 0;
  for (int side : {winner, loser}) {
    std::vector<int> men;
    for (const Agent& a : sim.agents)
      if (a.alive && a.settlement == side && !a.inCombat && ((int)a.job == army || (int)a.occ == knight)) men.push_back((int)a.id);
    if (men.empty()) continue;
    if (rng.chance(side == loser ? 0.5f : 0.2f)) {
      Agent& hit = sim.agents[(size_t)men[rng.next() % men.size()]];
      if (sim.arms.protects(sim, hit) > 0.f && rng.chance(sim.arms.rules.saved)) hit.health = std::min(hit.health, 45.f);
      else kill(sim, hit), ++dead;
    }
    for (int id : men)
      if (rng.chance(side == loser ? 0.15f : 0.07f)) sim.agents[(size_t)id].health = std::min(sim.agents[(size_t)id].health, 45.f);
  }
  const Nobility& nob = sim.nobility;
  const std::string& wt = sim.world.settlements[(size_t)winner].name;
  const std::string& lt = sim.world.settlements[(size_t)loser].name;
  tellBoth(sim, winner, loser, 1, wt + " beat " + lt + " in the field. " + (dead == 0 ? "Nobody was killed." : (dead == 1 ? "One fell." : "Two fell.")));

  // ---- a noble who rode out may not ride home
  if (std::fabs(edge) < 0.08f || !rng.chance(0.35f)) return;
  int taken = -1;
  if (nob.governs(loser) && rng.chance(0.6f * nob.character(sim, (uint32_t)nob.rulerOf(loser)).valour)) taken = nob.rulerOf(loser);
  for (const Agent& a : sim.agents) {
    if (taken >= 0) break;
    if (a.alive && a.settlement == loser && nob.isNoble(a) && nob.seatOf((int)a.id) < 0 && !prisoner(a) && a.travelPhase == 0) taken = (int)a.id;
  }
  if (taken >= 0) capture(sim, taken, winner);
}

void Feuds::makePeace(Sim& sim, size_t war, const std::string& how) {
  const War w = wars[war];
  wars.erase(wars.begin() + (std::ptrdiff_t)war);
  const int until = sim.day() + sim.nobility.rules.truceDays;
  truce_[(size_t)w.attacker * n_ + (size_t)w.defender] = truce_[(size_t)w.defender * n_ + (size_t)w.attacker] = until;
  tellBoth(sim, w.attacker, w.defender, 2, how);
}

void Feuds::win(Sim& sim, size_t war, bool attackerWon) {
  const War w = wars[war];
  const int a = w.attacker, d = w.defender;
  Settlement &at = sim.world.settlements[(size_t)a], &dt = sim.world.settlements[(size_t)d];
  Nobility::Seat &as = sim.nobility.seats[(size_t)a], &ds = sim.nobility.seats[(size_t)d];
  std::string text;
  if (!attackerWon) {
    const double amends = as.coffer * kPlunderCoffer;
    as.coffer -= amends, ds.coffer += amends;
    as.loyalty = std::max(0.f, as.loyalty - 8.f);
    ds.loyalty = std::min(100.f, ds.loyalty + 8.f);
    text = util::fmt("%s held out against %s, which must pay %.0f coins for peace.", dt.name.c_str(), at.name.c_str(), amends);
  } else {
    as.loyalty = std::min(100.f, as.loyalty + 6.f);
    ds.loyalty = std::max(0.f, ds.loyalty - 8.f);
    offend(d, a, 15.f);
    const int e = w.aim == Aim::Land ? claimOf(w) : -1;
    if (w.aim == Aim::Prisoner) {
      std::vector<int> kin;
      for (const Prisoner& p : prisoners)
        if (p.home == a && p.captor == d) kin.push_back(sim.families.person(p.person).agent);
      for (int k : kin) release(sim, k);
      text = at.name + " won the war against " + dt.name + ", and the prisoners are free.";
    } else if (e >= 0) {
      Estate& land = estates[(size_t)e];
      land.holder = a;
      text = at.name + " won the war against " + dt.name + " and " + (land.home == a ? "took back " : "now holds ") + land.name + ".";
    } else {
      double worth = 0;
      for (int r = 0; r < sim.econ.count(); ++r) {
        if (sim.econ.def(r).service) continue;
        const float q = dt.marketStock[(size_t)r] * (float)kPlunderGoods;
        dt.marketStock[(size_t)r] -= q;
        at.marketStock[(size_t)r] += q;
        worth += (double)q * sim.econ.def(r).price;
      }
      const double coin = ds.coffer * kPlunderCoffer;
      ds.coffer -= coin, as.coffer += coin;
      text = util::fmt("%s won the war against %s and carried off goods and coin worth %.0f.", at.name.c_str(), dt.name.c_str(), worth + coin);
    }
  }
  makePeace(sim, war, text);
}

// ============================================================ prisoners

void Feuds::move(Sim& sim, Agent& a, int seat) {
  Settlement &from = sim.world.settlements[a.settlement], &to = sim.world.settlements[(size_t)seat];
  from.occCounts[a.occ]--, to.occCounts[a.occ]++;
  from.jobCounts[a.job]--, to.jobCounts[a.job]++;
  a.settlement = (uint8_t)seat;
  const Person& p = sim.families.person(a.person);
  const int manor = sim.nobility.houses[(size_t)seat].manor;
  a.homeB = p.town == seat && p.home >= 0 ? p.home : manor;  // their family keeps their place at home
  a.workB = manor;
  if (!a.alive) return;
  a.moving = false;
  a.path.clear();
  a.pathIdx = 0;
  a.moveTo = LOC_none, a.moveBuilding = -1;
  a.chatUntil = 0, a.chatWith = 0;
  int others = 0;
  for (const Agent& o : sim.agents) others += o.alive && o.id != a.id && o.homeB == a.homeB;
  a.homeSlot = (uint8_t)std::min(255, others);
  a.loc = LOC_home, a.locBuilding = a.homeB;
  a.room = -1, a.lying = false;
  const Building& m = sim.world.buildings[(size_t)a.homeB];
  a.x = m.doorX, a.y = m.doorY;
  sim.placeIndoors(a);
}

void Feuds::capture(Sim& sim, int agent, int captor) {
  Agent& a = sim.agents[(size_t)agent];
  Nobility& nob = sim.nobility;
  const int home = a.settlement;
  if (!a.alive || prisoner(a) || home == captor || !nob.isNoble(a) || a.inCombat || a.travelPhase != 0) return;
  if (nob.houses[(size_t)captor].manor < 0 || nob.houses[(size_t)home].manor < 0) return;
  const std::string who = nob.styled(sim, a);
  const bool lord = nob.rulerOf(home) == agent;
  Prisoner p{a.person, home, captor, sim.day(), (double)(lord ? nob.rules.ransomLord : nob.rules.ransomNoble) * sim.world.settlements[(size_t)home].population};
  if (lord) nob.seats[(size_t)home].captive = true;
  move(sim, a, captor);
  prisoners.push_back(p);
  offend(home, captor, 15.f);
  nob.gather(sim);
  tellBoth(sim, home, captor, 2, util::fmt("%s of %s was taken prisoner. %s asks %.0f coins.", who.c_str(), sim.world.settlements[(size_t)home].name.c_str(), sim.world.settlements[(size_t)captor].name.c_str(), p.ransom));
}

void Feuds::release(Sim& sim, int agent) {
  for (size_t i = 0; i < prisoners.size(); ++i) {
    Agent& a = sim.agents[(size_t)agent];
    if (prisoners[i].person != a.person) continue;
    const int home = prisoners[i].home;
    prisoners.erase(prisoners.begin() + (std::ptrdiff_t)i);
    if (sim.nobility.rulerOf(home) == agent) sim.nobility.seats[(size_t)home].captive = false;
    move(sim, a, home);
    if (a.alive) sim.makeBeds(a.homeB);
    sim.nobility.gather(sim);
    return;
  }
}

bool Feuds::playerPaysRansom(Sim& sim, int agent) {
  const Prisoner* held = prisoner(sim.agents[(size_t)agent]);
  if (!held || !sim.agents[(size_t)agent].alive || sim.player.coin < held->ransom) return false;
  const Prisoner p = *held;
  sim.player.coin -= (float)p.ransom;
  sim.nobility.seats[(size_t)p.captor].coffer += p.ransom;
  sim.nobility.seats[(size_t)p.home].favour = 100.f;
  release(sim, agent);
  tellBoth(sim, p.home, p.captor, 0, "A traveller paid the ransom of " + sim.nobility.styled(sim, sim.agents[(size_t)agent]) + ".");
  return true;
}

void Feuds::settleRansoms(Sim& sim) {
  Nobility& nob = sim.nobility;
  const std::vector<Prisoner> held = prisoners;  // the list changes as they leave
  for (const Prisoner& p : held) {
    const int agent = sim.families.person(p.person).agent;  // the dead have been let go by now (Sim::vacate)
    if (agent < 0) continue;
    Agent& a = sim.agents[(size_t)agent];
    if (!a.alive) {
      release(sim, agent);
      continue;
    }
    Nobility::Seat &home = nob.seats[(size_t)p.home], &captor = nob.seats[(size_t)p.captor];
    const double board = std::min<double>(nob.rules.upkeep, captor.coffer);
    captor.coffer -= board;
    a.coin += (float)board;
    Rng rng = dice(sim, 2, agent % 64, p.captor);
    const std::string who = nob.styled(sim, a);
    const int days = sim.day() - p.since;
    // whoever minds the seat wants their lord back; a greedy lord thinks longer about a cousin
    const float keen = nob.governs(p.home) ? 0.35f - 0.25f * nob.character(sim, (uint32_t)home.ruler).greed : 0.35f;
    if (days >= 3 && home.coffer >= p.ransom * 1.1 && rng.chance(keen)) {
      home.coffer -= p.ransom, captor.coffer += p.ransom;
      release(sim, agent);
      tellBoth(sim, p.home, p.captor, 1, util::fmt("%s is home again. The ransom was %.0f coins.", who.c_str(), p.ransom));
    } else if (days >= kHeldLong && nob.governs(p.captor)) {
      const Agent& jailer = sim.agents[(size_t)captor.ruler];
      const float mercy = nob.character(sim, jailer.id).mercy;
      if (mercy > 0.5f) {
        release(sim, agent);
        offend(p.home, p.captor, -20.f);
        tellBoth(sim, p.home, p.captor, 0, nob.styled(sim, jailer) + " let " + who + " go without a ransom.");
      } else if (mercy < 0.2f && grudge(p.captor, p.home) > 40.f) {
        tellBoth(sim, p.home, p.captor, 2, nob.styled(sim, jailer) + " had " + who + " put to death. No ransom had come.");
        kill(sim, a);
        release(sim, agent);
        offend(p.home, p.captor, 40.f);
      }
    }
  }
}

// ============================================================ murder

void Feuds::murder(Sim& sim, const Plot& p) {
  Nobility& nob = sim.nobility;
  const Person& killer = sim.families.person(p.killer);
  const int target = nob.rulerOf(p.against);
  if (!killer.alive() || killer.agent < 0 || !sim.agents[(size_t)killer.agent].alive || target < 0 || !nob.governs(p.against) || sim.agents[(size_t)target].inCombat) return;
  Rng rng = dice(sim, 3, p.by, p.against);
  Agent& victim = sim.agents[(size_t)target];
  const Settlement& town = sim.world.settlements[(size_t)p.against];
  const std::string who = nob.styled(sim, victim) + " of " + town.name;
  const bool done = rng.chance(0.65f - 0.004f * town.safety);
  const bool known = rng.chance(done ? 0.35f : 0.7f);
  const std::string sender = nob.rulerOf(p.by) >= 0 ? nob.styled(sim, sim.agents[(size_t)nob.rulerOf(p.by)]) : "House " + nob.houses[(size_t)p.by].name;
  std::string text = done ? who + " was murdered in the night." : "Somebody tried to murder " + who + ", and failed.";
  text += known ? " The knife was sent by " + sender + "." : " Nobody knows who sent the knife.";
  if (done) kill(sim, victim);
  if (known) {
    offend(p.against, p.by, done ? 60.f : 40.f);
    nob.seats[(size_t)p.by].loyalty = std::max(0.f, nob.seats[(size_t)p.by].loyalty - 12.f);
    tellBoth(sim, p.against, p.by, 2, text);
  } else {
    nob.tell(sim, p.against, 2, text);
  }
}

void Feuds::scheme(Sim& sim) {
  const std::vector<Plot> old = std::move(plots);
  plots.clear();
  for (const Plot& p : old) {
    if (p.due > sim.day()) plots.push_back(p);
    else murder(sim, p);
  }
  Nobility& nob = sim.nobility;
  const int trade = sim.jobs.occIndex("assassin");
  for (size_t i = 0; i < n_; ++i) {
    if (!nob.governs((int)i) || sim.day() - lastPlot_[i] < kPlotEvery) continue;
    const Nobility::Character c = nob.character(sim, (uint32_t)nob.seats[i].ruler);
    if (c.mercy > 0.45f) continue;  // not a thing they would do
    int foe = -1;
    for (size_t j = 0; j < n_; ++j)
      if (j != i && nob.governs((int)j) && grudge((int)i, (int)j) > kPlotGrudge && (foe < 0 || grudge((int)i, (int)j) > grudge((int)i, foe))) foe = (int)j;
    const double fee = 2.0 * sim.world.settlements[i].population;
    Rng rng = dice(sim, 4, (int)i);
    if (foe < 0 || nob.seats[i].coffer < 3.0 * fee || !rng.chance(0.06f * (1.f - c.mercy))) continue;
    std::vector<int> hands;
    for (const Agent& a : sim.agents)
      if (a.alive && (int)a.occ == trade) hands.push_back((int)a.id);
    if (hands.empty()) continue;  // nobody to do it
    const int killer = hands[rng.next() % hands.size()];
    nob.seats[i].coffer -= fee;
    sim.agents[(size_t)killer].coin += (float)fee;
    lastPlot_[i] = sim.day();
    plots.push_back({(int)i, foe, sim.agents[(size_t)killer].person, sim.day() + 3 + (int)(rng.next() % 5u)});
  }
}

// ============================================================ the night

// Land that was taken pays its new lord, in coin and in corn.
void Feuds::rents(Sim& sim) {
  Nobility& nob = sim.nobility;
  for (const Estate& e : estates) {
    if (e.holder == e.home) continue;
    Nobility::Seat& home = nob.seats[(size_t)e.home];
    const double rent = std::min(home.coffer, home.taxed * nob.rules.houseShare * 0.25);
    home.coffer -= rent;
    nob.seats[(size_t)e.holder].coffer += rent;
    Settlement &from = sim.world.settlements[(size_t)e.home], &to = sim.world.settlements[(size_t)e.holder];
    double stock = 0;
    for (int f : sim.econ.foods()) stock += (double)from.marketStock[(size_t)f] * sim.econ.def(f).nutrition;
    if (stock <= 0 || sim.foodDays(e.home) < 10.f) continue;  // nobody can collect from the starving
    const float part = (float)std::min(0.05, from.foodProducedToday * kFoodRent / stock);
    for (int f : sim.econ.foods()) {
      const float q = from.marketStock[(size_t)f] * part;
      from.marketStock[(size_t)f] -= q;
      to.marketStock[(size_t)f] += q;
    }
  }
}

// Neighbours give each other reasons.
void Feuds::quarrel(Sim& sim) {
  Nobility& nob = sim.nobility;
  for (size_t i = 0; i < n_; ++i)
    for (size_t j = 0; j < n_; ++j) {
      if (i == j) continue;
      float& g = grudge_[i * n_ + j];
      g *= 0.992f;
      const auto held = std::count_if(estates.begin(), estates.end(), [&](const Estate& e) { return e.home == (int)i && e.holder == (int)j; });
      g = std::min(100.f, g + 0.6f * (float)held);
      if (i > j) continue;
      const Vec2 a = sim.world.settlements[i].center, b = sim.world.settlements[j].center;
      const float far = std::hypot(a.x - b.x, a.y - b.y) / std::max(1.f, (float)sim.world.S * sim.world.cell);  // of the island's width
      Rng rng = dice(sim, 5, (int)i, (int)j);
      if (warOf((int)i) || warOf((int)j) || !rng.chance(0.02f * std::clamp(1.2f - 1.5f * far, 0.1f, 1.f))) continue;
      static const char* kOver[] = {"a toll on the road", "stolen cattle", "an insult at a wedding", "a mill stream", "poached deer", "an unpaid debt"};
      offend((int)i, (int)j, rng.range(12.f, 30.f));
      offend((int)j, (int)i, rng.range(12.f, 30.f));
      tellBoth(sim, (int)i, (int)j, 0, "House " + nob.houses[i].name + " and House " + nob.houses[j].name + " fell out over " + kOver[rng.next() % 6u] + ".");
    }
}

void Feuds::considerWar(Sim& sim) {
  Nobility& nob = sim.nobility;
  const int day = sim.day();
  for (size_t i = 0; i < n_; ++i) {
    const Nobility::Seat& s = nob.seats[i];
    const int pop = sim.world.settlements[i].population;
    if (!nob.governs((int)i) || warOf((int)i) || s.loyalty < 38.f || s.coffer < (double)nob.rules.warFund * pop) continue;
    const Nobility::Character c = nob.character(sim, (uint32_t)s.ruler);
    const float mine = power(sim, (int)i);
    Rng rng = dice(sim, 6, (int)i);
    int foe = -1;
    float best = 0;
    bool kin = false;
    for (size_t j = 0; j < n_; ++j) {
      if (j == i || warOf((int)j) || truce_[i * n_ + j] >= day) continue;
      const bool holds = std::any_of(prisoners.begin(), prisoners.end(), [&](const Prisoner& p) { return p.home == (int)i && p.captor == (int)j; });
      const float want = grudge((int)i, (int)j) + 20.f * c.greed + 25.f * c.valour - 15.f * c.mercy + (holds ? 25.f : 0.f);
      if (mine < power(sim, (int)j) * (1.1f - 0.5f * c.valour)) continue;  // only the bold attack the stronger
      if (want > best) best = want, foe = (int)j, kin = holds;
    }
    if (foe < 0 || !rng.chance(std::clamp((best - 40.f) / 60.f, 0.f, 1.f) * 0.12f)) continue;
    const bool hungry = sim.foodDays((int)i) < 20.f;
    declare(sim, (int)i, foe, kin ? Aim::Prisoner : (hungry || (landHeld((int)i) >= 5 && c.greed > 0.5f) ? Aim::Stores : Aim::Land));
  }
}

// The crown speaks for all humans. While nobody wears it, wars come and go as people's tempers do (Diplomacy).
void Feuds::crownAndPeoples(Sim& sim) {
  Nobility& nob = sim.nobility;
  int crown = -1;
  for (const Settlement& t : sim.world.settlements)
    if (t.isCity) crown = t.id;
  Diplomacy& world = sim.diplomacy;
  world.humansDecide = nob.governs(crown);
  if (!world.humansDecide) return;
  Nobility::Seat& s = nob.seats[(size_t)crown];
  const Agent& king = sim.agents[(size_t)s.ruler];
  const Nobility::Character c = nob.character(sim, king.id);
  const std::string who = nob.styled(sim, king);
  const double cost = 0.5 * nob.rules.warCost * sim.world.settlements[(size_t)crown].population;
  for (uint8_t folk = FK_dwarf; folk < FK_COUNT; ++folk) {
    const int days = (sim.minute() - world.since(FK_human, folk)) / Sim::kMinutesPerDay;
    Rng rng = dice(sim, 8, folk);
    if (world.atWar(FK_human, folk)) {
      const bool broke = s.coffer < cost;
      if (!broke) {  // the men on the walls of every town
        s.coffer -= cost;
        sim.world.settlements[(size_t)crown].treasury += cost;
      }
      // a merciful ruler ends it early, a bold one sees it through, and nobody fights for ever
      const bool tired = days >= 5 && rng.chance(0.08f + 0.2f * c.mercy - 0.06f * c.valour + (broke ? 0.2f : 0.f));
      if (!tired && days < kPeopleWar) continue;
      world.makePeace(FK_human, folk, sim.minute());
      nob.tell(sim, crown, 0, who + " made peace with the " + folkName(folk) + ".");
    } else {
      const float g = world.grudge(FK_human, folk), want = g + 25.f * c.valour + 10.f * c.greed - 25.f * c.mercy;
      const bool busy = warOf(crown) != nullptr;  // one war is enough, unless the other is forced on them
      if (days < 10 || (g < 95.f && (busy || s.coffer < 10.0 * cost)) || want < 75.f || !rng.chance(0.2f)) continue;
      const auto wrongs = std::count_if(world.incidents().begin(), world.incidents().end(), [&](const Incident& i) { return i.by == folk && i.against == FK_human; });
      world.declareWar(FK_human, folk, sim.minute(), wrongs > 0 ? who + " will not suffer their raids any longer." : who + " calls the towns to arms.");
      nob.tell(sim, crown, 1, who + " declared war on the " + folkName(folk) + ".");
    }
  }
}

void Feuds::night(Sim& sim) {
  if (n_ == 0 || !sim.nobility.rules.wars) return;
  Nobility& nob = sim.nobility;
  const int day = sim.day();
  rents(sim);
  settleRansoms(sim);
  scheme(sim);
  quarrel(sim);
  const int army = sim.jobs.index("army"), knight = sim.jobs.occIndex("house_knight");
  for (size_t k = 0; k < wars.size();) {
    War& w = wars[k];
    // ---- the men are paid for every day in the field
    for (int side : {w.attacker, w.defender}) {
      Nobility::Seat& s = nob.seats[(size_t)side];
      std::vector<int> men;
      for (const Agent& a : sim.agents)
        if (a.alive && a.settlement == side && ((int)a.job == army || (int)a.occ == knight)) men.push_back((int)a.id);
      const double pay = men.empty() ? 0 : std::min(s.coffer, (double)nob.rules.warCost * sim.world.settlements[(size_t)side].population);
      s.coffer -= pay;
      for (int m : men) sim.agents[(size_t)m].coin += (float)(pay / (double)men.size());
      s.loyalty = std::max(0.f, s.loyalty - 0.7f);  // nobody likes a war for long
    }
    const int days = day - w.since;
    if (days > 0 && days % nob.rules.battleEvery == 0) battle(sim, w);
    if (std::fabs(w.score) >= kWon) {
      win(sim, k, w.score > 0);
      continue;
    }
    // ---- others may end it
    int crown = -1;
    for (const Settlement& t : sim.world.settlements)
      if (t.isCity) crown = t.id;
    const std::string& a = sim.world.settlements[(size_t)w.attacker].name;
    const std::string& d = sim.world.settlements[(size_t)w.defender].name;
    if (days >= 9 && crown != w.attacker && crown != w.defender && nob.governs(crown)) {
      const Agent& king = sim.agents[(size_t)nob.rulerOf(crown)];
      if (dice(sim, 7, (int)k).chance(0.1f * nob.character(sim, king.id).mercy)) {
        makePeace(sim, k, nob.styled(sim, king) + " ordered " + a + " and " + d + " to make peace.");
        continue;
      }
    }
    if (days >= nob.rules.warDays) {
      makePeace(sim, k, a + " and " + d + " are tired of war and made peace. Nothing was won.");
      continue;
    }
    ++k;
  }
  considerWar(sim);
  crownAndPeoples(sim);
}
