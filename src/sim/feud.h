#pragma once
// What the noble houses do to each other: grudges, war over land and stores, prisoners and ransom, murder.
//
// Everything happens at night, on the main thread, after the lords have ruled (Nobility::night). The fighting between
// towns is reckoned, not acted out; the people in it are real agents, so the fallen are missed and prisoners sit in the
// manor of their captor.
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "core/rng.h"
#include "sim/family.h"

struct Agent;
class Sim;

class Feuds {
 public:
  enum class Aim : uint8_t { Land, Stores, Prisoner };
  struct Estate {                // land that pays the lord who holds it
    std::string name;            // "the river meadows"
    int home = 0, holder = 0;    // seats: the town it belongs to, and whoever has taken it
  };
  struct War {
    int attacker = 0, defender = 0;  // seats
    Aim aim = Aim::Land;
    int since = 0;               // day
    float score = 0;             // -100..100, above 0 the attacker is winning
  };
  struct Prisoner {
    PersonId person = kNoPerson;
    int home = 0, captor = 0;    // seats
    int since = 0;               // day
    double ransom = 0;
  };
  struct Plot {
    int by = 0, against = 0;     // seats
    PersonId killer = kNoPerson;
    int due = 0;                 // day
  };

  std::vector<Estate> estates;
  std::vector<War> wars;
  bool atWar(int seat) const {
    return std::any_of(wars.begin(), wars.end(), [&](const War& w) { return w.attacker == seat || w.defender == seat; });
  }
  std::vector<Prisoner> prisoners;
  std::vector<Plot> plots;       // secret: nothing in the game tells the player before the deed
  int slain = 0;                 // people lost to battles and murder since the world was made

  void found(Sim& sim);          // after Nobility::found
  void night(Sim& sim);

  const War* warOf(int seat) const;                // the war this seat is in, or null
  static int enemyOf(const War& w, int seat) { return w.attacker == seat ? w.defender : w.attacker; }
  const Prisoner* prisoner(const Agent& a) const;
  float grudge(int seat, int other) const;         // 0..100
  void offend(int seat, int other, float much);    // seat thinks worse of other
  int landHeld(int seat) const;
  float power(const Sim& sim, int seat) const;     // what a town can put in the field
  std::string aimText(const Sim& sim, const War& w) const;  // "for the river meadows"

  // The steps of a feud. night() decides when; tests and the game may take them directly.
  bool declare(Sim& sim, int attacker, int defender, Aim aim);
  void battle(Sim& sim, War& w);
  void capture(Sim& sim, int agent, int captor);
  void release(Sim& sim, int agent);               // they go home, or their place does if they are dead
  bool playerPaysRansom(Sim& sim, int agent);
  void murder(Sim& sim, const Plot& p);            // carries a plot out, for better or worse

  void crownAndPeoples(Sim& sim);                  // war and peace with orcs, goblins and dwarves

 private:
  friend class Nobility;
  void makePeace(Sim& sim, size_t war, const std::string& how);
  void win(Sim& sim, size_t war, bool attackerWon);
  void settleRansoms(Sim& sim);
  void rents(Sim& sim);
  void quarrel(Sim& sim);
  void scheme(Sim& sim);
  void considerWar(Sim& sim);
  int claimOf(const War& w) const;                 // the estate the attacker is after, or -1
  void move(Sim& sim, Agent& a, int seat);         // to live in the manor of another town, from tonight
  void tellBoth(Sim& sim, int a, int b, int level, const std::string& text);
  void kill(Sim& sim, Agent& a);
  Rng dice(const Sim& sim, int salt, int a = 0, int b = 0) const;

  std::vector<float> grudge_;    // [seat * seats + other]
  std::vector<int> truce_;       // the same: last day of it
  std::vector<int> lastPlot_;    // per seat
  size_t n_ = 0;
};
