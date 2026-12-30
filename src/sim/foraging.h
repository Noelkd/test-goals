#pragma once
// Food from the woods, the hedges and the shore for those who cannot buy any. What grows wild, and when, is written down
// with the wares in assets/economy/economy.xml (plants="..."). The fruiterers pick the same plants for the market: that
// is ordinary work, a set of tasks in assets/jobs/16_grocers.xml.
#include <cstdint>
#include <string>
#include <vector>

#include "sim/family.h"

class Sim;
struct Agent;

class Foraging {
 public:
  // Somebody with an empty larder and no coin, out in their own time.
  struct Trip {
    int who = -1;
    PersonId was = kNoPerson;  // the slot may have passed to somebody else
    int res = -1;              // what they are after
    int32_t began = 0, until = 0;  // until: done picking; 0 while they are still on their way
  };
  void minute(Sim& sim);
  void settle(Sim& sim);  // midnight: whoever is still out comes home
  void clear() { trips.clear(), fed = 0, outings = 0; }
  const Trip* of(const Agent& a) const;
  std::string text(const Sim& sim, const Agent& a) const;  // "gathering blackberries for the pot"; empty unless they are out for it

  std::vector<Trip> trips;
  int outings = 0;   // since the world began
  double fed = 0;    // food units brought home on them

 private:
  void sendOut(Sim& sim);
  void finish(Sim& sim, const Trip& t, bool full);
};
