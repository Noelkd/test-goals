#pragma once
// Mines, quarries and clay pits run out. (Gold has its own ground: sim/goldfields.h.)
//
// A <structure> with lasts="2400" holds about so many days of work for one pair of hands; every pit has its own number.
// A trade with digs="true" takes what it makes out of one of these, the first of its `site`: from the pit it works in, or, when that
// has no room, from the best one of the town. Without any it brings up nothing.
// Towards the end a pit gives less and less. The town has a new one dug before the last is empty, at its own expense and
// by its builders, and the old one stays behind in the hills, with nobody in it.
// Everything is counted at night. During the day the pits are only read, also from the worker threads.
#include <string>
#include <vector>

class Sim;
struct Agent;

// First guesses.
struct MineRules {
  float thin = 0.25f;    // of what there was, from which on a pit gives less
  float dregs = 0.4f;    // of a good day's work, that the last days bring
  float notice = 25;     // days before the end that a town asks for a new pit
};

class Mines {
 public:
  struct Pit {
    int building = -1, town = 0, site = 0;  // site: index into Jobs::sites
    float had = 0, left = 0;                // days of work
  };
  struct Tally {
    int spent = 0, opened = 0;
    double dug = 0;
  };

  void found(Sim& sim);                   // some have been worked for years when the story begins
  void night(Sim& sim);                   // before Sim::sellToMarket, which forgets how long everybody worked
  const Pit* of(const Sim& sim, const Agent& a) const;    // where they dig, or nullptr
  float grade(const Sim& sim, const Agent& a) const;      // what a day there brings, 1 being usual; 0: there is nothing left to dig
  float gradeOf(const Pit& p) const;
  bool anyFor(int town, int site) const;                  // has the town such a pit?
  std::string text(int building) const;                   // "Plenty left to dig"; empty for anything else

  MineRules rules;
  std::vector<Pit> pits;
  Tally tally;

 private:
  void survey(Sim& sim, bool worked);     // takes in the pits that are new
};
