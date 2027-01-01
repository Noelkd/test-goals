#pragma once
// What soldiers, the watch and knights wear.
//
// An occupation with wears="armour:180" in assets/jobs is on duty in it, and it lasts so many days of service. It is kept in
// Agent::wear like everything else people own, so it lies in their chest at night. When it is worn out they buy another from the
// market: out of their own purse as far as it goes, and the town's chest pays the rest (for a knight, the coffer of the house pays all
// of it). A town that is short of coin lets them wait, and then they stand there without.
// Whoever leaves the service, or dies, leaves theirs in the armoury of the town, and the next recruit gets it.
//
// Archers are soldiers with bows="..." as their tool: bows, arrows and strings are used up in the way of every other tool and material.
// night() runs on the main thread. The rest only reads, and may be called from anywhere.
#include <cstdint>
#include <vector>

class Sim;
struct Agent;

// First guesses.
struct ArmsRules {
  float keeps = 10;          // coins that a soldier does not spend on it
  float reserve = 0.5f;      // coins for each inhabitant, below which the chest pays for none
  float iron = 0.35f, soft = 0.25f;     // share of a blow that it takes away: iron, and quilted linen
  float mail = 0.25f, bow = 0.2f;       // what armour, and a sound bow, add to a soldier's worth in battle
  float saved = 0.4f;        // of those who would have fallen, armour saves so many
};

class Arms {
 public:
  struct Piece {
    int res = -1;
    uint8_t wear = 0;        // as in Agent::wear
  };
  struct Tally {
    int bought = 0, issued = 0, wornOut = 0;  // issued: out of the armoury
    double own = 0, town = 0;                 // coin: theirs, and the town's or the house's
    int without = 0;                          // last night
  };

  void found(Sim& sim);      // everybody starts part-way through the life of theirs
  void night(Sim& sim);      // before Sales::retail, which writes down what was sold
  void handIn(Sim& sim, Agent& a);            // they leave the service
  bool dressed(const Sim& sim, const Agent& a) const;      // wears all that the post asks for; true for posts that ask for nothing
  float protects(const Sim& sim, const Agent& a) const;    // share of a blow that the armour they own takes away
  float worth(const Sim& sim, const Agent& a) const;       // in battle, 1 being somebody with a sword and no armour
  static bool duty(const Sim& sim, const Agent& a, int want);  // belongs to the post, and not to them

  ArmsRules rules;
  std::vector<std::vector<Piece>> racks;      // by town
  Tally tally;

 private:
  bool issue(Sim& sim, Agent& a, int res, int want);
  bool buy(Sim& sim, Agent& a, int res, int want);
};
